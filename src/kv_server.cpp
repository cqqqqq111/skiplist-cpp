#include "kv_server.h"

#include <iostream>
#include <sstream>
#include <cstring>
#include <algorithm>

#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>

namespace kvstore {

static const int RECV_BUF_SIZE = 4096;

// ==================== 构造 / 析构 ====================

KVServer::KVServer(const Options& opts, const Config& store_cfg)
    : opts_(opts), store_cfg_(store_cfg), store_(store_cfg),
      pool_(static_cast<size_t>(opts.num_threads),
            static_cast<size_t>(opts.max_connections)) {}

KVServer::~KVServer() {
    ttl_.stop_cleanup_thread();
    stop();
}

// ==================== 启动 / 停止 ====================

static int create_listen_socket(const std::string& addr, int port, int backlog) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        std::cerr << "socket() failed: " << std::strerror(errno) << std::endl;
        return -1;
    }

    // SO_REUSEADDR 允许快速重启
    int optval = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));

    // TCP_NODELAY 禁用 Nagle 算法
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &optval, sizeof(optval));

    struct sockaddr_in sin{};
    sin.sin_family = AF_INET;
    sin.sin_port = htons(static_cast<uint16_t>(port));
    if (::inet_pton(AF_INET, addr.c_str(), &sin.sin_addr) <= 0) {
        std::cerr << "inet_pton() failed for " << addr << std::endl;
        ::close(fd);
        return -1;
    }

    if (::bind(fd, reinterpret_cast<struct sockaddr*>(&sin), sizeof(sin)) < 0) {
        std::cerr << "bind() failed: " << std::strerror(errno) << std::endl;
        ::close(fd);
        return -1;
    }

    if (::listen(fd, backlog) < 0) {
        std::cerr << "listen() failed: " << std::strerror(errno) << std::endl;
        ::close(fd);
        return -1;
    }

    return fd;
}

bool KVServer::start() {
    if (running_.load(std::memory_order_acquire)) {
        return false;
    }

    server_fd_ = create_listen_socket(opts_.bind_addr, opts_.port,
                                       opts_.max_connections);
    if (server_fd_ < 0) {
        return false;
    }

    // 打开 WAL 并重放恢复
    std::string wal_path = store_cfg_.data_file + ".wal";
    if (wal_.open(wal_path)) {
        std::cout << "WAL: replaying from " << wal_path << std::endl;
        size_t recovered = wal_.replay(store_, &ttl_);
        std::cout << "WAL: recovered " << recovered << " entries" << std::endl;
    } else {
        std::cerr << "WAL: failed to open " << wal_path << std::endl;
    }

    // 启动 TTL 后台清理线程
    ttl_.start_cleanup_thread(&store_);

    running_.store(true, std::memory_order_release);
    acceptor_thread_ = std::thread(&KVServer::accept_loop, this);
    return true;
}

void KVServer::register_client_fd(int fd) {
    std::lock_guard<std::mutex> lock(client_fds_mutex_);
    client_fds_.insert(fd);
}

void KVServer::unregister_client_fd(int fd) {
    std::lock_guard<std::mutex> lock(client_fds_mutex_);
    client_fds_.erase(fd);
}

void KVServer::stop() {
    if (!running_.load(std::memory_order_acquire)) return;
    running_.store(false, std::memory_order_release);

    // 关闭 listen socket 让 accept() 返回
    if (server_fd_ >= 0) {
        ::shutdown(server_fd_, SHUT_RDWR);
        ::close(server_fd_);
        server_fd_ = -1;
    }

    // 关闭所有活跃客户端 fd 唤醒池中阻塞在 recv 的工作线程
    {
        std::lock_guard<std::mutex> lock(client_fds_mutex_);
        for (int fd : client_fds_) {
            ::shutdown(fd, SHUT_RDWR);
            ::close(fd);
        }
        client_fds_.clear();
    }

    // worker 的 recv 被唤醒后立即退出，join 可在秒级完成
    pool_.shutdown();
}

void KVServer::join() {
    if (acceptor_thread_.joinable()) {
        acceptor_thread_.join();
    }
}

// ==================== Accept 循环 ====================

void KVServer::accept_loop() {
    while (running_.load(std::memory_order_acquire)) {
        struct sockaddr_in client_addr{};
        socklen_t addr_len = sizeof(client_addr);
        int client_fd = ::accept(server_fd_,
                                  reinterpret_cast<struct sockaddr*>(&client_addr),
                                  &addr_len);
        if (client_fd < 0) {
            if (errno == EINTR || errno == EBADF) break;
            std::cerr << "accept() failed: " << std::strerror(errno) << std::endl;
            continue;
        }

        // 设置超时
        struct timeval tv{};
        tv.tv_sec = opts_.socket_timeout_sec;
        ::setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        active_connections_.fetch_add(1, std::memory_order_relaxed);

        // 投递到线程池；队列满时阻塞
        pool_.enqueue([this, client_fd]() {
            handle_client(client_fd);
            active_connections_.fetch_sub(1, std::memory_order_relaxed);
        });
    }
}

// ==================== 客户端处理 ====================

void KVServer::handle_client(int client_fd) {
    register_client_fd(client_fd);

    resp::Parser parser;
    char buf[RECV_BUF_SIZE];

    while (running_.load(std::memory_order_acquire)) {
        ssize_t n = ::recv(client_fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            break; // 连接关闭或超时
        }

        auto commands = parser.feed(buf, static_cast<size_t>(n));

        for (const auto& cmd : commands) {
            resp::Value response = execute(cmd);
            std::string wire = resp::encode(response);
            const char* wbuf = wire.data();
            size_t to_write = wire.size();

            while (to_write > 0) {
                ssize_t written = ::send(client_fd, wbuf, to_write, MSG_NOSIGNAL);
                if (written < 0) {
                    if (errno == EINTR) continue;
                    goto close_conn;
                }
                wbuf += written;
                to_write -= written;
            }

            if (cmd.type == resp::Type::Array && !cmd.array.empty() &&
                cmd.array[0].type == resp::Type::BulkStr &&
                cmd.array[0].str == "QUIT") {
                goto close_conn;
            }
        }
    }

close_conn:
    unregister_client_fd(client_fd);
    ::close(client_fd);
}

// ==================== 命令分发 ====================

resp::Value KVServer::execute(const resp::Value& command) {
    if (command.type != resp::Type::Array || command.array.empty()) {
        return resp::err("protocol error: expected array");
    }

    const auto& args = command.array;
    if (args[0].type != resp::Type::BulkStr) {
        return resp::err("protocol error: command must be bulk string");
    }

    std::string cmd = args[0].str;
    // 转大写
    std::transform(cmd.begin(), cmd.end(), cmd.begin(),
                   [](unsigned char c) { return std::toupper(c); });

    // ================== 标准 Redis 命令 ==================

    if (cmd == "PING") {
        return resp::Value{resp::Type::SimpleStr, "PONG"};
    }

    if (cmd == "SET") {
        if (args.size() < 3) return resp::err("wrong number of arguments for SET");
        std::string key = args[1].str;
        std::string val = args[2].str;

        // 解析 EX seconds 参数
        int64_t ttl_sec = -1;
        for (size_t i = 3; i + 1 < args.size(); i++) {
            auto opt = args[i].str;
            std::transform(opt.begin(), opt.end(), opt.begin(),
                           [](unsigned char c) { return std::toupper(c); });
            if (opt == "EX") {
                ttl_sec = std::strtoll(args[++i].str.c_str(), nullptr, 10);
            }
        }

        if (!wal_.append_set("default", key, val, ttl_sec)) {
            return resp::err("WAL write failed");
        }
        store_.put("default", key, val);
        if (ttl_sec > 0) {
            ttl_.set_ttl("default", key, ttl_sec);
        }
        return resp::ok();
    }

    if (cmd == "GET") {
        if (args.size() < 2) return resp::err("wrong number of arguments for GET");
        // 惰性过期检查
        if (ttl_.check_and_expire("default", args[1].str, store_)) {
            return resp::null_bulk();
        }
        std::string val;
        if (store_.get("default", args[1].str, val)) {
            return resp::bulk_string(val);
        }
        return resp::null_bulk();
    }

    if (cmd == "DEL") {
        if (args.size() < 2) return resp::err("wrong number of arguments for DEL");
        int64_t deleted = 0;
        for (size_t i = 1; i < args.size(); i++) {
            wal_.append_del("default", args[i].str);
            if (store_.del("default", args[i].str)) {
                ttl_.remove("default", args[i].str);
                deleted++;
            }
        }
        return resp::integer(deleted);
    }

    if (cmd == "EXISTS") {
        if (args.size() < 2) return resp::err("wrong number of arguments for EXISTS");
        // 惰性过期：如果已过期，视为不存在
        ttl_.check_and_expire("default", args[1].str, store_);
        bool found = store_.exists("default", args[1].str);
        return resp::integer(found ? 1 : 0);
    }

    if (cmd == "KEYS") {
        if (args.size() < 2) return resp::err("wrong number of arguments for KEYS");
        std::string pattern = args[1].str;
        // 仅支持 "prefix*" 形式的简单匹配
        std::string prefix;
        if (!pattern.empty() && pattern.back() == '*') {
            prefix = pattern.substr(0, pattern.size() - 1);
        } else {
            prefix = pattern;
        }
        auto keys = store_.scan("default", prefix, 1000);
        std::vector<resp::Value> arr;
        arr.reserve(keys.size());
        for (auto& k : keys) {
            arr.push_back(resp::bulk_string(k));
        }
        return resp::array(arr);
    }

    if (cmd == "SCAN") {
        // SCAN cursor [MATCH pattern] [COUNT count]
        size_t cursor = 0;
        if (args.size() >= 2) {
            cursor = static_cast<size_t>(std::strtoull(args[1].str.c_str(), nullptr, 10));
        }
        std::string prefix;
        size_t count = 20;
        for (size_t i = 2; i < args.size(); i++) {
            auto upper = args[i].str;
            std::transform(upper.begin(), upper.end(), upper.begin(),
                           [](unsigned char c) { return std::toupper(c); });
            if (upper == "MATCH" && i + 1 < args.size()) {
                std::string pat = args[++i].str;
                if (!pat.empty() && pat.back() == '*') {
                    prefix = pat.substr(0, pat.size() - 1);
                } else {
                    prefix = pat;
                }
            } else if (upper == "COUNT" && i + 1 < args.size()) {
                count = static_cast<size_t>(std::strtoull(args[++i].str.c_str(), nullptr, 10));
            }
        }

        auto keys = store_.scan("default", prefix, count);

        // RESP 格式：*2\r\n :next_cursor\r\n *N\r\n ...keys...
        size_t next_cursor = (keys.size() == count) ? cursor + count : 0;

        std::vector<resp::Value> key_arr;
        key_arr.reserve(keys.size());
        for (auto& k : keys) {
            key_arr.push_back(resp::bulk_string(k));
        }

        std::vector<resp::Value> result;
        result.push_back(resp::bulk_string(std::to_string(next_cursor)));
        result.push_back(resp::array(key_arr));
        return resp::array(result);
    }

    if (cmd == "DBSIZE") {
        return resp::integer(static_cast<int64_t>(store_.total_size()));
    }

    if (cmd == "FLUSHDB") {
        store_.clear_namespace("default");
        return resp::ok();
    }

    if (cmd == "INFO") {
        std::ostringstream oss;
        oss << "# KVServer Stats\r\n";
        oss << "total_size:" << store_.total_size() << "\r\n";
        oss << "active_connections:" << active_connections_.load() << "\r\n";
        oss << "pool_workers:" << opts_.num_threads << "\r\n";
        oss << "pool_active:" << pool_.active_count() << "\r\n";
        oss << "pool_pending:" << pool_.pending_count() << "\r\n";
        return resp::bulk_string(oss.str());
    }

    if (cmd == "EXPIRE") {
        if (args.size() < 3) return resp::err("wrong number of arguments for EXPIRE");
        std::string key = args[1].str;
        int64_t ttl_sec = std::strtoll(args[2].str.c_str(), nullptr, 10);
        if (ttl_sec <= 0) return resp::err("invalid TTL");
        // 检查 key 是否存在
        ttl_.check_and_expire("default", key, store_);
        if (!store_.exists("default", key)) return resp::integer(0);
        wal_.append_expire("default", key, ttl_sec);
        ttl_.set_ttl("default", key, ttl_sec);
        return resp::integer(1);
    }

    if (cmd == "PERSIST") {
        if (args.size() < 2) return resp::err("wrong number of arguments for PERSIST");
        wal_.append_persist("default", args[1].str);
        return resp::integer(ttl_.persist("default", args[1].str) ? 1 : 0);
    }

    if (cmd == "TTL") {
        if (args.size() < 2) return resp::err("wrong number of arguments for TTL");
        // 先检查是否已过期
        ttl_.check_and_expire("default", args[1].str, store_);
        if (!store_.exists("default", args[1].str)) return resp::integer(-2);
        return resp::integer(ttl_.get_ttl("default", args[1].str));
    }

    if (cmd == "QUIT") {
        return resp::ok();
    }

    // ================== 扩展 Namespace 命令 ==================

    if (cmd == "NS_SET") {
        if (args.size() < 4) return resp::err("usage: NS_SET ns key value");
        std::string ns = args[1].str, key = args[2].str, val = args[3].str;

        int64_t ttl_sec = -1;
        for (size_t i = 4; i + 1 < args.size(); i++) {
            auto opt = args[i].str;
            std::transform(opt.begin(), opt.end(), opt.begin(),
                           [](unsigned char c) { return std::toupper(c); });
            if (opt == "EX") {
                ttl_sec = std::strtoll(args[++i].str.c_str(), nullptr, 10);
            }
        }

        if (!wal_.append_set(ns, key, val, ttl_sec)) {
            return resp::err("WAL write failed");
        }
        store_.put(ns, key, val);
        if (ttl_sec > 0) {
            ttl_.set_ttl(ns, key, ttl_sec);
        }
        return resp::ok();
    }

    if (cmd == "NS_GET") {
        if (args.size() < 3) return resp::err("usage: NS_GET ns key");
        if (ttl_.check_and_expire(args[1].str, args[2].str, store_)) {
            return resp::null_bulk();
        }
        std::string val;
        if (store_.get(args[1].str, args[2].str, val)) {
            return resp::bulk_string(val);
        }
        return resp::null_bulk();
    }

    if (cmd == "NS_DEL") {
        if (args.size() < 3) return resp::err("usage: NS_DEL ns key");
        wal_.append_del(args[1].str, args[2].str);
        bool ok = store_.del(args[1].str, args[2].str);
        if (ok) ttl_.remove(args[1].str, args[2].str);
        return resp::integer(ok ? 1 : 0);
    }

    if (cmd == "NS_EXISTS") {
        if (args.size() < 3) return resp::err("usage: NS_EXISTS ns key");
        bool found = store_.exists(args[1].str, args[2].str);
        return resp::integer(found ? 1 : 0);
    }

    if (cmd == "NS_SCAN") {
        if (args.size() < 2) return resp::err("usage: NS_SCAN ns [prefix] [count]");
        std::string ns = args[1].str;
        std::string prefix;
        size_t count = 20;
        if (args.size() >= 3) prefix = args[2].str;
        if (args.size() >= 4) count = static_cast<size_t>(std::strtoull(args[3].str.c_str(), nullptr, 10));
        auto keys = store_.scan(ns, prefix, count);
        std::vector<resp::Value> arr;
        arr.reserve(keys.size());
        for (auto& k : keys) arr.push_back(resp::bulk_string(k));
        return resp::array(arr);
    }

    if (cmd == "NS_KEYS") {
        // NS_KEYS ns → 列出某 namespace 下所有 key
        if (args.size() < 2) return resp::err("usage: NS_KEYS ns");
        auto keys = store_.scan(args[1].str, "", 10000);
        std::vector<resp::Value> arr;
        arr.reserve(keys.size());
        for (auto& k : keys) arr.push_back(resp::bulk_string(k));
        return resp::array(arr);
    }

    if (cmd == "NS_LIST") {
        auto ns = store_.list_namespaces();
        std::vector<resp::Value> arr;
        arr.reserve(ns.size());
        for (auto& n : ns) arr.push_back(resp::bulk_string(n));
        return resp::array(arr);
    }

    if (cmd == "NS_FLUSH") {
        if (args.size() < 2) return resp::err("usage: NS_FLUSH ns");
        store_.clear_namespace(args[1].str);
        return resp::ok();
    }

    return resp::err("unknown command '" + args[0].str + "'");
}

} // namespace kvstore