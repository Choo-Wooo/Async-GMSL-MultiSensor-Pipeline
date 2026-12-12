#pragma once

#include "sv/time.hpp"

#include <cstddef>
#include <deque>
#include <optional>
#include <stdexcept>
#include <utility>

namespace sv {

// close drains existing work. abort discards it. Both reject future pushes.
template<class T>
class BoundedQueue {
public:
    explicit BoundedQueue(std::size_t capacity) : capacity_(capacity) {
        if (!capacity_) throw std::invalid_argument("zero queue capacity");
    }
    BoundedQueue(const BoundedQueue&) = delete;
    BoundedQueue& operator=(const BoundedQueue&) = delete;

    bool push(T value) {
        std::unique_lock<std::mutex> lock(mutex_);
        not_full_.wait(lock, [this] { return closed_ || items_.size() < capacity_; });
        return insert(std::move(value), lock);
    }
    bool try_push(T value) {
        std::unique_lock<std::mutex> lock(mutex_);
        return insert(std::move(value), lock);
    }
    [[nodiscard]] std::optional<T> pop() {
        std::unique_lock<std::mutex> lock(mutex_);
        not_empty_.wait(lock, [this] { return closed_ || !items_.empty(); });
        return take(lock);
    }
    [[nodiscard]] std::optional<T> try_pop() {
        std::unique_lock<std::mutex> lock(mutex_);
        return take(lock);
    }
    [[nodiscard]] std::optional<T> pop_until(TimePoint deadline) {
        std::unique_lock<std::mutex> lock(mutex_);
        not_empty_.wait_until(lock, deadline, [this] { return closed_ || !items_.empty(); });
        return take(lock);
    }
    void close() noexcept { finish(false); }
    void abort() noexcept { finish(true); }
    [[nodiscard]] bool closed() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return closed_;
    }
    [[nodiscard]] bool aborted() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return aborted_;
    }
    [[nodiscard]] std::size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return items_.size();
    }
    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    // A pressure observation only. Other producers may consume the space
    // immediately, so a later push must still check capacity under the lock.
    [[nodiscard]] bool wait_for_space(std::size_t count, Nanoseconds budget) {
        if (count > capacity_) return false;
        std::unique_lock<std::mutex> lock(mutex_);
        const auto ready = [this, count] { return closed_ || capacity_ - items_.size() >= count; };
        return not_full_.wait_for(lock, budget, ready) && !closed_;
    }
private:
    bool insert(T&& value, std::unique_lock<std::mutex>& lock) {
        if (closed_ || items_.size() == capacity_) return false;
        items_.push_back(std::move(value));
        lock.unlock();
        not_empty_.notify_one();
        return true;
    }
    std::optional<T> take(std::unique_lock<std::mutex>& lock) {
        if (items_.empty()) return std::nullopt;
        std::optional<T> result(std::move(items_.front()));
        items_.pop_front();
        lock.unlock();
        not_full_.notify_all();
        return result;
    }
    void finish(bool discard) noexcept {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
            if (discard) {
                aborted_ = true;
                items_.clear();
            }
        }
        not_empty_.notify_all();
        not_full_.notify_all();
    }
    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable not_empty_, not_full_;
    std::deque<T> items_;
    bool closed_{false};
    bool aborted_{false};
};

} // namespace sv
