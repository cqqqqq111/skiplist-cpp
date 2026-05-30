#ifndef SKIPLIST_SHARDED_SKIPLIST_H
#define SKIPLIST_SHARDED_SKIPLIST_H

#include "skiplist.h"
#include <vector>
#include <memory>
#include <functional>

namespace kvstore {

// 简单的分片 SkipList 包装器。默认分成 16 个 shard（每个 shard 是独立的 SkipList）。
// 不支持全局有序迭代（仅支持 insert/get/remove/print_stats/dump/load 等原子操作）。
template<typename K, typename V, typename Compare = std::less<K>>
class ShardedSkipList {
public:
    explicit ShardedSkipList(size_t shard_count = 16, const Config& cfg = Config())
        : shard_count_(shard_count) {
        if (shard_count_ == 0) shard_count_ = 1;
        shards_.reserve(shard_count_);
        for (size_t i = 0; i < shard_count_; ++i) {
            shards_.emplace_back(std::make_unique<SkipList<K, V, Compare>>(cfg));
        }
    }

    bool insert(const K& key, const V& value) {
        return get_shard(key)->insert(key, value);
    }

    bool remove(const K& key) {
        return get_shard(key)->remove(key);
    }

    bool get(const K& key, V& value) const {
        return get_shard_const(key)->get(key, value);
    }

    bool contains(const K& key) const {
        V dummy;
        return get(key, dummy);
    }

    // 批量插入会对各 shard 调用对应的 batch_insert
    size_t batch_insert(const std::vector<std::pair<K, V>>& entries) {
        size_t cnt = 0;
        for (const auto& e : entries) {
            if (insert(e.first, e.second)) ++cnt;
        }
        return cnt;
    }

    void print_stats() const {
        for (size_t i = 0; i < shards_.size(); ++i) {
            std::cout << "--- shard[" << i << "] ---\n";
            shards_[i]->print_stats();
        }
    }

    size_t shard_count() const { return shard_count_; }

private:
    SkipList<K, V, Compare>* get_shard(const K& key) {
        size_t idx = shard_index(key);
        return shards_[idx].get();
    }
    const SkipList<K, V, Compare>* get_shard_const(const K& key) const {
        size_t idx = shard_index(key);
        return shards_[idx].get();
    }

    size_t shard_index(const K& key) const {
        size_t h = std::hash<K>{}(key);
        return h % shard_count_;
    }

private:
    size_t shard_count_;
    std::vector<std::unique_ptr<SkipList<K, V, Compare>>> shards_;
};

} // namespace kvstore

#endif
