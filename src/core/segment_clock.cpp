#include "sv/segment_clock.hpp"

#include <stdexcept>

namespace sv {

SegmentClock::SegmentClock(TimePoint t0, Nanoseconds duration)
    : t0_(t0), duration_(duration) {
    if (duration_ <= Nanoseconds::zero()) throw std::invalid_argument("invalid segment duration");
}

std::uint64_t SegmentClock::segment_for_ns(std::int64_t relative_time_ns) const {
    if (relative_time_ns < 0) throw std::invalid_argument("sample precedes session");
    return static_cast<std::uint64_t>(relative_time_ns / duration_ns());
}

std::uint64_t SegmentClock::video_segment(std::uint64_t tick, const TickSchedule& ticks) const {
    return segment_for_ns(ticks.target_ns(tick));
}

std::uint64_t SegmentClock::sensor_segment(TimePoint sample) const {
    if (sample < t0_) throw std::invalid_argument("sample precedes session");
    if (t0_ < TimePoint{} && sample > TimePoint::max() + t0_.time_since_epoch()) {
        throw std::overflow_error("sample exceeds session time range");
    }
    return segment_for_ns(relative_ns(sample, t0_));
}

} // namespace sv
