
#include "wal.h"
#include "namespace_store.h"
#include "ttl_manager.h"

#include <cstring>
#include <cerrno>
#include <iostream>
#include <sstream>
#include <cstdio>

#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

namespace kvstore {

WAL::~WAL() {
    close();
}

bool WAL::open(const std::string& path) {
    path_ = path;
    fd_ = ::open(path_.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd_ < 0) {
        std::cerr << "WAL open failed: " << path_ << " errno=" << errno
                  << " (" << std::strerror(errno) << ")" << std::endl;
        return false;
    }
    return true;
}

void WAL::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

// ==================== 转义 ====================

std::string WAL::escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\t': out += "\\t";  break;
        case '\n': out += "\\n";  break;
        default:   out += c;      break;
        }
    }
    return out;
}

std::string WAL::unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            switch (s[i + 1]) {
            case '\\': out += '\\'; i++; break;
            case 't':  out += '\t'; i++; break;
            case 'n':  out += '\n'; i++; break;
            default:   out += s[i];      break;
            }
        } else {
            out += s[i];
        }
    }
    return out;
}

// ==================== 追加 ====================

bool WAL::append_set(const std::string& ns, const std::string& key,
                     const std::string& val, int64_t ttl_seconds) {
    std::string payload = val;
    if (ttl_seconds > 0) {
        payload += T_SEP;
        payload += std::to_string(ttl_seconds);
    }
    return write_record('S', ns, key, payload);
}

bool WAL::append_del(const std::string& ns, const std::string& key) {
    return write_record('D', ns, key, "");
}

bool WAL::append_expire(const std::string& ns, const std::string& key,
                        int64_t ttl_seconds) {
    return write_record('T', ns, key, std::to_string(ttl_seconds));
}

bool WAL::append_persist(const std::string& ns, const std::string& key) {
    return write_record('P', ns, key, "");
}

bool WAL::write_record(char op, const std::string& ns,
                       const std::string& key, const std::string& val) {
    if (fd_ < 0) {
        std::cerr << "WAL not open" << std::endl;
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    // 格式: op<TAB>ns<TAB>key[<TAB>val]\n
    std::string line;
    line.reserve(ns.size() + key.size() + val.size() + 16);
    line += op;
    line += T_SEP;
    line += escape(ns);
    line += T_SEP;
    line += escape(key);
    if (!val.empty()) {
        line += T_SEP;
        line += escape(val);
    }
    line += '\n';

    const char* buf = line.data();
    size_t to_write = line.size();
    while (to_write > 0) {
        ssize_t written = ::write(fd_, buf, to_write);
        if (written < 0) {
            if (errno == EINTR) continue;
            std::cerr << "WAL write failed: errno=" << errno
                      << " (" << std::strerror(errno) << ")" << std::endl;
            return false;
        }
        buf += written;
        to_write -= written;
    }

    if (::fsync(fd_) < 0) {
        std::cerr << "WAL fsync failed: errno=" << errno
                  << " (" << std::strerror(errno) << ")" << std::endl;
        return false;
    }

    return true;
}

// ==================== 重放 ====================

size_t WAL::replay(NamespaceStore<std::string>& store, TTLManager* ttl) {
    if (path_.empty()) return 0;

    struct stat st;
    if (::stat(path_.c_str(), &st) < 0) return 0;
    if (st.st_size == 0) return 0;

    int rfd = ::open(path_.c_str(), O_RDONLY);
    if (rfd < 0) {
        std::cerr << "WAL replay: cannot open " << path_
                  << " errno=" << errno << std::endl;
        return 0;
    }

    std::string content;
    content.resize(static_cast<size_t>(st.st_size));
    ssize_t total = 0;
    while (total < st.st_size) {
        ssize_t n = ::read(rfd, &content[total],
                           static_cast<size_t>(st.st_size) - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            std::cerr << "WAL replay: read failed errno=" << errno << std::endl;
            ::close(rfd);
            return 0;
        }
        if (n == 0) break;
        total += n;
    }
    ::close(rfd);

    std::istringstream iss(content);
    std::string line;
    size_t count = 0;
    size_t line_no = 0;

    while (std::getline(iss, line)) {
        line_no++;
        if (line.empty()) continue;
        if (line.size() < 3) continue;

        char op = line[0];

        size_t t1 = line.find(T_SEP);
        if (t1 == std::string::npos || t1 + 1 >= line.size()) continue;

        size_t t2 = line.find(T_SEP, t1 + 1);
        if (t2 == std::string::npos || t2 + 1 >= line.size()) continue;

        std::string ns = unescape(line.substr(t1 + 1, t2 - t1 - 1));

        size_t t3 = line.find(T_SEP, t2 + 1);
        std::string key, v1, v2;

        if (t3 == std::string::npos) {
            key = unescape(line.substr(t2 + 1));
        } else {
            key = unescape(line.substr(t2 + 1, t3 - t2 - 1));

            size_t t4 = line.find(T_SEP, t3 + 1);
            if (t4 == std::string::npos) {
                v1 = unescape(line.substr(t3 + 1));
            } else {
                v1 = unescape(line.substr(t3 + 1, t4 - t3 - 1));
                v2 = unescape(line.substr(t4 + 1));
            }
        }

        switch (op) {
        case 'S':
            store.put(ns, key, v1);
            if (!v2.empty() && ttl) {
                ttl->set_expiry_raw(ns, key, std::stoll(v2));
            }
            count++;
            break;
        case 'D':
            store.del(ns, key);
            if (ttl) ttl->remove(ns, key);
            count++;
            break;
        case 'T': // EXPIRE
            if (ttl) {
                ttl->set_expiry_raw(ns, key, std::stoll(v1));
            }
            count++;
            break;
        case 'P': // PERSIST
            if (ttl) {
                ttl->persist(ns, key);
            }
            count++;
            break;
        default:
            break;
        }
    }

    std::cout << "WAL replay: recovered " << count << " entries from "
              << path_ << std::endl;

    truncate();
    return count;
}

// ==================== 截断 ====================

void WAL::truncate() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }

    int tfd = ::open(path_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (tfd >= 0) {
        ::close(tfd);
    }

    if (!path_.empty()) {
        fd_ = ::open(path_.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    }
}

} // namespace kvstore