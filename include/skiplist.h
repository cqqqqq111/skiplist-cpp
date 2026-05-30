#ifndef SKIPLIST_SKIPLIST_H
#define SKIPLIST_SKIPLIST_H

#include <iostream>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <fstream>
#include <atomic>
#include <vector>
#include <random>
#include <string>
#include <sstream>
#include <memory>
#include <chrono>

#include "config.h"
#include "node.h"
#include "iterator.h"

namespace kvstore {

// 使用单独的头文件定义 Node 和 Iterator，避免重复定义

// 跳表主类
template<typename K, typename V, typename Compare = std::less<K>>
class SkipList {
public:
    // load_from_file 的返回结构，包含加载与跳过统计以及成功标志
    struct LoadResult {
        size_t loaded = 0;
        size_t skipped = 0;
        bool ok = true; // false 表示打开文件失败
    };

    using NodeType = Node<K, V>;
    using IteratorType = Iterator<K, V>;
    
    explicit SkipList(const Config& config = Config());
    ~SkipList();
    
    // 核心操作
    bool insert(const K& key, const V& value);
    bool remove(const K& key);
    bool get(const K& key, V& value) const;
    bool contains(const K& key) const;
    
    // 批量操作
    size_t batch_insert(const std::vector<std::pair<K, V>>& entries);
    std::vector<std::pair<K, V>> range_query(const K& start, const K& end) const;
    
    // 迭代器
    IteratorType begin() const;
    IteratorType end() const;
    IteratorType begin();
    IteratorType end();
    IteratorType find(const K& key);
    
    // 持久化
    bool dump_to_file(const std::string& filename = "");
    // 读取文件并返回 LoadResult（loaded/skipped/ok）
    LoadResult load_from_file(const std::string& filename = "");
    
    // 工具方法
    size_t size() const { return element_count_.load(); }
    bool empty() const { return size() == 0; }
    int get_current_level() const { return current_level_; }
    void clear();
    void display() const;
    void print_stats() const;
    
private:
    int get_random_level();
    NodeType* create_node(const K& key, const V& value, int level);

    // 用 Compare 判断 key 是否相等（而非 operator==），保持一致性
    bool key_equals(const K& a, const K& b) const {
        return !comp_(a, b) && !comp_(b, a);
    }

    // 无锁版本（调用者必须持有 mutex_）
    bool insert_unsafe(const K& key, const V& value);
    bool get_unsafe(const K& key, V& value) const;

private:
    Config config_;
    Compare comp_;
    
    int current_level_;
    NodeType* header_;
    std::atomic<size_t> element_count_;
    
    mutable std::shared_mutex mutex_;
    std::mt19937 rng_;
    std::uniform_real_distribution<double> dist_;
    
    // 统计信息
    mutable std::atomic<size_t> total_inserts_{0};
    mutable std::atomic<size_t> total_deletes_{0};
    mutable std::atomic<size_t> total_searches_{0};
};

} // namespace kvstore

#endif