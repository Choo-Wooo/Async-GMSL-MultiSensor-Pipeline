#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

namespace sv {

using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;
using Nanoseconds = std::chrono::nanoseconds;
using UtcTime = std::chrono::system_clock::time_point;

class StopState {
public:
    void request_stop() noexcept;
    [[nodiscard]] bool stop_requested() const noexcept;
    // True when the deadline was reached, false on cancellation.
    bool wait_until(TimePoint deadline);
private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool stopped_{false};
};

struct IClock {
    virtual ~IClock() = default;
    [[nodiscard]] virtual TimePoint now() const noexcept = 0;
    virtual bool wait_until(TimePoint deadline, StopState& stop) = 0;
    [[nodiscard]] virtual UtcTime utc_now() const { return std::chrono::system_clock::now(); }
};

class SystemClock final : public IClock {
public:
    [[nodiscard]] TimePoint now() const noexcept override;
    bool wait_until(TimePoint deadline, StopState& stop) override;
};

[[nodiscard]] std::string format_utc(UtcTime time);
[[nodiscard]] inline std::int64_t relative_ns(TimePoint point, TimePoint origin) noexcept {
    // A difference of two representable clock points need not fit in a duration.
    if (origin < TimePoint{} && point > TimePoint::max() + origin.time_since_epoch())
        return Nanoseconds::max().count();
    if (origin > TimePoint{} && point < TimePoint::min() + origin.time_since_epoch())
        return Nanoseconds::min().count();
    return std::chrono::duration_cast<Nanoseconds>(point - origin).count();
}

} // namespace sv
