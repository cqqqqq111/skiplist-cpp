#include "../include/skiplist.h"
#include <iostream>
#include <chrono>
#include <vector>
#include <random>
#include <iomanip>

using namespace kvstore;

void performance_test() {
    Config config;
    config.max_level = 18;
    config.enable_stats = true;
    
    SkipList<int, std::string> skiplist(config);
    
    const int TEST_SIZE = 100000;  // 10万条数据
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(1, TEST_SIZE * 10);
    
    // 测试插入性能
    std::cout << "=== 插入性能测试 ===" << std::endl;
    std::cout << "测试数据量: " << TEST_SIZE << " 条" << std::endl;
    
    auto start = std::chrono::high_resolution_clock::now();
    
    for (int i = 0; i < TEST_SIZE; i++) {
        int key = dis(gen);
        skiplist.insert(key, "value_" + std::to_string(key));
    }
    
    auto end = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    
    double qps = (TEST_SIZE * 1000.0) / duration.count();
    std::cout << "插入耗时: " << duration.count() << " ms" << std::endl;
    std::cout << "QPS: " << std::fixed << std::setprecision(2) << qps / 10000 << "w" << std::endl;
    
    // 测试查询性能
    std::cout << "\n=== 查询性能测试 ===" << std::endl;
    
    start = std::chrono::high_resolution_clock::now();
    
    int found_count = 0;
    for (int i = 0; i < TEST_SIZE; i++) {
        int key = dis(gen);
        std::string value;
        if (skiplist.get(key, value)) {
            found_count++;
        }
    }
    
    end = std::chrono::high_resolution_clock::now();
    duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    
    qps = (TEST_SIZE * 1000.0) / duration.count();
    std::cout << "查询耗时: " << duration.count() << " ms" << std::endl;
    std::cout << "QPS: " << std::fixed << std::setprecision(2) << qps / 10000 << "w" << std::endl;
    std::cout << "命中率: " << (found_count * 100.0 / TEST_SIZE) << "%" << std::endl;
    
    // 打印统计
    skiplist.print_stats();
}

int main() {
    std::cout << "KV存储引擎 - 性能测试" << std::endl;
    std::cout << "=====================" << std::endl;
    
    performance_test();
    
    return 0;
}