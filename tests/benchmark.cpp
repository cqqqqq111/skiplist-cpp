/**
 * 跳表 KV 存储 —— 全面性能基准测试
 *
 * 测试维度:
 *   1. 纯内存跳表吞吐量 (单线程 / 多线程)
 *   2. 不同数据规模下的延迟分布 (1万 / 10万 / 100万)
 *   3. 读写混合场景
 *   4. 内存占用估算
 *
 * 编译: g++ -std=c++17 -O3 -pthread -I./include tests/benchmark.cpp src/node.cpp src/skiplist.cpp -o bin/benchmark
 */

#include "skiplist.h"
#include <iostream>
#include <iomanip>
#include <chrono>
#include <vector>
#include <thread>
#include <random>
#include <algorithm>
#include <cmath>
#include <sys/resource.h>

using namespace kvstore;
using Clock = std::chrono::high_resolution_clock;

// ── 工具函数 ────────────────────────────────────

static size_t get_memory_mb() {
    struct rusage usage;
    getrusage(RUSAGE_SELF, &usage);
    return usage.ru_maxrss / 1024; // Linux: KB -> MB
}

static double elapsed_ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// ── 测试 1: 纯写入吞吐 ──────────────────────────

void bench_insert(int total, int threads) {
    Config cfg; cfg.max_level = 18; cfg.enable_stats = false;
    SkipList<int, std::string> sl(cfg);

    std::atomic<size_t> ops{0};
    std::atomic<size_t> fail{0};
    std::vector<std::thread> workers;

    auto start = Clock::now();

    for (int t = 0; t < threads; t++) {
        workers.emplace_back([&, t, total, threads]() {
            int base = t * (total / threads);
            int end = (t == threads - 1) ? total : base + (total / threads);
            for (int i = base; i < end; i++) {
                if (sl.insert(i, "value_" + std::to_string(i))) ops++;
                else fail++;
            }
        });
    }
    for (auto& w : workers) w.join();

    double ms = elapsed_ms(start);
    double qps = ops / (ms / 1000.0);
    double mb = get_memory_mb();

    std::cout << "  │ 写入 " << std::setw(8) << total << " 条"
              << " │ " << std::setw(4) << threads << " 线程"
              << " │ " << std::setw(8) << std::fixed << std::setprecision(0) << qps << " ops/s"
              << " │ " << std::setw(6) << std::fixed << std::setprecision(0) << ms << " ms"
              << " │ 内存 " << std::setw(5) << mb << " MB"
              << " │ 失败 " << fail << " │" << std::endl;
}

// ── 测试 2: 纯查询吞吐 ──────────────────────────

void bench_query(SkipList<int, std::string>& sl, int total, int threads) {
    std::atomic<size_t> ops{0};
    std::atomic<size_t> hits{0};
    std::vector<std::thread> workers;

    std::mt19937 rng(42);
    std::uniform_int_distribution<int> dist(0, total * 2); // 50% 命中率

    auto start = Clock::now();

    for (int t = 0; t < threads; t++) {
        workers.emplace_back([&, total, threads]() {
            thread_local std::mt19937 local_rng(42 + t);
            thread_local std::uniform_int_distribution<int> local_dist(0, total * 2);
            int n = total / threads;
            for (int i = 0; i < n; i++) {
                std::string v;
                if (sl.get(local_dist(local_rng), v)) hits++;
                ops++;
            }
        });
    }
    for (auto& w : workers) w.join();

    double ms = elapsed_ms(start);
    double qps = ops / (ms / 1000.0);

    std::cout << "  │ 查询 " << std::setw(8) << ops << " 次"
              << " │ " << std::setw(4) << threads << " 线程"
              << " │ " << std::setw(10) << std::fixed << std::setprecision(0) << qps << " ops/s"
              << " │ " << std::setw(6) << std::fixed << std::setprecision(0) << ms << " ms"
              << " │ 命中 " << std::setw(7) << hits
              << " (" << std::setprecision(1) << (double)hits/ops*100 << "%) │" << std::endl;
}

// ── 测试 3: 读写混合 ────────────────────────────

void bench_mixed(SkipList<int, std::string>& sl, int total, int threads, double write_ratio) {
    std::atomic<size_t> writes{0}, reads{0}, hits{0};
    std::vector<std::thread> workers;

    int max_key = (int)sl.size() * 2;

    auto start = Clock::now();

    for (int t = 0; t < threads; t++) {
        workers.emplace_back([&, t, total, threads, max_key]() {
            thread_local std::mt19937 local_rng(42 + t);
            thread_local std::uniform_real_distribution<double> op_dist(0.0, 1.0);
            thread_local std::uniform_int_distribution<int> key_dist(0, max_key);
            int n = total / threads;
            for (int i = 0; i < n; i++) {
                if (op_dist(local_rng) < write_ratio) {
                    int k = key_dist(local_rng);
                    sl.insert(k, "v_" + std::to_string(k));
                    writes++;
                } else {
                    std::string v;
                    if (sl.get(key_dist(local_rng), v)) hits++;
                    reads++;
                }
            }
        });
    }
    for (auto& w : workers) w.join();

    double ms = elapsed_ms(start);
    size_t total_ops = writes + reads;
    double qps = total_ops / (ms / 1000.0);

    std::cout << "  │ 混合 " << std::setw(8) << total_ops << " 次"
              << " │ " << std::setw(4) << threads << " 线程"
              << " │ " << std::setw(10) << std::fixed << std::setprecision(0) << qps << " ops/s"
              << " │ " << std::setw(6) << std::fixed << std::setprecision(0) << ms << " ms"
              << " │ 写" << std::setw(3) << std::setprecision(0) << (write_ratio*100) << "% R/W="
              << writes << "/" << reads
              << " │" << std::endl;
}

// ── 测试 4: 延迟分布 ────────────────────────────

void bench_latency(SkipList<int, std::string>& sl, int samples) {
    std::vector<double> get_lat, put_lat;
    get_lat.reserve(samples);
    put_lat.reserve(samples);

    int max_k = (int)sl.size();
    std::mt19937 rng(123);
    std::uniform_int_distribution<int> dist(0, max_k * 2);

    for (int i = 0; i < samples; i++) {
        // GET 延迟
        auto t0 = Clock::now();
        std::string v;
        sl.get(dist(rng), v);
        get_lat.push_back(elapsed_ms(t0) * 1000.0); // us

        // PUT 延迟
        int k = dist(rng) + max_k * 3;
        t0 = Clock::now();
        sl.insert(k, "v");
        put_lat.push_back(elapsed_ms(t0) * 1000.0);
    }

    std::sort(get_lat.begin(), get_lat.end());
    std::sort(put_lat.begin(), put_lat.end());

    auto p = [](const std::vector<double>& v, double pct) {
        return v[std::min((size_t)(v.size() * pct / 100.0), v.size() - 1)];
    };

    std::cout << "  │ 延迟 (μs)   │   P50   │   P99   │  P99.9  │   MAX   │" << std::endl;
    std::cout << "  ├──────────────┼─────────┼─────────┼─────────┼─────────┤" << std::endl;
    std::cout << "  │ GET          │ " << std::setw(7) << std::fixed << std::setprecision(1) << p(get_lat, 50)
              << " │ " << std::setw(7) << p(get_lat, 99)
              << " │ " << std::setw(7) << p(get_lat, 99.9)
              << " │ " << std::setw(7) << p(get_lat, 100) << " │" << std::endl;
    std::cout << "  │ PUT          │ " << std::setw(7) << std::fixed << std::setprecision(1) << p(put_lat, 50)
              << " │ " << std::setw(7) << p(put_lat, 99)
              << " │ " << std::setw(7) << p(put_lat, 99.9)
              << " │ " << std::setw(7) << p(put_lat, 100) << " │" << std::endl;
}

// ── 测试 5: 容量极限 ─────────────────────────────

void bench_capacity() {
    Config cfg; cfg.max_level = 20; cfg.enable_stats = false;
    SkipList<int, std::string> sl(cfg);

    std::cout << "\n  ┌─ 容量极限测试 ───────────────────────────┐" << std::endl;

    size_t step = 500000;
    size_t total = 0;
    auto batch_start = Clock::now();

    for (int round = 0; round < 20; round++) {
        auto t0 = Clock::now();
        for (size_t i = 0; i < step; i++) {
            sl.insert((int)(total + i), "x");
        }
        total += step;
        double ms = elapsed_ms(t0);
        double mb = get_memory_mb();
        size_t per_key = (mb * 1024 * 1024) / total;

        std::cout << "  │ " << std::setw(8) << total << " 条"
                  << " │ 内存 " << std::setw(6) << mb << " MB"
                  << " │ " << std::setw(4) << per_key << " B/key"
                  << " │ 本轮 " << std::setw(5) << std::setprecision(0) << ms << " ms"
                  << " │ 层数 " << sl.get_current_level() << " │" << std::endl;

        if (mb > 3500) {
            std::cout << "  │ ⚠ 内存接近 4GB, 停止 │" << std::endl;
            break;
        }
    }
    std::cout << "  └──────────────────────────────────────────┘" << std::endl;
}

// ── Main ─────────────────────────────────────────

int main() {
    std::cout << R"(
╔══════════════════════════════════════════════════════╗
║       跳表 KV 存储 —— 性能基准测试                    ║
╚══════════════════════════════════════════════════════╝
)" << std::endl;

    // ── 1. 不同数据规模的写入吞吐 ──
    std::cout << "┌── 1. 写入吞吐量 ──────────────────────────────┐" << std::endl;
    std::cout << "  │ 数据量      │ 线程 │    吞吐量   │  耗时  │ 内存    │" << std::endl;
    std::cout << "  ├─────────────┼──────┼─────────────┼────────┼─────────┤" << std::endl;

    bench_insert(10000, 1);
    bench_insert(100000, 1);
    bench_insert(1000000, 1);
    bench_insert(100000, 4);
    bench_insert(1000000, 4);

    std::cout << "  └─────────────────────────────────────────────┘" << std::endl;

    // ── 2. 查询吞吐量 ──
    std::cout << "┌── 2. 查询吞吐量 ──────────────────────────────┐" << std::endl;
    {
        Config cfg; cfg.max_level = 18; cfg.enable_stats = false;
        SkipList<int, std::string> sl(cfg);
        for (int i = 0; i < 500000; i++) sl.insert(i, "v");

        std::cout << "  │ 数据集: 50万条, 50%命中率                    │" << std::endl;
        bench_query(sl, 100000, 1);
        bench_query(sl, 100000, 4);
        bench_query(sl, 100000, 8);
    }
    std::cout << "  └─────────────────────────────────────────────┘" << std::endl;

    // ── 3. 读写混合 ──
    std::cout << "┌── 3. 读写混合场景 ────────────────────────────┐" << std::endl;
    {
        Config cfg; cfg.max_level = 18; cfg.enable_stats = false;
        SkipList<int, std::string> sl(cfg);
        for (int i = 0; i < 300000; i++) sl.insert(i, "v");

        bench_mixed(sl, 200000, 4, 0.1);  // 10% 写
        bench_mixed(sl, 200000, 4, 0.3);  // 30% 写
        bench_mixed(sl, 200000, 8, 0.1);  // 8线程 10% 写
        bench_mixed(sl, 200000, 8, 0.5);  // 8线程 50% 写
    }
    std::cout << "  └─────────────────────────────────────────────┘" << std::endl;

    // ── 4. 延迟分布 ──
    std::cout << "┌── 4. 延迟分布 (50万条数据, 1万次采样) ────────┐" << std::endl;
    {
        Config cfg; cfg.max_level = 18; cfg.enable_stats = false;
        SkipList<int, std::string> sl(cfg);
        for (int i = 0; i < 500000; i++) sl.insert(i, "v");
        bench_latency(sl, 10000);
    }
    std::cout << "  └─────────────────────────────────────────────┘" << std::endl;

    // ── 5. 容量极限 ──
    bench_capacity();

    // ── 总结 ──
    std::cout << R"(
╔══════════════════════════════════════════════════════╗
║                    性能评估总结                       ║
╚══════════════════════════════════════════════════════╝
)" << std::endl;
    return 0;
}
