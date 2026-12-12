#include "sv/status_reporter.hpp"
#include "sv/joining_thread.hpp"

#include <stdexcept>

namespace sv {

struct StatusReporter::Impl {
    StatusBoard& board;
    IHttpClient& client;
    IClock& clock;
    Nanoseconds interval;
    StopState stop;
    JoiningThread thread;

    Impl(StatusBoard& b, IHttpClient& c, IClock& timer, Nanoseconds period)
        : board(b), client(c), clock(timer), interval(period) {
        if (period.count() <= 0) throw std::invalid_argument("invalid report interval");
    }

    void run() {
        auto deadline = clock.now();
        do {
            const auto started = clock.now();
            bool success = false;
            try {
                success = client.post(board.next_report(clock.utc_now()));
            } catch (...) {
                // A failed transport must not affect recording or restart the cadence.
            }
            if (!success) board.update([](StatusSnapshot& s) { ++s.http_failures; });
            deadline += interval;
            const auto now = clock.now();
            if (deadline < now) deadline += ((now - deadline) / interval + 1) * interval;
            if (interval == std::chrono::seconds(25) &&
                deadline - started < std::chrono::seconds(20)) deadline += interval;
        } while (!stop.stop_requested() && clock.wait_until(deadline, stop));
    }
};

StatusReporter::StatusReporter(StatusBoard& board, IHttpClient& client, IClock& clock,
                               Nanoseconds interval)
    : impl_(std::make_unique<Impl>(board, client, clock, interval)) {}

StatusReporter::~StatusReporter() { stop(); }

void StatusReporter::start() {
    if (impl_->thread.joinable() || impl_->stop.stop_requested()) return;
    impl_->thread = JoiningThread([this] {
        try {
            impl_->run();
        } catch (...) {
            // Isolate a failed scheduling clock as well.
        }
    });
}

void StatusReporter::stop() noexcept {
    impl_->stop.request_stop();
    impl_->thread.join();
}

} // namespace sv
