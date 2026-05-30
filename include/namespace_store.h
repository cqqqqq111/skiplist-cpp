#ifndef SKIPLIST_NAMESPACE_STORE_H
#define SKIPLIST_NAMESPACE_STORE_H

#include "skiplist.h"
#include <string>
#include <vector>
#include <set>
#include <cstdint>

namespace kvstore {

// 基于 SkipList 的多租户 namespace 隔离层
// 通过 "\x00" 分隔符编码: "namespace\x00user_key" → value
// "\x00" 在字典序中小于任何可打印字符，确保同 namespace 的 key 连续排列
template<typename V>
class NamespaceStore {
public:
    using SkipListType = SkipList<std::string, V, std::less<std::string>>;

    explicit NamespaceStore(const Config& cfg = Config{})
        : store_(cfg) {}

    // ========== 核心 CRUD ==========

    bool put(const std::string& ns, const std::string& key, const V& value) {
        return store_.insert(encode_key(ns, key), value);
    }

    bool get(const std::string& ns, const std::string& key, V& value) const {
        return store_.get(encode_key(ns, key), value);
    }

    bool del(const std::string& ns, const std::string& key) {
        return store_.remove(encode_key(ns, key));
    }

    bool exists(const std::string& ns, const std::string& key) const {
        return store_.contains(encode_key(ns, key));
    }

    // ========== 命名空间操作 ==========

    // 扫描指定 namespace 下 prefix 开头的 key，最多返回 count 个
    std::vector<std::string> scan(const std::string& ns,
                                   const std::string& prefix = "",
                                   size_t count = 20) const {
        std::vector<std::string> result;
        std::string ns_prefix = encode_key(ns, prefix);
        std::string ns_end = namespace_upper_bound(ns);

        // 用 range_query 从 ns_prefix 到 ns_end
        auto pairs = store_.range_query(ns_prefix, ns_end);
        for (const auto& [encoded_key, value] : pairs) {
            if (result.size() >= count) break;
            if (encoded_key.compare(0, ns_prefix.size(), ns_prefix) >= 0) {
                // 解码出原始 key
                result.push_back(decode_user_key(ns, encoded_key));
            }
        }
        return result;
    }

    // 范围查询
    std::vector<std::pair<std::string, V>> range(const std::string& ns,
                                                   const std::string& start,
                                                   const std::string& end) const {
        std::string ns_start = encode_key(ns, start);
        std::string ns_end = encode_key(ns, end);
        auto pairs = store_.range_query(ns_start, ns_end);
        std::vector<std::pair<std::string, V>> result;
        result.reserve(pairs.size());
        for (auto& [ek, v] : pairs) {
            std::string uk = decode_user_key(ns, ek);
            if (!uk.empty()) {
                result.emplace_back(std::move(uk), std::move(v));
            }
        }
        return result;
    }

    // 命名空间内元素数量（通过 scan 估算）
    size_t size(const std::string& ns) const {
        return scan(ns, "", SIZE_MAX).size();
    }

    // 清空整个 namespace
    bool clear_namespace(const std::string& ns) {
        auto keys = scan(ns, "", SIZE_MAX);
        for (const auto& k : keys) {
            store_.remove(encode_key(ns, k));
        }
        return true;
    }

    // 列出所有已有的 namespace
    std::vector<std::string> list_namespaces() const {
        std::set<std::string> namespaces;
        // 遍历跳表第 0 层所有节点
        auto it = store_.begin();
        auto end = store_.end();
        for (; it != end; ++it) {
            const auto& [full_key, value] = *it;
            size_t pos = full_key.find('\0');
            if (pos != std::string::npos) {
                namespaces.insert(full_key.substr(0, pos));
            }
        }
        return std::vector<std::string>(namespaces.begin(), namespaces.end());
    }

    // ========== 持久化 / 统计 ==========

    bool dump(const std::string& path) {
        return store_.dump_to_file(path);
    }

    void print_stats() const {
        store_.print_stats();
    }

    size_t total_size() const {
        return store_.size();
    }

private:
    // "ns\x00key"
    static std::string encode_key(const std::string& ns, const std::string& key) {
        std::string out;
        out.reserve(ns.size() + 1 + key.size());
        out += ns;
        out += '\0';
        out += key;
        return out;
    }

    // 命名空间的上界（用于 scan）
    // "ns\x00" 的下一字节是 "ns\x01"，用它作为 range 上界
    static std::string namespace_upper_bound(const std::string& ns) {
        std::string out;
        out.reserve(ns.size() + 2);
        out += ns;
        out += '\0';
        out += '\x7F'; // DEL，最大 ASCII
        return out;
    }

    // 从 "ns\x00user_key" 提取 "user_key"
    // 如果 ns 不匹配，返回空字符串
    static std::string decode_user_key(const std::string& ns, const std::string& encoded) {
        std::string prefix = ns + '\0';
        if (encoded.compare(0, prefix.size(), prefix) == 0) {
            return encoded.substr(prefix.size());
        }
        return {};
    }

    mutable SkipListType store_;
};

} // namespace kvstore

#endif