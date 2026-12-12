#pragma once

#include "sv/time.hpp"
#include "sv/tick_schedule.hpp"

namespace sv {

class SegmentClock {
public:
    SegmentClock(TimePoint t0, Nanoseconds duration);
    explicit SegmentClock(std::int64_t duration_ns) : SegmentClock({}, Nanoseconds(duration_ns)) {}
    [[nodiscard]] std::uint64_t segment_for_ns(std::int64_t relative_time_ns) const;
    [[nodiscard]] std::uint64_t video_segment(std::uint64_t tick, const TickSchedule& ticks) const;
    [[nodiscard]] std::uint64_t sensor_segment(TimePoint sample) const;
    [[nodiscard]] std::int64_t duration_ns() const noexcept { return duration_.count(); }
private:
    TimePoint t0_;
    Nanoseconds duration_;
};

} // namespace sv
