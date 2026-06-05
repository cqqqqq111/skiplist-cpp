#ifndef SKIPLIST_TTL_MANAGER_H
#define SKIPLIST_TTL_MANAGER_H

#include "namespace_store.h"
#include <string>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include <cstdint>
#include <vector>

namespace kvstore {

// TTL 管理器 —— 独立于 SkipList 维护每个 key 的过期时间
// 惰性过期：GET 时检查；主动过期：后台线程定期扫描清理
class TTLManager {
public:
    TTLManager() = default;
    ~TTLManager();

    TTLManager(const TTLManager&) = delete;
    TTLManager& operator=(const TTLManager&) = delete;

    // 设置 TTL（秒），返回是否成功（key 不存在返回 false）
    bool set_ttl(const std::string& ns, const std::string& key, int64_t ttl_seconds);

    // 获取剩余 TTL（秒）：-1 永久，-2 不存在
    int64_t get_ttl(const std::string& ns, const std::string& key) const;

    // 移除 TTL（变为永久）
    bool persist(const std::string& ns, const std::string& key);

    // 删除 TTL 记录（key 被 DEL 时调用）
    void remove(const std::string& ns, const std::string& key);

    // GET 时的惰性过期检查：如果过期则删除 store 中的 key 和自身记录，返回 true=已过期
    bool check_and_expire(const std::string& ns, const std::string& key,
                          NamespaceStore<std::string>& store);

    // 启动后台清理线程
    void start_cleanup_thread(NamespaceStore<std::string>* store, int interval_sec = 1);

    // 停止后台清理线程
    void stop_cleanup_thread();

    // 用于崩溃恢复：直接设置绝对过期时间戳
    void set_expiry_raw(const std::string& ns, const std::string& key, int64_t expiry_ts);

    // 获取内部 map 的快照（用于持久化 / 调试）
    std::vector<std::tuple<std::string, std::string, int64_t>> dump_all() const;

private:
    static std::string make_key(const std::string& ns, const std::string& key);
    void cleanup_loop();

    std::map<std::string, int64_t> expiry_map_;  // encoded_key → Unix 过期时间戳
    mutable std::mutex mutex_;
    std::thread cleanup_thread_;
    std::atomic<bool> running_{false};
    NamespaceStore<std::string>* store_ptr_ = nullptr;
    int cleanup_interval_sec_ = 1;
};

} // namespace kvstore

#endif