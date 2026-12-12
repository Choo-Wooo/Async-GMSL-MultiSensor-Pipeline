#include "sv/bench_adapters.hpp"
#include "sv/media_adapters.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sv {
namespace {

class PreloadedVideoSource final : public IVideoSource {
public:
    PreloadedVideoSource(VideoConfig video, FileSourceConfig source) : loop_(source.loop) {
        // Decode exactly one pass through the same conversion path as file capture.
        source.loop = false;
        source.preloaded = false;
        auto decoder = make_file_source(video, std::move(source));
        traits_ = decoder->traits();
        BufferPool pool(1, video.i420_bytes());
        SystemClock clock;
        StopState stop;
        const auto origin = clock.now();
        for (;;) {
            auto read = decoder->read({0, frames_.size(), origin, TimePoint::max(),
                                       Nanoseconds::zero(), pool, clock, stop});
            if (std::holds_alternative<Eof>(read)) break;
            if (auto* error = std::get_if<SourceError>(&read)) {
                throw std::runtime_error(error->message);
            }
            auto* frame = std::get_if<PreparedFrame>(&read);
            if (!frame || !frame->lease) throw std::runtime_error("Missing frame during preload");
            frames_.push_back(frame->lease->bytes);
        }
        if (frames_.empty()) throw std::runtime_error("No frames to preload");
    }

    SourceTraits traits() const override { return traits_; }

    ReadVideo read(const VideoRequest& request) override {
        if (request.stop.stop_requested()) return Eof{};
        if (next_ == frames_.size()) {
            if (!loop_) return Eof{};
            ++epoch_;
            next_ = 0;
        }
        FrameInfo info;
        info.channel = request.channel;
        info.set_id = request.tick;
        info.source_epoch = epoch_;
        info.source_seq = next_;
        const auto& pixels = frames_[next_++];
        auto lease = request.pool.try_acquire();
        if (!lease) return Missing{"pool_exhausted", std::move(info)};
        if (lease->size() < pixels.size()) return SourceError{"Insufficient I420 buffer"};
        std::copy(pixels.begin(), pixels.end(), lease->data());
        info.ready_ns = relative_ns(request.clock.now(), request.t0);
        return PreparedFrame{std::move(info), std::move(lease)};
    }

private:
    bool loop_;
    SourceTraits traits_;
    std::vector<std::vector<std::uint8_t>> frames_;
    std::size_t next_{};
    std::uint64_t epoch_{};
};

} // namespace

std::unique_ptr<IVideoSource> make_preloaded_source(VideoConfig video, FileSourceConfig source) {
    return std::make_unique<PreloadedVideoSource>(video, std::move(source));
}

} // namespace sv
