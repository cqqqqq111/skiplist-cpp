#ifndef SKIPLIST_KV_SERVER_H
#define SKIPLIST_KV_SERVER_H

#include "namespace_store.h"
#include "resp_protocol.h"
#include "wal.h"
#include "ttl_manager.h"
#include "thread_pool.h"
#include <string>
#include <vector>
#include <set>
#include <mutex>
#include <thread>
#include <atomic>
#include <cstdint>

namespace kvstore {

// 兼容 Redis RESP 协议的 TCP KV 服务器
// 固定大小线程池处理连接，accept 只管投递 fd
class KVServer {
public:
    struct Options {
        std::string bind_addr = "127.0.0.1";
        int port = 9736;
        int max_connections = 200;   // 排队 + 处理中的最大连接数
        int num_threads = 8;         // 线程池大小
        int socket_timeout_sec = 30;
    };

    KVServer(const Options& opts, const Config& store_cfg);
    ~KVServer();

    KVServer(const KVServer&) = delete;
    KVServer& operator=(const KVServer&) = delete;

    bool start();
    void stop();
    void join();

    bool is_running() const { return running_.load(std::memory_order_acquire); }

    NamespaceStore<std::string>& store() { return store_; }
    const NamespaceStore<std::string>& store() const { return store_; }
    WAL& wal() { return wal_; }
    TTLManager& ttl() { return ttl_; }
    const ThreadPool& pool() const { return pool_; }

private:
    void accept_loop();
    void handle_client(int client_fd);
    resp::Value execute(const resp::Value& command);

    // 注册/注销活跃客户端 fd（用于 stop 时强制关闭所有连接）
    void register_client_fd(int fd);
    void unregister_client_fd(int fd);

    Options opts_;
    Config store_cfg_;
    WAL wal_;
    TTLManager ttl_;
    NamespaceStore<std::string> store_;
    ThreadPool pool_;
    int server_fd_ = -1;
    std::atomic<bool> running_{false};
    std::thread acceptor_thread_;
    std::atomic<int> active_connections_{0};
    std::set<int> client_fds_;
    std::mutex client_fds_mutex_;
};

} // namespace kvstore

#endif