#ifndef SKIPLIST_SKIPLIST_H
#define SKIPLIST_SKIPLIST_H

#include <iostream>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <mutex>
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

static constexpr int MAX_LEVEL_CAP = 32;

// 锁无关 (lock-free) 跳表
//   - 所有读操作完全无锁 (acquire load)
//   - 写入用 CAS + 重试循环
//   - 删除两阶段: 逻辑标记 → 物理摘除
template<typename K, typename V, typename Compare = std::less<K>>
class SkipList {
public:
    struct LoadResult {
        size_t loaded = 0;
        size_t skipped = 0;
        bool ok = true;
    };

    using NodeType = Node<K, V>;
    using IteratorType = Iterator<K, V>;

    explicit SkipList(const Config& config = Config());
    ~SkipList();

    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;

    bool insert(const K& key, const V& value);
    bool remove(const K& key);
    bool get(const K& key, V& value) const;
    bool contains(const K& key) const;

    size_t batch_insert(const std::vector<std::pair<K, V>>& entries);
    std::vector<std::pair<K, V>> range_query(const K& start, const K& end) const;

    IteratorType begin() const;
    IteratorType end() const;
    IteratorType begin();
    IteratorType end();
    IteratorType find(const K& key);

    bool dump_to_file(const std::string& filename = "");
    LoadResult load_from_file(const std::string& filename = "");

    size_t size() const { return element_count_.load(std::memory_order_relaxed); }
    bool empty() const { return size() == 0; }
    int get_current_level() const { return current_level_.load(std::memory_order_acquire); }
    void clear();
    void display() const;
    void print_stats() const;

private:
    int get_random_level();
    NodeType* create_node(const K& key, const V& value, int level);
    bool key_equals(const K& a, const K& b) const {
        return !comp_(a, b) && !comp_(b, a);
    }

    Config config_;
    Compare comp_;

    std::atomic<int> current_level_{0};
    NodeType* header_;
    std::atomic<size_t> element_count_{0};

    // thread_local RNG (每个线程独立，无锁)
    static thread_local std::mt19937 tls_rng_;
    static thread_local std::uniform_real_distribution<double> tls_dist_;

    // 延迟释放列表 (仅在 clear/~SkipList 时释放)
    mutable std::mutex garbage_mutex_;
    std::vector<NodeType*> garbage_list_;

    mutable std::atomic<size_t> total_inserts_{0};
    mutable std::atomic<size_t> total_deletes_{0};
    mutable std::atomic<size_t> total_searches_{0};
};

} // namespace kvstore

#endif