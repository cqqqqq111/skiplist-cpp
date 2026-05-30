#ifndef SKIPLIST_CONFIG_H
#define SKIPLIST_CONFIG_H

#include <cstddef>
#include <string>

namespace kvstore {

struct Config {
    // 跳表配置
    int max_level = 16;           // 最大层数
    double probability = 0.5;     // 晋升概率

    // 性能配置
    bool enable_stats = true;     // 启用统计

    // 持久化配置
    std::string data_file = "./store/dumpFile";
};

} // namespace kvstore

#endif