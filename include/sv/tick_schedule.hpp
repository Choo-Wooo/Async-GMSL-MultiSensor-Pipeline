#pragma once

#include "sv/time.hpp"

#include <stdexcept>

namespace sv {

class TickSchedule {
public:
    explicit TickSchedule(std::uint32_t fps_num, std::uint32_t fps_den = 1);
    [[nodiscard]] std::int64_t target_ns(std::uint64_t tick) const;
    [[nodiscard]] std::int64_t period_ns() const { return target_ns(1); }
    [[nodiscard]] TimePoint target(TimePoint t0, std::uint64_t tick) const {
        const Nanoseconds offset(target_ns(tick));
        if (t0 > TimePoint::max() - offset) throw std::overflow_error("tick exceeds clock range");
        return t0 + offset;
    }
private:
    std::uint32_t num_, den_;
};

} // namespace sv
