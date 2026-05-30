#include "skiplist.h"
#include <iostream>

using namespace kvstore;

int main() {
    // 配置
    Config config;
    config.max_level = 18;
    config.probability = 0.5;
    config.enable_stats = true;
    
    // 创建跳表实例
    SkipList<int, std::string> skiplist(config);
    
    // 插入数据
    std::cout << "=== 插入数据 ===" << std::endl;
    skiplist.insert(1, "学");
    skiplist.insert(3, "算法");
    skiplist.insert(7, "认准");
    skiplist.insert(8, "代码随想录");
    skiplist.insert(19, "学习C++");
    skiplist.insert(19, "更新值测试");  // 会更新 key 19 的值
    skiplist.insert(25, "KV存储引擎");
    
    std::cout << "当前存储数量: " << skiplist.size() << std::endl;
    
    // 查询数据
    std::cout << "\n=== 查询数据 ===" << std::endl;
    std::string value;
    if (skiplist.get(8, value)) {
        std::cout << "Key 8 -> " << value << std::endl;
    }
    
    if (skiplist.get(100, value)) {
        std::cout << "Key 100 -> " << value << std::endl;
    } else {
        std::cout << "Key 100 不存在" << std::endl;
    }
    
    // 范围查询
    std::cout << "\n=== 范围查询 [1, 20] ===" << std::endl;
    auto results = skiplist.range_query(1, 20);
    for (const auto& [k, v] : results) {
        std::cout << k << " -> " << v << std::endl;
    }
    
    // 迭代器遍历
    std::cout << "\n=== 迭代器遍历 ===" << std::endl;
    for (const auto& [k, v] : skiplist) {
        std::cout << k << ":" << v << " ";
    }
    std::cout << std::endl;
    
    // 删除操作
    std::cout << "\n=== 删除操作 ===" << std::endl;
    skiplist.remove(3);
    std::cout << "删除 key 3 后，当前数量: " << skiplist.size() << std::endl;
    
    // 持久化
    std::cout << "\n=== 持久化 ===" << std::endl;
    skiplist.dump_to_file();
    
    // 显示统计信息
    auto res = skiplist.load_from_file("");
    if (!res.ok) {
        std::cerr << "Load failed" << std::endl;
    } else if (res.skipped > 0) {
        std::cerr << "Load completed with " << res.skipped << " skipped lines" << std::endl;
    }
    skiplist.print_stats();
    
    // 显示跳表结构
    skiplist.display();
    
    return 0;
}