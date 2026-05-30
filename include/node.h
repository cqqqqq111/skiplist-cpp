#ifndef SKIPLIST_NODE_H
#define SKIPLIST_NODE_H

#include <vector>
#include <atomic>

namespace kvstore {

template<typename K, typename V>
class Node {
public:
    Node(const K& key, const V& value, int level);
    ~Node();
    
    // 禁用拷贝
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;
    
    // Getter
    const K& get_key() const { return key_; }
    const V& get_value() const { return value_; }
    V& get_value() { return value_; }
    int get_level() const { return level_; }
    
    // Setter
    void set_value(const V& value) { value_ = value; }
    
    // 获取/设置下一节点
    Node* get_next(int level) const {
        return (level <= level_) ? forward_[level] : nullptr;
    }
    
    void set_next(int level, Node* node) {
        if (level <= level_) {
            forward_[level] = node;
        }
    }
    
private:
    K key_;
    V value_;
    int level_;
    std::vector<Node*> forward_;  // 各层下一个节点指针
};

} // namespace kvstore

#endif