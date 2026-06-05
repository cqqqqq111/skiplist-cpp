#include "kv_server.h"
#include <iostream>
#include <cstring>
#include <csignal>
#include <getopt.h>

static void print_usage(const char* prog) {
    std::cout << "Usage: " << prog << " [options]\n"
              << "Options:\n"
              << "  -h, --help          Show this help\n"
              << "  -p, --port PORT     Listen port (default: 9736)\n"
              << "  -b, --bind ADDR     Bind address (default: 127.0.0.1)\n"
              << "  -m, --max-conn N    Max connections (default: 200)\n"
              << "  -t, --timeout SEC   Socket timeout in seconds (default: 30)\n"
              << "  -l, --max-level N   SkipList max level (default: 18)\n"
              << "  -d, --data-file PATH Data file path (default: ./store/dumpFile)\n";
}

int main(int argc, char* argv[]) {
    kvstore::KVServer::Options opts;
    kvstore::Config store_cfg;
    store_cfg.max_level = 18;
    store_cfg.enable_stats = true;

    // 解析命令行参数
    static struct option long_opts[] = {
        {"help",       no_argument,       nullptr, 'h'},
        {"port",       required_argument, nullptr, 'p'},
        {"bind",       required_argument, nullptr, 'b'},
        {"max-conn",   required_argument, nullptr, 'm'},
        {"timeout",    required_argument, nullptr, 't'},
        {"max-level",  required_argument, nullptr, 'l'},
        {"data-file",  required_argument, nullptr, 'd'},
        {nullptr, 0, nullptr, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "hp:b:m:t:l:d:", long_opts, nullptr)) != -1) {
        switch (opt) {
        case 'h': print_usage(argv[0]); return 0;
        case 'p': opts.port = std::atoi(optarg); break;
        case 'b': opts.bind_addr = optarg; break;
        case 'm': opts.max_connections = std::atoi(optarg); break;
        case 't': opts.socket_timeout_sec = std::atoi(optarg); break;
        case 'l': store_cfg.max_level = std::atoi(optarg); break;
        case 'd': store_cfg.data_file = optarg; break;
        default: print_usage(argv[0]); return 1;
        }
    }

    // 阻塞 SIGPIPE —— 客户端断开时 write 会返回 EPIPE 而非信号杀进程
    ::signal(SIGPIPE, SIG_IGN);

    kvstore::KVServer server(opts, store_cfg);

    if (!server.start()) {
        std::cerr << "Failed to start server" << std::endl;
        return 1;
    }

    std::cout << "=== SkipList KV Server ===" << std::endl;
    std::cout << "Listening on " << opts.bind_addr << ":" << opts.port << std::endl;
    std::cout << "Max connections: " << opts.max_connections << std::endl;
    std::cout << "Data file: " << store_cfg.data_file << std::endl;
    std::cout << "Use redis-cli: redis-cli -p " << opts.port << std::endl;
    std::cout << "Press Ctrl-C to stop" << std::endl;

    // 阻塞 SIGINT / SIGTERM，防止默认动作直接杀进程
    // sigwait 要求信号在调用前已被阻塞
    sigset_t sigset;
    sigemptyset(&sigset);
    sigaddset(&sigset, SIGINT);
    sigaddset(&sigset, SIGTERM);
    ::pthread_sigmask(SIG_BLOCK, &sigset, nullptr);

    int sig = 0;
    ::sigwait(&sigset, &sig);

    std::cout << "\nShutting down..." << std::endl;

    // 停止 TTL 后台线程
    server.ttl().stop_cleanup_thread();

    // dump 全量持久化 → 截断 WAL（数据已在 dump 中）
    server.store().dump(store_cfg.data_file);
    server.wal().truncate();
    std::cout << "WAL truncated (data persisted to dump)" << std::endl;

    server.stop();
    server.join();

    std::cout << "Server stopped." << std::endl;
    return 0;
}