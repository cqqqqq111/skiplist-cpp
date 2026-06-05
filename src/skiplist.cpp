#include "skiplist.h"
#include <chrono>
#include <sstream>
#include <filesystem>
#include <thread>
#include <algorithm>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

namespace kvstore {

// ── thread_local RNG ─────────────────────────────

template<typename K, typename V, typename C>
thread_local std::mt19937 SkipList<K, V, C>::tls_rng_(
    static_cast<uint32_t>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    )
);

template<typename K, typename V, typename C>
thread_local std::uniform_real_distribution<double> SkipList<K, V, C>::tls_dist_(0.0, 1.0);

// ── 构造 / 析构 ──────────────────────────────────

template<typename K, typename V, typename Compare>
SkipList<K, V, Compare>::SkipList(const Config& config)
    : config_(config) {
    K dummy_key{};
    V dummy_value{};
    header_ = new NodeType(dummy_key, dummy_value, config_.max_level);
}

template<typename K, typename V, typename Compare>
SkipList<K, V, Compare>::~SkipList() {
    clear();
    delete header_;
}

// ── 随机层数 ─────────────────────────────────────

template<typename K, typename V, typename Compare>
int SkipList<K, V, Compare>::get_random_level() {
    if (config_.probability == 0.5) {
        uint32_t r = static_cast<uint32_t>(tls_rng_());
        if (r == 0) return config_.max_level;
        int level = __builtin_ctz(r);
        return (level < config_.max_level) ? level : config_.max_level;
    }
    int level = 0;
    while (level < config_.max_level && tls_dist_(tls_rng_) < config_.probability) {
        level++;
    }
    return level;
}

template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::NodeType*
SkipList<K, V, Compare>::create_node(const K& key, const V& value, int level) {
    return new NodeType(key, value, level);
}

// ── lock-free 查询 ────────────────────────────────

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::get(const K& key, V& value) const {
    int cur_level = current_level_.load(std::memory_order_acquire);
    NodeType* current = header_;

    for (int i = cur_level; i >= 0; i--) {
        NodeType* next = current->get_next(i);
        while (next && comp_(next->get_key(), key)) {
            current = next;
            next = current->get_next(i);
        }
    }

    NodeType* candidate = current->get_next(0);
    if (config_.enable_stats) {
        total_searches_.fetch_add(1, std::memory_order_relaxed);
    }
    if (candidate && key_equals(candidate->get_key(), key)) {
        value = candidate->get_value();
        return true;
    }
    return false;
}

// ── lock-free contains ───────────────────────────

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::contains(const K& key) const {
    int cur_level = current_level_.load(std::memory_order_acquire);
    NodeType* current = header_;

    for (int i = cur_level; i >= 0; i--) {
        NodeType* next = current->get_next(i);
        while (next && comp_(next->get_key(), key)) {
            current = next;
            next = current->get_next(i);
        }
    }

    NodeType* candidate = current->get_next(0);
    if (config_.enable_stats) {
        total_searches_.fetch_add(1, std::memory_order_relaxed);
    }
    return candidate && key_equals(candidate->get_key(), key);
}

// ── lock-free insert (CAS + retry) ────────────────

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::insert(const K& key, const V& value) {
    NodeType* update[MAX_LEVEL_CAP + 1] = {nullptr};
    int cur_level;

    for (int attempt = 0; ; attempt++) {
        cur_level = current_level_.load(std::memory_order_acquire);

        // Phase 1: 寻找各层前驱 (遍历所有可能层数，确保 update 全部初始化)
        NodeType* current = header_;
        for (int i = config_.max_level; i >= 0; i--) {
            NodeType* next = current->get_next(i);
            while (next && comp_(next->get_key(), key)) {
                current = next;
                next = current->get_next(i);
            }
            update[i] = current;
        }

        // Phase 2: 检查是否已存在
        NodeType* existing = update[0]->get_next(0);
        if (existing && key_equals(existing->get_key(), key)) {
            existing->set_value(value);
            if (config_.enable_stats) {
                total_inserts_.fetch_add(1, std::memory_order_relaxed);
            }
            return false;
        }

        // Phase 3: 创建新节点
        int new_level = get_random_level();
        NodeType* new_node = create_node(key, value, new_level);

        // 设置新节点各层 forward
        for (int i = 0; i <= new_level; i++) {
            new_node->store_next(i, update[i]->get_next(i));
        }

        // Phase 4: CAS 插入第 0 层 (线性化点)
        NodeType* expected0 = new_node->get_next(0);
        if (!update[0]->cas_next(0, expected0, new_node)) {
            // CAS 失败 — 有并发冲突
            delete new_node;
            continue; // 重试
        }

        // Phase 5: CAS 插入高层 (update[i] 已全量初始化，无需重找)
        for (int i = 1; i <= new_level; i++) {
            NodeType* expected = new_node->get_next(i);
            update[i]->cas_next(i, expected, new_node);
        }

        // Phase 6: 更新 current_level_
        if (new_level > cur_level) {
            int expected_old = cur_level;
            current_level_.compare_exchange_weak(expected_old, new_level,
                std::memory_order_release, std::memory_order_relaxed);
        }

        element_count_.fetch_add(1, std::memory_order_relaxed);
        if (config_.enable_stats) {
            total_inserts_.fetch_add(1, std::memory_order_relaxed);
        }
        return true;
    }
}

// ── lock-free remove (两阶段: 标记 → 摘除) ────────

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::remove(const K& key) {
    NodeType* update[MAX_LEVEL_CAP + 1] = {nullptr};

    for (int attempt = 0; ; attempt++) {
        int cur_level = current_level_.load(std::memory_order_acquire);
        NodeType* target = nullptr;

        // Phase 1: 寻找前驱和目标 (全层搜索)
        NodeType* current = header_;
        for (int i = config_.max_level; i >= 0; i--) {
            NodeType* next = current->get_next(i);
            while (next && comp_(next->get_key(), key)) {
                current = next;
                next = current->get_next(i);
            }
            update[i] = current;
        }

        target = update[0]->get_next(0);

        // 目标不存在
        if (!target || !key_equals(target->get_key(), key)) {
            return false;
        }

        int target_level = target->get_level();

        // Phase 2: 从高层向低层标记 (logical delete)
        bool mark_ok = true;
        for (int i = target_level; i >= 1; i--) {
            NodeType* expected = target->get_next(i);
            for (int mr = 0; mr < 10; mr++) {
                if (target->try_mark_next(i, expected)) break;
                if (ptr_is_marked(expected)) break;
                if (mr == 9) mark_ok = false;
            }
        }

        // Phase 3: 标记第 0 层 (线性化点)
        NodeType* expected0 = target->get_next(0);
        bool level0_marked = false;
        for (int mr = 0; mr < 10; mr++) {
            if (target->try_mark_next(0, expected0)) { level0_marked = true; break; }
            if (ptr_is_marked(expected0)) { level0_marked = true; break; }
        }

        if (!level0_marked) {
            // 标记失败——并发冲突，重试整个删除
            continue;
        }

        // Phase 4: 物理摘除 (best-effort)
        for (int i = 0; i <= cur_level; i++) {
            NodeType* nxt = update[i]->get_next(i);
            if (nxt == target) {
                NodeType* after = target->get_next(i);
                NodeType* exp = target;
                update[i]->cas_next(i, exp, after);
            }
        }

        // Phase 5: 延迟释放
        {
            std::lock_guard<std::mutex> lock(garbage_mutex_);
            garbage_list_.push_back(target);
        }

        element_count_.fetch_sub(1, std::memory_order_relaxed);
        if (config_.enable_stats) {
            total_deletes_.fetch_add(1, std::memory_order_relaxed);
        }
        return true;
    }
}

// ── 批量插入 (逐条 CAS，不持全局锁) ────────────────

template<typename K, typename V, typename Compare>
size_t SkipList<K, V, Compare>::batch_insert(const std::vector<std::pair<K, V>>& entries) {
    size_t success_count = 0;
    for (const auto& [key, value] : entries) {
        if (insert(key, value)) success_count++;
    }
    return success_count;
}

// ── 范围查询 (lock-free 遍历) ─────────────────────

template<typename K, typename V, typename Compare>
std::vector<std::pair<K, V>>
SkipList<K, V, Compare>::range_query(const K& start, const K& end) const {
    std::vector<std::pair<K, V>> result;

    NodeType* current = header_->get_next(0);
    while (current && comp_(current->get_key(), start)) {
        current = current->get_next(0);
    }
    while (current && !comp_(end, current->get_key())) {
        result.emplace_back(current->get_key(), current->get_value());
        current = current->get_next(0);
    }
    return result;
}

// ── 迭代器 ───────────────────────────────────────

template<typename K, typename V, typename Compare>
auto SkipList<K, V, Compare>::begin() const -> IteratorType {
    return IteratorType(header_->get_next(0));
}
template<typename K, typename V, typename Compare>
auto SkipList<K, V, Compare>::end() const -> IteratorType {
    return IteratorType(nullptr);
}
template<typename K, typename V, typename Compare>
auto SkipList<K, V, Compare>::begin() -> IteratorType {
    return IteratorType(header_->get_next(0));
}
template<typename K, typename V, typename Compare>
auto SkipList<K, V, Compare>::end() -> IteratorType {
    return IteratorType(nullptr);
}

template<typename K, typename V, typename Compare>
auto SkipList<K, V, Compare>::find(const K& key) -> IteratorType {
    int cur_level = current_level_.load(std::memory_order_acquire);
    NodeType* current = header_;
    for (int i = cur_level; i >= 0; i--) {
        NodeType* next = current->get_next(i);
        while (next && comp_(next->get_key(), key)) {
            current = next;
            next = current->get_next(i);
        }
    }
    NodeType* candidate = current->get_next(0);
    if (candidate && key_equals(candidate->get_key(), key)) {
        return IteratorType(candidate);
    }
    return end();
}

// ── 持久化 ───────────────────────────────────────

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::dump_to_file(const std::string& filename) {
    std::string path = filename.empty() ? config_.data_file : filename;

    try {
        std::filesystem::path p(path);
        if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path());
    } catch (const std::exception& e) {
        std::cerr << "Failed to create directory: " << e.what() << std::endl;
        return false;
    }

    std::string tmp_name = path + ".tmp." + std::to_string(::getpid());
    int fd = ::open(tmp_name.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;

    NodeType* current = header_->get_next(0);
    while (current) {
        std::ostringstream oss;
        oss << current->get_key() << ":" << current->get_value() << "\n";
        std::string line = oss.str();
        const char* buf = line.data();
        size_t to_write = line.size();
        while (to_write > 0) {
            ssize_t written = ::write(fd, buf, to_write);
            if (written < 0) { ::close(fd); ::unlink(tmp_name.c_str()); return false; }
            buf += written; to_write -= written;
        }
        current = current->get_next(0);
    }

    if (::fsync(fd) < 0) { ::close(fd); ::unlink(tmp_name.c_str()); return false; }
    ::close(fd);

    std::error_code ec;
    std::filesystem::rename(tmp_name, path, ec);
    if (ec) { ::unlink(tmp_name.c_str()); return false; }

    std::cout << "Dumped " << element_count_.load(std::memory_order_relaxed)
              << " entries to " << path << std::endl;
    return true;
}

template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::LoadResult
SkipList<K, V, Compare>::load_from_file(const std::string& filename) {
    std::string path = filename.empty() ? config_.data_file : filename;
    std::ifstream file(path);
    LoadResult res;
    if (!file.is_open()) { res.ok = false; return res; }

    std::vector<std::pair<K, V>> entries;
    std::string line;
    size_t skipped = 0;

    while (std::getline(file, line)) {
        size_t pos = line.find(':');
        if (pos == std::string::npos) { skipped++; continue; }
        std::istringstream ks(line.substr(0, pos)), vs(line.substr(pos + 1));
        K key; V value;
        if (!(ks >> key) || !(vs >> value)) { skipped++; continue; }
        entries.emplace_back(std::move(key), std::move(value));
    }
    file.close();

    for (auto& [k, v] : entries) {
        if (insert(k, v)) res.loaded++;  // 逐条 CAS 插入
    }

    res.skipped = skipped;
    std::cout << "Loaded " << res.loaded << " entries from " << path << std::endl;
    return res;
}

// ── clear (安全释放所有节点) ─────────────────────

template<typename K, typename V, typename Compare>
void SkipList<K, V, Compare>::clear() {
    // 重置 header forward
    int cl = current_level_.load(std::memory_order_acquire);
    for (int i = 0; i <= cl; i++) {
        header_->store_next(i, nullptr);
    }
    current_level_.store(0, std::memory_order_release);

    // 释放第 0 层所有活跃节点
    NodeType* current = header_->get_next(0);
    while (current) {
        NodeType* next = current->get_next(0);
        delete current;
        current = next;
    }

    // 释放 garbage list
    std::lock_guard<std::mutex> lock(garbage_mutex_);
    for (auto* n : garbage_list_) delete n;
    garbage_list_.clear();

    element_count_.store(0, std::memory_order_relaxed);
}

// ── display / stats ──────────────────────────────

template<typename K, typename V, typename Compare>
void SkipList<K, V, Compare>::display() const {
    int cl = current_level_.load(std::memory_order_acquire);
    std::cout << "\n========== Skip List ==========" << std::endl;
    for (int i = cl; i >= 0; i--) {
        NodeType* node = header_->get_next(i);
        std::cout << "Level " << i << ": ";
        while (node) {
            std::cout << node->get_key() << ":" << node->get_value() << " -> ";
            node = node->get_next(i);
        }
        std::cout << "NULL" << std::endl;
    }
    std::cout << "================================\n" << std::endl;
}

template<typename K, typename V, typename Compare>
void SkipList<K, V, Compare>::print_stats() const {
    std::cout << "\n========== Statistics ==========" << std::endl;
    std::cout << "Total inserts:  " << total_inserts_.load(std::memory_order_relaxed) << std::endl;
    std::cout << "Total deletes:  " << total_deletes_.load(std::memory_order_relaxed) << std::endl;
    std::cout << "Total searches: " << total_searches_.load(std::memory_order_relaxed) << std::endl;
    std::cout << "Current size:   " << element_count_.load(std::memory_order_relaxed) << std::endl;
    std::cout << "Current level:  " << current_level_.load(std::memory_order_acquire) << std::endl;
    std::cout << "Type:           lock-free (CAS)" << std::endl;
    std::cout << "================================" << std::endl;
}

// ── 显式实例化 ────────────────────────────────────

template class SkipList<int, std::string, std::less<int>>;
template class SkipList<std::string, std::string, std::less<std::string>>;

} // namespace kvstore