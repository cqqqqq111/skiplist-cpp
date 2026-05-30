#ifndef SKIPLIST_KV_SERVER_H
#define SKIPLIST_KV_SERVER_H

#include "namespace_store.h"
#include "resp_protocol.h"
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstdint>

namespace kvstore {

// 兼容 Redis RESP 协议的 TCP KV 服务器
// 1 conn / 1 thread 模型，适合中等并发（<1000 连接）
class KVServer {
public:
    struct Options {
        std::string bind_addr = "127.0.0.1";
        int port = 9736;
        int max_connections = 200;
        int socket_timeout_sec = 30;
    };

    KVServer(const Options& opts, const Config& store_cfg);
    ~KVServer();

    // 禁止拷贝/移动
    KVServer(const KVServer&) = delete;
    KVServer& operator=(const KVServer&) = delete;

    // 启动服务器（非阻塞，内部创建 acceptor 线程）
    bool start();

    // 停止服务器（关闭 acceptor，等待活跃连接完成）
    void stop();

    // 等待 acceptor 线程退出
    void join();

    bool is_running() const { return running_.load(std::memory_order_acquire); }

    // 提供外部只读访问
    NamespaceStore<std::string>& store() { return store_; }
    const NamespaceStore<std::string>& store() const { return store_; }

private:
    // acceptor 主循环
    void accept_loop();

    // 客户端处理线程
    void handle_client(int client_fd);

    // 执行单个命令，返回 RESP 响应
    resp::Value execute(const resp::Value& command);

    Options opts_;
    NamespaceStore<std::string> store_;
    int server_fd_ = -1;
    std::atomic<bool> running_{false};
    std::thread acceptor_thread_;
    std::vector<std::thread> client_threads_;
    std::mutex threads_mutex_;
    std::atomic<int> active_connections_{0};
};

} // namespace kvstore

#endif