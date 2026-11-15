#pragma once
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>

namespace lob {
// Blocking, bounded queue. Correctness and idle CPU use take priority over a
// lock-free claim. The gateway uses one producer and one consumer per queue.
template<class T> class BoundedQueue {
public:
    explicit BoundedQueue(std::size_t capacity) : capacity_(capacity) {
        if (!capacity) throw std::invalid_argument("zero queue capacity");
    }
    bool tryPush(T value) {
        std::lock_guard lock(mutex_);
        if (closed_ || queue_.size() == capacity_) return false;
        queue_.push_back(std::move(value));
        ready_.notify_one();
        return true;
    }
    bool waitPush(T value) {
        std::unique_lock lock(mutex_);
        space_.wait(lock, [&]{ return closed_ || queue_.size() < capacity_; });
        if (closed_) return false;
        queue_.push_back(std::move(value));
        ready_.notify_one();
        return true;
    }
    std::optional<T> waitPop() {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [&]{ return closed_ || !queue_.empty(); });
        return pop();
    }
    std::optional<T> tryPop() {
        std::lock_guard lock(mutex_);
        return pop();
    }
    void close() {
        std::lock_guard lock(mutex_);
        closed_ = true;
        ready_.notify_all(); space_.notify_all();
    }
    bool full() const {
        std::lock_guard lock(mutex_);
        return queue_.size() == capacity_;
    }
private:
    std::optional<T> pop() {
        if (queue_.empty()) return std::nullopt;
        auto value = std::move(queue_.front()); queue_.pop_front();
        space_.notify_one(); return value;
    }
    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable ready_, space_;
    std::deque<T> queue_;
    bool closed_ = false;
};
}
