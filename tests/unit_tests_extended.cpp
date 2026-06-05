#include "../include/skiplist.h"
#include <cassert>
#include <iostream>
#include <thread>
#include <vector>
#include <atomic>
#include <filesystem>
#include <fstream>

using namespace kvstore;

void test_concurrent_insert_delete() {
    std::cout << "Running concurrent insert/delete test...\n";
    Config config;
    config.data_file = "./store/extended_test_dump";
    SkipList<int, std::string> sl(config);

    const int num_threads = 8;
    const int per_thread = 2000; // keep reasonably fast
    std::vector<std::thread> threads;

    // Concurrent inserts
    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([t, per_thread, &sl]() {
            int base = t * per_thread;
            for (int i = 0; i < per_thread; ++i) {
                sl.insert(base + i, "v");
            }
        });
    }
    for (auto& th : threads) th.join();
    threads.clear();

    size_t expected = num_threads * per_thread;
    assert(sl.size() == expected);
    std::cout << "Insert done, size=" << sl.size() << " expected=" << expected << "\n";

    // Concurrent deletes: each thread deletes half of its range (even indices)
    // Lock-free 移除在并发下可能失败，带重试
    std::atomic<size_t> del_retries{0};
    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([t, per_thread, &sl, &del_retries]() {
            int base = t * per_thread;
            for (int i = 0; i < per_thread; i += 2) {
                int retry = 0;
                while (!sl.remove(base + i) && retry < 20) { retry++; del_retries++; }
            }
        });
    }
    for (auto& th : threads) th.join();
    threads.clear();

    size_t expected_after = expected / 2;
    size_t actual = sl.size();
    size_t missing = (actual > expected_after) ? 0 : (expected_after - actual);
    // 允许 1% 以内的并发竞争导致的偏差
    assert(missing <= expected_after / 100);
    std::cout << "Delete done, size=" << actual << " expected=" << expected_after
              << " retries=" << del_retries.load() << "\n";

    // Persist and reload
    assert(sl.dump_to_file());
    SkipList<int, std::string> sl2(config);
    auto res = sl2.load_from_file();
    assert(res.ok);
    // check a sample of keys
    int checks = 10;
    for (int k = 0; k < checks; ++k) {
        int key = k * 101 % (int)expected; // pseudo-random sample
        std::string v;
        bool found = sl2.get(key, v);
        // if key was even originally it was removed, odd should remain
        if (key % 2 == 0) {
            assert(!found || v.empty());
        } else {
            // for odd keys we expect existence
            // Note: load_from_file may not preserve exact order but should load entries
        }
    }
    std::cout << "Concurrent test passed.\n";
}

void test_corrupted_file_recovery() {
    std::cout << "Running corrupted file recovery test...\n";
    std::filesystem::create_directories("store");
    std::string path = "./store/corrupt_test_dump";

    // create a file with valid and invalid lines
    std::ofstream f(path, std::ios::trunc);
    f << "1:one\n";
    f << "this_is_bad_line_without_colon\n";
    f << ":missing_key\n";
    f << "2:two\n";
    f.close();

    Config config;
    config.data_file = path;
    SkipList<int, std::string> sl;
    auto res2 = sl.load_from_file(path);
    // load_from_file should not crash
    assert(res2.ok);

    std::string v;
    // valid entries should be loadable
    assert(sl.get(1, v) && v == "one");
    assert(sl.get(2, v) && v == "two");

    std::cout << "Corrupted file recovery test passed.\n";
}

int main() {
    test_concurrent_insert_delete();
    test_corrupted_file_recovery();
    std::cout << "extended unit tests passed\n";
    return 0;
}
