#include "ttl_manager.h"
#include <ctime>
#include <chrono>
#include <iostream>

namespace kvstore {

TTLManager::~TTLManager() {
    stop_cleanup_thread();
}

// ==================== 内部工具 ====================

std::string TTLManager::make_key(const std::string& ns, const std::string& key) {
    // 与 NamespaceStore 保持一致：ns\x00key
    std::string out;
    out.reserve(ns.size() + 1 + key.size());
    out += ns;
    out += '\0';
    out += key;
    return out;
}

static int64_t now_sec() {
    return static_cast<int64_t>(std::time(nullptr));
}

// ==================== CRUD ====================

bool TTLManager::set_ttl(const std::string& ns, const std::string& key, int64_t ttl_seconds) {
    if (ttl_seconds <= 0) return false;

    std::lock_guard<std::mutex> lock(mutex_);
    std::string ek = make_key(ns, key);
    expiry_map_[ek] = now_sec() + ttl_seconds;
    return true;
}

int64_t TTLManager::get_ttl(const std::string& ns, const std::string& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string ek = make_key(ns, key);
    auto it = expiry_map_.find(ek);
    if (it == expiry_map_.end()) {
        return -1; // 永久
    }
    int64_t remaining = it->second - now_sec();
    return (remaining > 0) ? remaining : -2; // -2 = 已过期
}

bool TTLManager::persist(const std::string& ns, const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string ek = make_key(ns, key);
    auto it = expiry_map_.find(ek);
    if (it == expiry_map_.end()) return false;
    expiry_map_.erase(it);
    return true;
}

void TTLManager::remove(const std::string& ns, const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    expiry_map_.erase(make_key(ns, key));
}

void TTLManager::set_expiry_raw(const std::string& ns, const std::string& key, int64_t expiry_ts) {
    std::lock_guard<std::mutex> lock(mutex_);
    expiry_map_[make_key(ns, key)] = expiry_ts;
}

// ==================== 惰性过期 ====================

bool TTLManager::check_and_expire(const std::string& ns, const std::string& key,
                                   NamespaceStore<std::string>& store) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string ek = make_key(ns, key);
    auto it = expiry_map_.find(ek);
    if (it == expiry_map_.end()) {
        return false; // 永久，不过期
    }
    if (now_sec() >= it->second) {
        // 已过期：删除
        expiry_map_.erase(it);
        // 释放锁后再删 store（避免死锁 — store 内部有独立的锁）
        // 但 store.del 是安全的，因为 TTLManager::mutex_ 和 SkipList::mutex_ 是不同的锁
        store.del(ns, key);
        return true;
    }
    return false;
}

// ==================== 后台清理线程 ====================

void TTLManager::start_cleanup_thread(NamespaceStore<std::string>* store, int interval_sec) {
    if (running_.load(std::memory_order_acquire)) return;
    store_ptr_ = store;
    cleanup_interval_sec_ = interval_sec;
    running_.store(true, std::memory_order_release);
    cleanup_thread_ = std::thread(&TTLManager::cleanup_loop, this);
}

void TTLManager::stop_cleanup_thread() {
    if (!running_.load(std::memory_order_acquire)) return;
    running_.store(false, std::memory_order_release);
    if (cleanup_thread_.joinable()) {
        cleanup_thread_.join();
    }
    store_ptr_ = nullptr;
}

void TTLManager::cleanup_loop() {
    while (running_.load(std::memory_order_acquire)) {
        // 短暂睡眠，允许终止检查
        for (int i = 0; i < cleanup_interval_sec_ * 10 && running_.load(std::memory_order_acquire); i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!running_.load(std::memory_order_acquire)) break;

        int64_t now = now_sec();
        std::vector<std::pair<std::string, std::string>> to_delete; // (ns, key)

        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = expiry_map_.begin();
            while (it != expiry_map_.end()) {
                if (it->second <= now) {
                    // 从 encoded key 解出 ns 和 user_key
                    const std::string& ek = it->first;
                    size_t pos = ek.find('\0');
                    if (pos != std::string::npos) {
                        to_delete.emplace_back(ek.substr(0, pos), ek.substr(pos + 1));
                    }
                    it = expiry_map_.erase(it);
                } else {
                    ++it;
                }
            }
        }

        // 在锁外删除 store 数据
        for (const auto& [ns, key] : to_delete) {
            if (store_ptr_) {
                store_ptr_->del(ns, key);
            }
        }
    }
}

// ==================== 快照导出 ====================

std::vector<std::tuple<std::string, std::string, int64_t>> TTLManager::dump_all() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::tuple<std::string, std::string, int64_t>> result;
    result.reserve(expiry_map_.size());
    for (const auto& [ek, expiry] : expiry_map_) {
        size_t pos = ek.find('\0');
        if (pos != std::string::npos) {
            result.emplace_back(ek.substr(0, pos), ek.substr(pos + 1), expiry);
        }
    }
    return result;
}

} // namespace kvstore