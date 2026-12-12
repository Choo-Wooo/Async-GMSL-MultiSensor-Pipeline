#include "sv/tick_schedule.hpp"

#include <limits>
#include <stdexcept>

namespace sv {

TickSchedule::TickSchedule(std::uint32_t fps_num, std::uint32_t fps_den)
    : num_(fps_num), den_(fps_den) {
    if (!num_ || !den_) throw std::invalid_argument("fps must be positive");
}

std::int64_t TickSchedule::target_ns(std::uint64_t tick) const {
    constexpr std::uint64_t limit = std::numeric_limits<std::int64_t>::max();
    const std::uint64_t scale = 1'000'000'000ULL * den_;
    const auto groups = tick / num_;
    const auto remainder = tick % num_;

    // Split scale too: both factors of the residual product fit in 32 bits.
    // The whole tail is strictly smaller than scale, even for UINT32_MAX.
    const auto tail = remainder * (scale / num_) + remainder * (scale % num_) / num_;
    if (groups > (limit - tail) / scale) throw std::overflow_error("tick exceeds ns range");
    return static_cast<std::int64_t>(groups * scale + tail);
}

} // namespace sv
