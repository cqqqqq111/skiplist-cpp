#ifndef SKIPLIST_NODE_H
#define SKIPLIST_NODE_H

#include <atomic>
#include <memory>
#include <cstdint>
#include <cstddef>

namespace kvstore {

// ── Tagged Pointer ────────────────────────────
// 指针 8 字节对齐 → bit0=0，用作逻辑删除标记

template<typename T>
inline bool ptr_is_marked(T* p) {
    return (reinterpret_cast<uintptr_t>(p) & 1) != 0;
}
template<typename T>
inline T* ptr_mark(T* p) {
    return reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(p) | 1);
}
template<typename T>
inline T* ptr_unmark(T* p) {
    return reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(p) & ~uintptr_t(1));
}

template<typename K, typename V>
class Node {
public:
    Node(const K& key, const V& value, int level);
    ~Node();

    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    const K& get_key()   const { return key_; }
    const V& get_value() const { return value_; }
    V& get_value()             { return value_; }
    int  get_level()     const { return level_; }

    void set_value(const V& value) { value_ = value; }

    // ── 原子 forward 操作 ──

    Node* get_next(int level) const {
        if (level > level_) return nullptr;
        return ptr_unmark(forward_[level].load(std::memory_order_acquire));
    }

    bool cas_next(int level, Node*& expected, Node* desired) {
        if (level > level_) return false;
        return forward_[level].compare_exchange_weak(
            expected, desired,
            std::memory_order_release,
            std::memory_order_acquire
        );
    }

    bool try_mark_next(int level, Node*& expected) {
        if (level > level_) return false;
        Node* marked = ptr_mark(expected);
        return forward_[level].compare_exchange_weak(
            expected, marked,
            std::memory_order_release,
            std::memory_order_acquire
        );
    }

    void store_next(int level, Node* node) {
        if (level > level_) return;
        forward_[level].store(node, std::memory_order_release);
    }

private:
    K key_;
    V value_;
    int level_;
    std::unique_ptr<std::atomic<Node*>[]> forward_;
};

} // namespace kvstore

#endif