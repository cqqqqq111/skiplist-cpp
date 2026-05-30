#ifndef SKIPLIST_ITERATOR_H
#define SKIPLIST_ITERATOR_H

#include <iterator>

namespace kvstore {

template<typename K, typename V>
class Node; // 前向声明：Node 在 node.h 中定义

template<typename K, typename V>
class Iterator {
public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = std::pair<K, V>;
    using difference_type = std::ptrdiff_t;
    using pointer = value_type*;
    using reference = value_type&;
    
    explicit Iterator(Node<K, V>* node = nullptr) : node_(node) {}
    
    // 解引用
    std::pair<K, V> operator*() const {
        return {node_->get_key(), node_->get_value()};
    }
    
    // 前置++
    Iterator& operator++() {
        if (node_) {
            node_ = node_->get_next(0);
        }
        return *this;
    }
    
    // 后置++
    Iterator operator++(int) {
        Iterator tmp = *this;
        ++(*this);
        return tmp;
    }
    
    // 比较
    bool operator==(const Iterator& other) const { return node_ == other.node_; }
    bool operator!=(const Iterator& other) const { return node_ != other.node_; }
    
    // 获取key和value
    const K& key() const { return node_->get_key(); }
    const V& value() const { return node_->get_value(); }
    V& value() { return node_->get_value(); }
    
private:
    Node<K, V>* node_;
};

} // namespace kvstore

#endif