#include "sv/media_adapters.hpp"
#include "sv/joining_thread.hpp"
#include "sv/scope_exit.hpp"

#include <atomic>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace sv {

struct LatestFrameGrabber::Impl {
    explicit Impl(std::unique_ptr<IVideoSource> input, VideoConfig video)
        : source(std::move(input)), pool(8, video.i420_bytes()) {
        if (!source) throw std::invalid_argument("Missing live video source");
        metadata = source->traits();
        metadata.live = true;
        metadata.owns_pool = true;
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    void run(std::size_t channel, TimePoint origin, Nanoseconds period) noexcept {
        // Serialize destruction with cancellation, but never hold this lock
        // during a blocking read or while the backend closes its device.
        ScopeExit close_source([this] {
            std::unique_ptr<IVideoSource> closing;
            std::lock_guard<std::mutex> lock(source_mutex);
            closing = std::move(source);
        });
        try {
            for (std::uint64_t index = 0; !stop.stop_requested(); ++index) {
                auto result = source->read({channel, index, origin, clock.now(), period,
                                            pool, clock, stop});
                if (std::holds_alternative<Missing>(result)) {
                    // A disconnected or exhausted injected source may return immediately.
                    stop.wait_until(clock.now() + std::chrono::milliseconds(1));
                    continue;
                }
                std::lock_guard<std::mutex> lock(mutex);
                if (auto* frame = std::get_if<PreparedFrame>(&result)) {
                    if (latest) ++replacements;
                    latest.emplace(std::move(*frame));
                } else {
                    terminal.emplace(std::move(result));
                    return;
                }
            }
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex);
            failure = std::current_exception();
        }
    }

    std::unique_ptr<IVideoSource> source;
    std::mutex source_mutex;
    SourceTraits metadata;
    BufferPool pool;
    StopState stop;
    SystemClock clock;
    std::mutex mutex;
    std::optional<PreparedFrame> latest;
    std::optional<ReadVideo> terminal;
    std::exception_ptr failure;
    std::atomic<std::uint64_t> replacements{};
    JoiningThread worker;
};

LatestFrameGrabber::LatestFrameGrabber(std::unique_ptr<IVideoSource> source, VideoConfig video)
    : impl_(std::make_unique<Impl>(std::move(source), video)) {}

LatestFrameGrabber::~LatestFrameGrabber() {
    request_stop();
    impl_->worker.join();
}

SourceTraits LatestFrameGrabber::traits() const { return impl_->metadata; }

void LatestFrameGrabber::request_stop() noexcept {
    impl_->stop.request_stop();
    std::lock_guard<std::mutex> lock(impl_->source_mutex);
    if (impl_->source) impl_->source->request_stop();
}

std::uint64_t LatestFrameGrabber::overwritten() const noexcept {
    return impl_->replacements.load();
}

ReadVideo LatestFrameGrabber::read(const VideoRequest& request) {
    Impl& state = *impl_;
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.stop.stop_requested() || request.stop.stop_requested()) return Missing{"stopped"};
    if (!state.worker.joinable()) {
        // T0 is first known here. Only pass values into the free-running thread.
        state.worker = JoiningThread(&Impl::run, &state, request.channel, request.t0, request.period);
    }
    if (state.failure) {
        try {
            std::rethrow_exception(state.failure);
        } catch (const std::exception& error) {
            return SourceError{error.what()};
        } catch (...) {
            return SourceError{"Unknown live capture failure"};
        }
    }
    if (!state.latest) {
        if (state.terminal) {
            if (auto* error = std::get_if<SourceError>(&*state.terminal)) return *error;
            return Eof{};
        }
        return Missing{};
    }

    auto frame = std::move(*state.latest);
    state.latest.reset();
    auto& info = frame.info;
    info.channel = request.channel;
    info.set_id = request.tick;
    info.publish_ns.reset();
    const auto now = relative_ns(request.clock.now(), request.t0);
    if (!info.arrival_ns || now - *info.arrival_ns > 2 * request.period.count()) {
        return Missing{"stale", std::move(info)};
    }
    return frame;
}

} // namespace sv
