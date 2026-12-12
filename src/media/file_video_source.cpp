#include "sv/media_adapters.hpp"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

#include <cmath>
#include <limits>
#include <utility>

namespace sv {

void set_opencv_threads(int threads) {
    if (threads > 0) cv::setNumThreads(threads);
}

namespace media_detail {

// The caller has already grabbed and advanced the source sequence.
// Only live inputs can recover from a failed retrieve by reconnecting.
ReadVideo retrieve_frame(cv::VideoCapture& capture, const VideoConfig& video,
                         const VideoRequest& request, FrameInfo info) {
    cv::Mat bgr;
    if (!capture.retrieve(bgr) || bgr.empty()) {
        if (info.arrival_ns) return Missing{"retrieve_failed", std::move(info)};
        return SourceError{"Video file frame decode failed"};
    }
    if (bgr.cols != video.width || bgr.rows != video.height || bgr.type() != CV_8UC3) {
        return SourceError{"Unexpected video dimensions or pixel format"};
    }
    auto lease = request.pool.try_acquire();
    if (!lease) return Missing{"pool_exhausted", std::move(info)};
    if (video.width % 2 || video.height % 2 ||
        video.height > std::numeric_limits<int>::max() - video.height / 2 ||
        lease->size() < video.i420_bytes()) {
        return SourceError{"Invalid I420 dimensions or insufficient buffer"};
    }
    cv::Mat dst(video.height + video.height / 2, video.width, CV_8UC1, lease->data());
    cv::cvtColor(bgr, dst, cv::COLOR_BGR2YUV_I420);
    if (dst.data != lease->data() || !dst.isContinuous() || dst.total() != video.i420_bytes()) {
        return SourceError{"OpenCV did not write contiguous I420 into the leased buffer"};
    }
    info.ready_ns = relative_ns(request.clock.now(), request.t0);
    return PreparedFrame{std::move(info), std::move(lease)};
}

} // namespace media_detail

namespace {

class FileVideoSource final : public IVideoSource {
public:
    FileVideoSource(VideoConfig video, FileSourceConfig config)
        : video_(video), config_(std::move(config)) {}

    SourceTraits traits() const override {
        return {SyncBasis::Simulation, false, video_.width, video_.height,
                static_cast<double>(video_.fps_num) / video_.fps_den};
    }

    ReadVideo read(const VideoRequest& request) override {
        if (request.stop.stop_requested() || ended_) return Eof{};
        try {
            if (!capture_.isOpened() && !open()) return SourceError{"Cannot open video file"};
            if (!capture_.grab()) {
                // OpenCV has no distinct EOF code. Reject empty input and early
                // termination when the container advertises a frame count.
                if (sequence_ == 0 || (std::isfinite(count_) &&
                    static_cast<double>(sequence_) < std::round(count_))) {
                    return SourceError{"Empty or truncated video file"};
                }
                if (!config_.loop) {
                    ended_ = true;
                    return Eof{};
                }
                // Prefer seeking to frame 0 so the FFmpeg demuxer and decoder
                // thread pool stay alive across loops; fall back to reopen for
                // non-seekable containers.
                if (!(capture_.set(cv::CAP_PROP_POS_FRAMES, 0) && capture_.grab()) &&
                    !(open() && capture_.grab())) {
                    return SourceError{"Cannot restart video file"};
                }
                ++epoch_;
                sequence_ = 0;
            }
            FrameInfo info;
            info.channel = request.channel;
            info.set_id = request.tick;
            info.source_epoch = epoch_;
            info.source_seq = sequence_++;
            return media_detail::retrieve_frame(capture_, video_, request, std::move(info));
        } catch (const cv::Exception& error) {
            return SourceError{error.what()};
        }
    }

private:
    bool open() {
        if (!capture_.open(config_.path.string())) return false;
        count_ = capture_.get(cv::CAP_PROP_FRAME_COUNT);
        return true;
    }

    VideoConfig video_;
    FileSourceConfig config_;
    cv::VideoCapture capture_;
    double count_{};
    std::uint64_t sequence_{}, epoch_{};
    bool ended_{};
};

} // namespace

std::unique_ptr<IVideoSource> make_file_source(VideoConfig video, FileSourceConfig source) {
    return std::make_unique<FileVideoSource>(video, std::move(source));
}

} // namespace sv
