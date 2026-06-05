
#ifndef SKIPLIST_THREAD_POOL_H
#define SKIPLIST_THREAD_POOL_H

#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <atomic>
#include <cstddef>

namespace kvstore {

// 固定大小线程池：N 个 worker 线程共享任务队列
// accept 线程只往队列放 fd，worker 线程负责处理连接
class ThreadPool {
public:
    using Task = std::function<void()>;

    // num_threads: worker 数量, queue_size: 队列容量 (0 = 无界)
    explicit ThreadPool(size_t num_threads = 4, size_t queue_size = 0)
        : max_queue_size_(queue_size) {
        workers_.reserve(num_threads);
        for (size_t i = 0; i < num_threads; ++i) {
            workers_.emplace_back(&ThreadPool::worker_loop, this);
        }
    }

    ~ThreadPool() {
        signal_stop();
        // join 在 stop() 中已调用（先关 client fd 再 join），这里作为兜底
        for (auto& w : workers_) {
            if (w.joinable()) w.join();
        }
    }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // 投放任务。队列满时返回 false；调用方自行决定是否重试
    bool try_enqueue(Task task) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (max_queue_size_ > 0 && task_queue_.size() >= max_queue_size_) {
                return false;
            }
            task_queue_.push(std::move(task));
        }
        cv_.notify_one();
        return true;
    }

    // 投放任务。队列满时阻塞等待
    void enqueue(Task task) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (max_queue_size_ > 0) {
                cv_full_.wait(lock, [this] {
                    return stop_.load(std::memory_order_acquire) ||
                           task_queue_.size() < max_queue_size_;
                });
            }
            if (stop_.load(std::memory_order_acquire)) return;
            task_queue_.push(std::move(task));
        }
        cv_.notify_one();
    }

    // 发送停止信号 + 清空队列（不 join —— 调用方可在合适的时机 join）
    void signal_stop() {
        stop_.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            while (!task_queue_.empty()) task_queue_.pop();
        }
        cv_.notify_all();
        cv_full_.notify_all();
    }

    // 等待所有 worker 线程结束（recv 超时上限内返回）
    void join() {
        for (auto& w : workers_) {
            if (w.joinable()) w.join();
        }
        workers_.clear();
    }

    // 两阶段：先 signal 再 join（阻塞等待所有正在运行的任务结束 + 清空队列）
    void shutdown() {
        signal_stop();
        join();
    }

    // 立即关闭：signal + 不 join（让 OS 在线程 exit 时清理 fd）
    void shutdown_now() {
        signal_stop();
    }

    size_t active_count() const { return active_count_.load(std::memory_order_relaxed); }
    size_t pending_count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return task_queue_.size();
    }

private:
    void worker_loop() {
        while (!stop_.load(std::memory_order_acquire)) {
            Task task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] {
                    return stop_.load(std::memory_order_acquire) ||
                           !task_queue_.empty();
                });

                if (stop_.load(std::memory_order_acquire) && task_queue_.empty()) {
                    return;
                }

                task = std::move(task_queue_.front());
                task_queue_.pop();
                cv_full_.notify_one(); // 通知生产者队列有空位
            }

            active_count_.fetch_add(1, std::memory_order_relaxed);
            task();
            active_count_.fetch_sub(1, std::memory_order_relaxed);
        }
    }

    std::vector<std::thread> workers_;
    std::queue<Task> task_queue_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable cv_full_;
    std::atomic<bool> stop_{false};
    size_t max_queue_size_;
    std::atomic<size_t> active_count_{0};
};

} // namespace kvstore

#endif