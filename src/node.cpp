#include "node.h"
#include <cstring>
#include <string>

namespace kvstore {

template<typename K, typename V>
Node<K, V>::Node(const K& key, const V& value, int level)
    : key_(key), value_(value), level_(level), forward_(level + 1, nullptr) {}

template<typename K, typename V>
Node<K, V>::~Node() {
    // forward_中的指针由SkipList统一管理，这里不需要delete
}

// 显式实例化常用类型
template class Node<int, std::string>;
template class Node<std::string, std::string>;

} // namespace kvstore