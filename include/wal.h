#ifndef SKIPLIST_WAL_H
#define SKIPLIST_WAL_H

#include <string>
#include <mutex>
#include <cstddef>

namespace kvstore {

template<typename V> class NamespaceStore;
class TTLManager;

// Write-Ahead Log：所有写操作先 append + fsync 到 WAL，再更新内存
// 崩溃恢复时重放 WAL，保证数据不丢
// WAL 记录格式:  op<TAB>ns<TAB>key[<TAB>val][<TAB>extra]
//   S = SET, D = DEL, T = expire/TTL, P = persist
class WAL {
public:
    WAL() = default;
    ~WAL();

    WAL(const WAL&) = delete;
    WAL& operator=(const WAL&) = delete;

    bool open(const std::string& path);

    // SET 记录（可选 TTL）
    bool append_set(const std::string& ns, const std::string& key,
                    const std::string& val, int64_t ttl_seconds = -1);

    // DEL 记录
    bool append_del(const std::string& ns, const std::string& key);

    // EXPIRE / TTL 记录
    bool append_expire(const std::string& ns, const std::string& key,
                       int64_t ttl_seconds);

    // PERSIST 记录
    bool append_persist(const std::string& ns, const std::string& key);

    // 重放 WAL 到 store + ttl_manager，返回恢复的条数
    size_t replay(NamespaceStore<std::string>& store, TTLManager* ttl = nullptr);

    // 截断 WAL（清空文件内容）
    void truncate();

    void close();

private:
    // 追加一行并 fsync
    bool write_record(char op, const std::string& ns,
                      const std::string& key, const std::string& val);

    static std::string escape(const std::string& s);
    static std::string unescape(const std::string& s);

    int fd_ = -1;
    std::string path_;
    std::mutex mutex_;
    static constexpr char T_SEP = '\t';
};

} // namespace kvstore

#endif