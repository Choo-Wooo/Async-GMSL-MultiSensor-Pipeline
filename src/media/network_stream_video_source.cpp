#include "sv/media_adapters.hpp"

#include <opencv2/videoio.hpp>

#include <algorithm>
#include <chrono>
#include <utility>

namespace sv {
namespace media_detail {

ReadVideo retrieve_frame(cv::VideoCapture& capture, const VideoConfig& video,
                         const VideoRequest& request, FrameInfo info);

namespace {

using OpenCapture = std::function<bool(cv::VideoCapture&)>;

// One blocking read loop serves both webcams and network streams. Only the
// grabber thread touches capture_ during operation, including reconnects.
class LiveVideoSource final : public IVideoSource {
public:
    LiveVideoSource(VideoConfig video, OpenCapture open, int reconnect_ms)
        : video_(video), open_(std::move(open)), backoff_(std::max(1, reconnect_ms)) {}

    SourceTraits traits() const override {
        return {SyncBasis::HostObservation, true, video_.width, video_.height,
                static_cast<double>(video_.fps_num) / video_.fps_den};
    }

    ReadVideo read(const VideoRequest& request) override {
        while (!request.stop.stop_requested()) {
            try {
                if ((capture_.isOpened() || open_(capture_)) && capture_.grab()) {
                    const auto arrival = request.clock.now();
                    FrameInfo info;
                    info.arrival_ns = relative_ns(arrival, request.t0);
                    info.channel = request.channel;
                    info.set_id = request.tick;
                    info.source_epoch = epoch_;
                    info.source_seq = sequence_++;
                    auto result = retrieve_frame(capture_, video_, request, std::move(info));
                    const auto* missing = std::get_if<Missing>(&result);
                    if (!missing || missing->reason != "retrieve_failed") return result;
                }
            } catch (const cv::Exception&) {
                // Some backends throw on disconnection instead of returning false.
            }
            capture_.release();
            if (sequence_ != 0) {
                ++epoch_;
                sequence_ = 0;
            }
            if (!request.clock.wait_until(request.clock.now() + backoff_, request.stop)) break;
        }
        return Eof{};
    }

private:
    VideoConfig video_;
    OpenCapture open_;
    std::chrono::milliseconds backoff_;
    cv::VideoCapture capture_;
    std::uint64_t epoch_{}, sequence_{};
};

} // namespace

std::unique_ptr<IVideoSource> make_live_source(VideoConfig video, OpenCapture open,
                                               int reconnect_ms) {
    auto raw = std::make_unique<LiveVideoSource>(video, std::move(open), reconnect_ms);
    return std::make_unique<LatestFrameGrabber>(std::move(raw), video);
}

} // namespace media_detail

std::unique_ptr<IVideoSource> make_network_source(VideoConfig video, NetworkSourceConfig source) {
    const int reconnect_ms = source.reconnect_ms;
    return media_detail::make_live_source(video, [config = std::move(source)](cv::VideoCapture& cap) {
        // OpenCV 4.5.4 FFmpeg timeouts are open-only properties.
        return cap.open(config.url, cv::CAP_FFMPEG,
                        {cv::CAP_PROP_OPEN_TIMEOUT_MSEC, config.open_timeout_ms,
                         cv::CAP_PROP_READ_TIMEOUT_MSEC, config.read_timeout_ms});
    }, reconnect_ms);
}

} // namespace sv
