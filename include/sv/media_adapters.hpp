#pragma once

#include "sv/config.hpp"
#include "sv/interfaces.hpp"

namespace sv {

[[nodiscard]] bool has_ffmpeg_backend() noexcept;
[[nodiscard]] bool has_gstreamer_backend() noexcept;
[[nodiscard]] bool has_cuda_nvenc_backend() noexcept;

void set_opencv_threads(int threads);
[[nodiscard]] std::unique_ptr<IVideoSource> make_file_source(VideoConfig video,
                                                             FileSourceConfig source);
[[nodiscard]] std::unique_ptr<IVideoSource> make_ffmpeg_source(VideoConfig video,
                                                               FileSourceConfig source);
[[nodiscard]] std::unique_ptr<IVideoSource> make_gstreamer_source(VideoConfig video,
                                                                  FileSourceConfig source);
[[nodiscard]] std::unique_ptr<IVideoSource> make_cuda_source(VideoConfig video,
                                                             FileSourceConfig source);
[[nodiscard]] std::unique_ptr<IVideoSource> make_webcam_source(VideoConfig video,
                                                               WebcamSourceConfig source);
[[nodiscard]] std::unique_ptr<IVideoSource> make_network_source(VideoConfig video,
                                                                NetworkSourceConfig source);
[[nodiscard]] std::unique_ptr<IEncoder> make_x264_encoder(VideoConfig video);
[[nodiscard]] std::unique_ptr<IEncoder> make_nvenc_encoder(VideoConfig video, Codec codec);

// Decorates a blocking, free-running live source. Owns a private buffer pool.
// The underlying read stamps arrival_ns right after grab and before retrieve.
class LatestFrameGrabber final : public IVideoSource {
public:
    LatestFrameGrabber(std::unique_ptr<IVideoSource> source, VideoConfig video);
    ~LatestFrameGrabber() override;
    LatestFrameGrabber(const LatestFrameGrabber&) = delete;
    LatestFrameGrabber& operator=(const LatestFrameGrabber&) = delete;
    [[nodiscard]] SourceTraits traits() const override;
    ReadVideo read(const VideoRequest& request) override;
    void request_stop() noexcept override;
    [[nodiscard]] std::uint64_t overwritten() const noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sv
