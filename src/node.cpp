#include "node.h"
#include <string>

namespace kvstore {

template<typename K, typename V>
Node<K, V>::Node(const K& key, const V& value, int level)
    : key_(key), value_(value), level_(level),
      forward_(new std::atomic<Node*>[level + 1]) {
    // std::atomic 的默认构造函数不初始化值，必须手动 store
    for (int i = 0; i <= level; i++) {
        forward_[i].store(nullptr, std::memory_order_relaxed);
    }
}

template<typename K, typename V>
Node<K, V>::~Node() {}

template class Node<int, std::string>;
template class Node<std::string, std::string>;

} // namespace kvstore