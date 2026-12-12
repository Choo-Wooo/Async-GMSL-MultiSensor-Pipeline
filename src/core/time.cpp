#include "sv/time.hpp"

#include <ctime>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace sv {

void StopState::request_stop() noexcept {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_ = true;
    }
    cv_.notify_all();
}

bool StopState::stop_requested() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return stopped_;
}

bool StopState::wait_until(TimePoint deadline) {
    std::unique_lock<std::mutex> lock(mutex_);
    return !cv_.wait_until(lock, deadline, [this] { return stopped_; });
}

TimePoint SystemClock::now() const noexcept {
    return Clock::now();
}

bool SystemClock::wait_until(TimePoint deadline, StopState& stop) {
    return stop.wait_until(deadline);
}

std::string format_utc(UtcTime time) {
    using namespace std::chrono;
    const auto millis = floor<milliseconds>(time.time_since_epoch());
    const auto seconds_part = floor<seconds>(millis);
    const auto stamp = static_cast<std::time_t>(seconds_part.count());
    std::tm utc{};
    if (!::gmtime_r(&stamp, &utc)) throw std::out_of_range("UTC time outside calendar range");
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::put_time(&utc, "%Y-%m-%dT%H:%M:%S") << '.'
           << std::setfill('0') << std::setw(3) << (millis - seconds_part).count() << 'Z';
    return output.str();
}

} // namespace sv
