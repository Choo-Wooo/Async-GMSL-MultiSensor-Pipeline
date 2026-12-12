#include "sv/media_adapters.hpp"

#include <opencv2/videoio.hpp>

namespace sv {
namespace media_detail {

std::unique_ptr<IVideoSource> make_live_source(
    VideoConfig video, std::function<bool(cv::VideoCapture&)> open, int reconnect_ms);

} // namespace media_detail

std::unique_ptr<IVideoSource> make_webcam_source(VideoConfig video, WebcamSourceConfig source) {
    return media_detail::make_live_source(video, [video, source](cv::VideoCapture& capture) {
        if (!capture.open(source.device)) return false;
        // Negotiation is advisory. Check actual decoded dimensions on every frame.
        capture.set(cv::CAP_PROP_FRAME_WIDTH, video.width);
        capture.set(cv::CAP_PROP_FRAME_HEIGHT, video.height);
        capture.set(cv::CAP_PROP_FPS, static_cast<double>(video.fps_num) / video.fps_den);
        capture.set(cv::CAP_PROP_BUFFERSIZE, 1);
        return true;
    }, 500);
}

} // namespace sv
