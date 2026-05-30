#include "skiplist.h"
#include <chrono>
#include <sstream>
#include <filesystem>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

namespace kvstore {

template<typename K, typename V, typename Compare>
SkipList<K, V, Compare>::SkipList(const Config& config)
    : config_(config), current_level_(0), element_count_(0),
      rng_(std::chrono::steady_clock::now().time_since_epoch().count()),
      dist_(0.0, 1.0) {

    K dummy_key{};
    V dummy_value{};
    header_ = new NodeType(dummy_key, dummy_value, config_.max_level);
}

template<typename K, typename V, typename Compare>
SkipList<K, V, Compare>::~SkipList() {
    clear();
    delete header_;
}

// 优化：利用 __builtin_ctz 单次随机数生成层数，避免逐次循环
// p=0.5 时几何分布等价于 __builtin_ctz(random_bits)
template<typename K, typename V, typename Compare>
int SkipList<K, V, Compare>::get_random_level() {
    if (config_.probability == 0.5) {
        // 快速路径：p=0.5 时用硬件指令统计尾随零
        uint32_t r = static_cast<uint32_t>(rng_());
        if (r == 0) return config_.max_level;
        int level = __builtin_ctz(r);
        return (level < config_.max_level) ? level : config_.max_level;
    }
    // 通用路径：其他概率值回退到循环方式
    int level = 0;
    while (level < config_.max_level && dist_(rng_) < config_.probability) {
        level++;
    }
    return level;
}

template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::NodeType*
SkipList<K, V, Compare>::create_node(const K& key, const V& value, int level) {
    return new NodeType(key, value, level);
}

// 无锁插入 —— 调用者必须持有 mutex_
template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::insert_unsafe(const K& key, const V& value) {
    std::vector<NodeType*> update(config_.max_level + 1, nullptr);
    NodeType* current = header_;

    for (int i = current_level_; i >= 0; i--) {
        while (current->get_next(i) && comp_(current->get_next(i)->get_key(), key)) {
            current = current->get_next(i);
        }
        update[i] = current;
    }

    current = current->get_next(0);

    // 用 Compare 判断相等，而非 operator==
    if (current && key_equals(current->get_key(), key)) {
        if (config_.enable_stats) {
            total_inserts_.fetch_add(1, std::memory_order_relaxed);
        }
        return false;
    }

    int new_level = get_random_level();
    if (new_level > current_level_) {
        for (int i = current_level_ + 1; i <= new_level; i++) {
            update[i] = header_;
        }
        current_level_ = new_level;
    }

    NodeType* new_node = create_node(key, value, new_level);
    for (int i = 0; i <= new_level; i++) {
        new_node->set_next(i, update[i]->get_next(i));
        update[i]->set_next(i, new_node);
    }

    element_count_.fetch_add(1, std::memory_order_relaxed);
    if (config_.enable_stats) {
        total_inserts_.fetch_add(1, std::memory_order_relaxed);
    }
    return true;
}

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::insert(const K& key, const V& value) {
    std::unique_lock lock(mutex_);
    return insert_unsafe(key, value);
}

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::remove(const K& key) {
    std::unique_lock lock(mutex_);

    std::vector<NodeType*> update(config_.max_level + 1, nullptr);
    NodeType* current = header_;

    for (int i = current_level_; i >= 0; i--) {
        while (current->get_next(i) && comp_(current->get_next(i)->get_key(), key)) {
            current = current->get_next(i);
        }
        update[i] = current;
    }

    current = current->get_next(0);

    if (!current || !key_equals(current->get_key(), key)) {
        return false;
    }

    for (int i = 0; i <= current_level_; i++) {
        if (update[i]->get_next(i) != current) break;
        update[i]->set_next(i, current->get_next(i));
    }

    while (current_level_ > 0 && !header_->get_next(current_level_)) {
        current_level_--;
    }

    delete current;
    element_count_.fetch_sub(1, std::memory_order_relaxed);
    if (config_.enable_stats) {
        total_deletes_.fetch_add(1, std::memory_order_relaxed);
    }

    return true;
}

// 无锁查询 —— 调用者必须持有 mutex_（共享锁即可）
template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::get_unsafe(const K& key, V& value) const {
    NodeType* current = header_;

    for (int i = current_level_; i >= 0; i--) {
        while (current->get_next(i) && comp_(current->get_next(i)->get_key(), key)) {
            current = current->get_next(i);
        }
    }

    current = current->get_next(0);

    if (current && key_equals(current->get_key(), key)) {
        value = current->get_value();
        if (config_.enable_stats) {
            total_searches_.fetch_add(1, std::memory_order_relaxed);
        }
        return true;
    }

    if (config_.enable_stats) {
        total_searches_.fetch_add(1, std::memory_order_relaxed);
    }
    return false;
}

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::get(const K& key, V& value) const {
    std::shared_lock lock(mutex_);
    return get_unsafe(key, value);
}

// 优化：不创建 V 临时变量，直接实现
template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::contains(const K& key) const {
    std::shared_lock lock(mutex_);

    NodeType* current = header_;
    for (int i = current_level_; i >= 0; i--) {
        while (current->get_next(i) && comp_(current->get_next(i)->get_key(), key)) {
            current = current->get_next(i);
        }
    }
    current = current->get_next(0);

    if (config_.enable_stats) {
        total_searches_.fetch_add(1, std::memory_order_relaxed);
    }
    return current && key_equals(current->get_key(), key);
}

// 优化：批量插入只需锁一次
template<typename K, typename V, typename Compare>
size_t SkipList<K, V, Compare>::batch_insert(const std::vector<std::pair<K, V>>& entries) {
    std::unique_lock lock(mutex_);
    size_t success_count = 0;
    for (const auto& [key, value] : entries) {
        if (insert_unsafe(key, value)) {
            success_count++;
        }
    }
    return success_count;
}

template<typename K, typename V, typename Compare>
std::vector<std::pair<K, V>>
SkipList<K, V, Compare>::range_query(const K& start, const K& end) const {
    std::shared_lock lock(mutex_);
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

template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::IteratorType
SkipList<K, V, Compare>::begin() const {
    return IteratorType(header_->get_next(0));
}

template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::IteratorType
SkipList<K, V, Compare>::end() const {
    return IteratorType(nullptr);
}

template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::IteratorType
SkipList<K, V, Compare>::begin() {
    return IteratorType(header_->get_next(0));
}

template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::IteratorType
SkipList<K, V, Compare>::end() {
    return IteratorType(nullptr);
}

// 优化：避免双重查找 —— 之前先调 get() 走一遍完整查找，
// 找到后又从 header 沿第 0 层再扫一遍。现在和 get 共享查找路径。
template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::IteratorType
SkipList<K, V, Compare>::find(const K& key) {
    std::shared_lock lock(mutex_);

    NodeType* current = header_;
    for (int i = current_level_; i >= 0; i--) {
        while (current->get_next(i) && comp_(current->get_next(i)->get_key(), key)) {
            current = current->get_next(i);
        }
    }
    current = current->get_next(0);

    if (current && key_equals(current->get_key(), key)) {
        return IteratorType(current);
    }
    return end();
}

template<typename K, typename V, typename Compare>
bool SkipList<K, V, Compare>::dump_to_file(const std::string& filename) {
    std::string path = filename.empty() ? config_.data_file : filename;

    // Ensure parent directory exists
    try {
        std::filesystem::path p(path);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
    } catch (const std::exception& e) {
        std::cerr << "Failed to create directory for path " << path << ": " << e.what() << std::endl;
        return false;
    }

    std::filesystem::path p(path);
    std::string tmp_name = path + ".tmp." + std::to_string(::getpid());

    int fd = -1;
    try {
        fd = ::open(tmp_name.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) {
            std::cerr << "Failed to open temp file: " << tmp_name << " errno=" << errno << std::endl;
            return false;
        }

        std::shared_lock lock(mutex_);
        NodeType* current = header_->get_next(0);

        while (current) {
            std::ostringstream oss;
            oss << current->get_key() << ":" << current->get_value() << "\n";
            std::string line = oss.str();
            const char* buf = line.data();
            size_t to_write = line.size();
            while (to_write > 0) {
                ssize_t written = ::write(fd, buf, to_write);
                if (written < 0) {
                    ::close(fd);
                    std::cerr << "Failed to write to temp file: " << tmp_name << " errno=" << errno << std::endl;
                    ::unlink(tmp_name.c_str());
                    return false;
                }
                buf += written;
                to_write -= written;
            }
            current = current->get_next(0);
        }

        if (::fsync(fd) < 0) {
            ::close(fd);
            std::cerr << "fsync failed for temp file: " << tmp_name << " errno=" << errno << std::endl;
            ::unlink(tmp_name.c_str());
            return false;
        }

        ::close(fd);

        std::error_code ec;
        std::filesystem::rename(tmp_name, path, ec);
        if (ec) {
            std::cerr << "Failed to rename temp file to target: " << ec.message() << std::endl;
            ::unlink(tmp_name.c_str());
            return false;
        }

        std::cout << "Dumped " << element_count_.load(std::memory_order_relaxed)
                  << " entries to " << path << std::endl;
        return true;
    } catch (const std::exception& e) {
        if (fd >= 0) ::close(fd);
        ::unlink(tmp_name.c_str());
        std::cerr << "Exception during dump_to_file: " << e.what() << std::endl;
        return false;
    }
}

// 优化：先解析所有条目，再持锁一次性批量插入，避免每行加锁
template<typename K, typename V, typename Compare>
typename SkipList<K, V, Compare>::LoadResult
SkipList<K, V, Compare>::load_from_file(const std::string& filename) {
    std::string path = filename.empty() ? config_.data_file : filename;
    std::ifstream file(path);

    LoadResult res;
    if (!file.is_open()) {
        std::cerr << "Failed to open file: " << path << std::endl;
        res.ok = false;
        return res;
    }

    // 第一阶段：不加锁，纯解析文件为向量
    std::vector<std::pair<K, V>> entries;
    std::string line;
    size_t skipped = 0;

    while (std::getline(file, line)) {
        size_t pos = line.find(':');
        if (pos == std::string::npos) {
            skipped++;
            continue;
        }

        std::string key_str = line.substr(0, pos);
        std::string value_str = line.substr(pos + 1);

        std::istringstream key_stream(key_str);
        std::istringstream value_stream(value_str);

        K key;
        V value;
        if (!(key_stream >> key) || !(value_stream >> value)) {
            skipped++;
            continue;
        }

        entries.emplace_back(std::move(key), std::move(value));
    }
    file.close();

    // 第二阶段：持锁一次性插入
    {
        std::unique_lock lock(mutex_);
        for (auto& [k, v] : entries) {
            if (insert_unsafe(k, v)) {
                res.loaded++;
            }
        }
    }

    res.skipped = skipped;
    res.ok = true;
    std::cout << "Loaded " << res.loaded << " entries from " << path << std::endl;
    if (res.skipped > 0) {
        std::cerr << "Skipped " << res.skipped << " invalid lines in " << path << std::endl;
    }
    return res;
}

template<typename K, typename V, typename Compare>
void SkipList<K, V, Compare>::clear() {
    std::unique_lock lock(mutex_);

    NodeType* current = header_->get_next(0);
    while (current) {
        NodeType* next = current->get_next(0);
        delete current;
        current = next;
    }

    for (int i = 0; i <= current_level_; i++) {
        header_->set_next(i, nullptr);
    }

    current_level_ = 0;
    element_count_.store(0, std::memory_order_relaxed);
}

template<typename K, typename V, typename Compare>
void SkipList<K, V, Compare>::display() const {
    std::shared_lock lock(mutex_);

    std::cout << "\n========== Skip List ==========" << std::endl;
    for (int i = current_level_; i >= 0; i--) {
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
    std::cout << "Current level:  " << current_level_ << std::endl;
    std::cout << "================================" << std::endl;
}

// 显式实例化
template class SkipList<int, std::string, std::less<int>>;
template class SkipList<std::string, std::string, std::less<std::string>>;

} // namespace kvstore