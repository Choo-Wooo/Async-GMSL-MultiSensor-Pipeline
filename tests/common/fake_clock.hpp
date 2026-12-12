#pragma once

// Deterministic sv::IClock for unit and integration tests.
//
// Manual mode: wait_until blocks until advance()/set_now() reaches the deadline or the
// supplied StopState is cancelled. AutoAdvance mode: wait_until jumps "now" forward to the
// deadline and returns immediately, so a pipeline runs as fast as the CPU allows.
// Quiescent mode: like Manual, but once no thread has entered or left wait_until for a
// short real-time grace period, time jumps to the earliest blocked deadline. Threads that
// share a deadline (capture channels at one tick) then wake at the same fake instant, which
// approximates lockstep pacing without a fixed participant count.
//
// StopState::request_stop() cannot notify this clock, so a blocked waiter re-checks the
// stop flag every millisecond of real time. Nothing in the clock sleeps for a fixed period.

#include "sv/time.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <vector>

namespace sv::test {

enum class WaitMode { Manual, AutoAdvance, Quiescent };

// 2026-12-12T00:00:00Z. Only used to make utc_now() reproducible.
inline constexpr std::int64_t kFakeUtcEpochSeconds = 1'797'033'600;

class FakeClock final : public sv::IClock {
public:
    explicit FakeClock(WaitMode mode = WaitMode::Manual,
                       sv::TimePoint start = sv::Clock::now(),
                       sv::UtcTime utc_start = sv::UtcTime(
                           std::chrono::seconds(kFakeUtcEpochSeconds)))
        : mode_(mode), start_(start), now_(start), utc_start_(utc_start) {}

    FakeClock(const FakeClock&) = delete;
    FakeClock& operator=(const FakeClock&) = delete;

    [[nodiscard]] sv::TimePoint now() const noexcept override {
        std::lock_guard<std::mutex> lock(mutex_);
        return now_;
    }

    [[nodiscard]] sv::UtcTime utc_now() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return utc_start_ +
               std::chrono::duration_cast<sv::UtcTime::duration>(now_ - start_);
    }

    bool wait_until(sv::TimePoint deadline, sv::StopState& stop) override {
        std::unique_lock<std::mutex> lock(mutex_);
        ++wait_calls_;
        last_activity_ = std::chrono::steady_clock::now();
        if (history_.size() < kHistoryLimit) history_.push_back(deadline);
        if (stop.stop_requested()) return false;
        if (mode_ == WaitMode::AutoAdvance || now_ >= deadline) {
            if (deadline > now_) {
                now_ = deadline;
                lock.unlock();
                time_cv_.notify_all();
            }
            return true;
        }
        blocked_.push_back(deadline);
        state_cv_.notify_all();
        bool reached = false;
        for (;;) {
            if (stop.stop_requested()) break;
            if (mode_ == WaitMode::AutoAdvance && deadline > now_) now_ = deadline;
            if (mode_ == WaitMode::Quiescent && deadline > now_ && quiet_locked() &&
                deadline == *std::min_element(blocked_.begin(), blocked_.end())) {
                now_ = deadline;
                last_activity_ = std::chrono::steady_clock::now();
                time_cv_.notify_all();
            }
            if (now_ >= deadline) {
                reached = true;
                break;
            }
            time_cv_.wait_for(lock, kStopPollInterval);
        }
        const auto found = std::find(blocked_.begin(), blocked_.end(), deadline);
        if (found != blocked_.end()) blocked_.erase(found);
        last_activity_ = std::chrono::steady_clock::now();
        lock.unlock();
        state_cv_.notify_all();
        time_cv_.notify_all();
        return reached;
    }

    void advance(sv::Nanoseconds delta) {
        if (delta.count() < 0) throw std::invalid_argument("FakeClock cannot move backwards");
        {
            std::lock_guard<std::mutex> lock(mutex_);
            now_ += delta;
        }
        time_cv_.notify_all();
    }

    void set_now(sv::TimePoint point) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (point < now_) throw std::invalid_argument("FakeClock cannot move backwards");
            now_ = point;
        }
        time_cv_.notify_all();
    }

    // Real-time silence required before Quiescent mode advances.
    void set_quiet_grace(std::chrono::microseconds grace) {
        std::lock_guard<std::mutex> lock(mutex_);
        quiet_grace_ = grace;
    }

    void set_mode(WaitMode mode) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            mode_ = mode;
        }
        time_cv_.notify_all();
    }

    [[nodiscard]] sv::TimePoint start() const noexcept { return start_; }
    [[nodiscard]] sv::TimePoint at(sv::Nanoseconds offset) const noexcept {
        return start_ + offset;
    }
    [[nodiscard]] std::int64_t elapsed_ns() const { return sv::relative_ns(now(), start_); }

    // Blocks (real time, bounded) until at least `count` threads are parked in wait_until.
    [[nodiscard]] bool await_blocked(std::size_t count,
                                     std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
        std::unique_lock<std::mutex> lock(mutex_);
        return state_cv_.wait_for(lock, timeout, [&] { return blocked_.size() >= count; });
    }
    // Blocks until a parked waiter has exactly this deadline.
    [[nodiscard]] bool await_blocked_on(sv::TimePoint deadline,
                                        std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
        std::unique_lock<std::mutex> lock(mutex_);
        return state_cv_.wait_for(lock, timeout, [&] {
            return std::find(blocked_.begin(), blocked_.end(), deadline) != blocked_.end();
        });
    }

    [[nodiscard]] std::vector<sv::TimePoint> blocked_deadlines() const {
        std::lock_guard<std::mutex> lock(mutex_);
        auto copy = blocked_;
        std::sort(copy.begin(), copy.end());
        return copy;
    }
    [[nodiscard]] std::optional<sv::TimePoint> earliest_blocked() const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (blocked_.empty()) return std::nullopt;
        return *std::min_element(blocked_.begin(), blocked_.end());
    }
    [[nodiscard]] std::vector<sv::TimePoint> wait_history() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return history_;
    }
    [[nodiscard]] std::uint64_t wait_calls() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return wait_calls_;
    }

private:
    static constexpr std::size_t kHistoryLimit = 65'536;
    static constexpr std::chrono::milliseconds kStopPollInterval{1};

    [[nodiscard]] bool quiet_locked() const {
        return std::chrono::steady_clock::now() - last_activity_ >= quiet_grace_;
    }

    mutable std::mutex mutex_;
    std::condition_variable time_cv_;
    std::condition_variable state_cv_;
    WaitMode mode_;
    const sv::TimePoint start_;
    sv::TimePoint now_;
    const sv::UtcTime utc_start_;
    std::vector<sv::TimePoint> blocked_{};
    std::vector<sv::TimePoint> history_{};
    std::uint64_t wait_calls_{};
    std::chrono::steady_clock::time_point last_activity_{std::chrono::steady_clock::now()};
    std::chrono::microseconds quiet_grace_{2'000};
};

} // namespace sv::test
