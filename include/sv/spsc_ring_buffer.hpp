#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace sv {

// One producer owns head_, one consumer owns tail_. Other threads may sample
// occupancy. All slots are usable, including when the unsigned indices wrap.
template<class T>
class SpscRingBuffer {
    static_assert(std::atomic<std::size_t>::is_always_lock_free);
    static_assert(std::is_nothrow_move_constructible_v<T>);

public:
    explicit SpscRingBuffer(std::size_t requested)
        : slots_(round_capacity(requested)), mask_(slots_.size() - 1) {}

    [[nodiscard]] bool try_push(T&& value) noexcept {
        const auto head = head_.load(std::memory_order_relaxed);
        if (head - tail_.load(std::memory_order_acquire) == capacity()) return false;
        slots_[head & mask_].emplace(std::move(value));
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] std::optional<T> try_pop() noexcept {
        const auto tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_.load(std::memory_order_acquire)) return std::nullopt;
        auto& slot = slots_[tail & mask_];
        auto result = std::move(slot);
        slot.reset();
        // The producer may reuse the slot only after destruction completes.
        tail_.store(tail + 1, std::memory_order_release);
        return result;
    }

    [[nodiscard]] std::size_t capacity() const noexcept { return slots_.size(); }

    [[nodiscard]] std::size_t size_approx() const noexcept {
        const auto tail = tail_.load(std::memory_order_acquire);
        const auto head = head_.load(std::memory_order_acquire);
        // A third-party observer can span more than one complete lap.
        return std::min(head - tail, capacity());
    }

    [[nodiscard]] bool empty() const noexcept { return size_approx() == 0; }

private:
    static std::size_t round_capacity(std::size_t requested) {
        if (!requested) throw std::invalid_argument("empty ring");
        std::size_t count = 2;
        while (count < requested) {
            if (count > std::numeric_limits<std::size_t>::max() / 2)
                throw std::length_error("ring capacity overflow");
            count *= 2;
        }
        return count;
    }

    alignas(64) std::atomic<std::size_t> head_{0};
    std::vector<std::optional<T>> slots_;
    const std::size_t mask_;
    alignas(64) std::atomic<std::size_t> tail_{0};
};

} // namespace sv
