#include "../include/skiplist.h"
#include "../include/sharded_skiplist.h"
#include <iostream>
#include <vector>
#include <thread>
#include <atomic>
#include <random>
#include <chrono>

using namespace kvstore;

int main(int argc, char** argv) {
    int threads = 4;
    int per_thread = 20000;
    if (argc > 1) threads = std::stoi(argv[1]);
    if (argc > 2) per_thread = std::stoi(argv[2]);

    bool use_sharded = false;
    // 支持命令行最后一个参数 --sharded 或 -s 来启用分片
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--sharded" || a == "-s") use_sharded = true;
    }

    Config config;
    config.max_level = 18;
    config.enable_stats = false;
    // 根据标志构造单体或分片 SkipList
    SkipList<int, std::string>* sl_ptr = nullptr;
    ShardedSkipList<int, std::string>* sharded_ptr = nullptr;
    if (use_sharded) {
        auto sh = new ShardedSkipList<int, std::string>(16, config);
        sharded_ptr = sh;
        // use first shard pointer for type alignment in lambdas below via capture
    } else {
        auto s = new SkipList<int, std::string>(config);
        sl_ptr = s;
    }

    std::cout << "Stress threaded: threads=" << threads << " per_thread=" << per_thread << std::endl;

    std::atomic<int> ready{0};
    std::atomic<int> done{0};
    std::atomic<int> start_flag{0};

    auto insert_worker = [&](int id){
        std::mt19937 gen(id + 123);
        std::uniform_int_distribution<int> dist(1, threads * per_thread * 10);
        ready.fetch_add(1);
        while (start_flag.load() == 0) std::this_thread::yield();
        for (int i = 0; i < per_thread; ++i) {
            int k = dist(gen);
            if (use_sharded) sharded_ptr->insert(k, "v"); else sl_ptr->insert(k, "v");
        }
        done.fetch_add(1);
    };

    // Inserts
    std::vector<std::thread> ths;
    for (int t = 0; t < threads; ++t) ths.emplace_back(insert_worker, t);
    while (ready.load() < threads) std::this_thread::yield();
    auto t0 = std::chrono::high_resolution_clock::now();
    start_flag.store(1);
    while (done.load() < threads) std::this_thread::yield();
    auto t1 = std::chrono::high_resolution_clock::now();
    for (auto &th : ths) th.join();
    ths.clear();

    double ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    long total_inserts = (long)threads * per_thread;
    double ops_per_sec = (total_inserts * 1000.0) / ms;
    std::cout << "Inserts: total=" << total_inserts << " time=" << ms << " ms ops/sec=" << ops_per_sec << std::endl;

    // Queries: spawn threads to do gets
    ready.store(0); done.store(0); start_flag.store(0);
    auto query_worker = [&](int id){
        std::mt19937 gen(id + 456);
        std::uniform_int_distribution<int> dist(1, threads * per_thread * 10);
        ready.fetch_add(1);
        while (start_flag.load() == 0) std::this_thread::yield();
        int found = 0;
        for (int i = 0; i < per_thread; ++i) {
            int k = dist(gen);
            std::string v;
            if (use_sharded) {
                if (sharded_ptr->get(k, v)) ++found;
            } else {
                if (sl_ptr->get(k, v)) ++found;
            }
        }
        // we don't aggregate found
        done.fetch_add(1);
    };

    for (int t = 0; t < threads; ++t) ths.emplace_back(query_worker, t);
    while (ready.load() < threads) std::this_thread::yield();
    t0 = std::chrono::high_resolution_clock::now();
    start_flag.store(1);
    while (done.load() < threads) std::this_thread::yield();
    t1 = std::chrono::high_resolution_clock::now();
    for (auto &th : ths) th.join();
    ths.clear();

    ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    long total_queries = (long)threads * per_thread;
    ops_per_sec = (total_queries * 1000.0) / ms;
    std::cout << "Queries: total=" << total_queries << " time=" << ms << " ms ops/sec=" << ops_per_sec << std::endl;

    if (use_sharded) sharded_ptr->print_stats(); else sl_ptr->print_stats();

    if (use_sharded) delete sharded_ptr; else delete sl_ptr;
    return 0;
}
