#include "sv/media_adapters.hpp"

#include <stdexcept>

#ifdef SV_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <atomic>
#include <cstring>
#include <utility>
#endif

namespace sv {

#ifdef SV_HAS_FFMPEG
namespace {

struct AvDeleter {
    void operator()(AVFormatContext* p) const noexcept { avformat_close_input(&p); }
    void operator()(AVCodecContext* p) const noexcept { avcodec_free_context(&p); }
    void operator()(AVPacket* p) const noexcept { av_packet_free(&p); }
    void operator()(AVFrame* p) const noexcept { av_frame_free(&p); }
};

int checked(int status, const char* operation) {
    if (status < 0) {
        char message[AV_ERROR_MAX_STRING_SIZE]{};
        av_strerror(status, message, sizeof(message));
        throw std::runtime_error(std::string(operation) + ": " + message);
    }
    return status;
}

class FfmpegSource final : public IVideoSource {
public:
    FfmpegSource(VideoConfig video, FileSourceConfig source)
        : video_(video), source_(std::move(source)) {}

    SourceTraits traits() const override {
        return {SyncBasis::Simulation, false, video_.width, video_.height,
                static_cast<double>(video_.fps_num) / video_.fps_den};
    }

    void request_stop() noexcept override { stopped_.store(true); }

    ReadVideo read(const VideoRequest& request) override {
        if (stopped_ || request.stop.stop_requested()) return Eof{};
        try {
            if (!format_) open();
            while (!stopped_ && !request.stop.stop_requested()) {
                // Receive first so packets producing multiple frames are fully consumed.
                const int status = avcodec_receive_frame(codec_.get(), frame_.get());
                if (status == AVERROR_EOF) {
                    if (!source_.loop) return Eof{};
                    if (sequence_ == 0) return SourceError{"Cannot loop an empty video"};
                    checked(av_seek_frame(format_.get(), stream_, 0, AVSEEK_FLAG_BACKWARD), "Seek video");
                    avcodec_flush_buffers(codec_.get());
                    ++epoch_;
                    sequence_ = 0;
                } else if (status == AVERROR(EAGAIN)) {
                    feed();
                } else {
                    checked(status, "Decode frame");
                    return prepare(request);
                }
            }
            return Eof{};
        } catch (const std::runtime_error& error) {
            return SourceError{error.what()};
        }
    }

private:
    void open() {
        AVFormatContext* input = nullptr;
        checked(avformat_open_input(&input, source_.path.string().c_str(), nullptr, nullptr), "Open video");
        std::unique_ptr<AVFormatContext, AvDeleter> format(input);
        checked(avformat_find_stream_info(input, nullptr), "Read stream info");
        stream_ = checked(av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0), "Find video");
        const auto* stream = input->streams[stream_];
        const auto* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
        if (!decoder) throw std::runtime_error("No decoder for video stream");
        codec_.reset(avcodec_alloc_context3(decoder));
        if (!codec_ || !packet_ || !frame_) throw std::runtime_error("FFmpeg allocation failed");
        checked(avcodec_parameters_to_context(codec_.get(), stream->codecpar), "Set decoder parameters");
        codec_->pkt_timebase = stream->time_base;
        if (source_.decoder_threads > 0) codec_->thread_count = source_.decoder_threads;
        checked(avcodec_open2(codec_.get(), decoder, nullptr), "Open decoder");
        timebase_ = std::to_string(stream->time_base.num) + "/" + std::to_string(stream->time_base.den);
        format_ = std::move(format);
    }

    void feed() {
        const int status = av_read_frame(format_.get(), packet_.get());
        if (status == AVERROR_EOF) {
            // Decoder EOF arrives only after the last reordered frame is received.
            checked(avcodec_send_packet(codec_.get(), nullptr), "Drain decoder");
            return;
        }
        checked(status, "Read packet");
        const int sent = packet_->stream_index == stream_ ? avcodec_send_packet(codec_.get(), packet_.get()) : 0;
        av_packet_unref(packet_.get());
        checked(sent, "Submit packet");
    }

    ReadVideo prepare(const VideoRequest& request) {
        if (frame_->width != video_.width || frame_->height != video_.height ||
            video_.width % 2 || video_.height % 2) return SourceError{"Invalid video dimensions"};
        if (frame_->format != AV_PIX_FMT_YUV420P && frame_->format != AV_PIX_FMT_YUVJ420P)
            return SourceError{"Expected planar 8-bit YUV 4:2:0"};

        FrameInfo info;
        info.channel = request.channel;
        info.set_id = request.tick;
        info.source_epoch = epoch_;
        info.source_seq = sequence_++;
        if (frame_->best_effort_timestamp != AV_NOPTS_VALUE) info.source_pts = frame_->best_effort_timestamp;
        info.timebase = timebase_;
        auto lease = request.pool.try_acquire();
        if (!lease) return Missing{"pool_exhausted", std::move(info)};
        if (lease->size() < video_.i420_bytes()) return SourceError{"Insufficient I420 buffer"};
        auto* dst = lease->data();
        for (int plane = 0; plane < 3; ++plane) {
            const auto width = static_cast<std::size_t>(plane == 0 ? video_.width : video_.width / 2);
            const int height = plane == 0 ? video_.height : video_.height / 2;
            const std::ptrdiff_t stride = frame_->linesize[plane];
            for (int row = 0; row < height; ++row) {
                std::memcpy(dst, frame_->data[plane] + row * stride, width);
                dst += width;
            }
        }
        info.ready_ns = relative_ns(request.clock.now(), request.t0);
        return PreparedFrame{std::move(info), std::move(lease)};
    }

    VideoConfig video_;
    FileSourceConfig source_;
    std::atomic<bool> stopped_{false};
    std::unique_ptr<AVFormatContext, AvDeleter> format_;
    std::unique_ptr<AVCodecContext, AvDeleter> codec_;
    std::unique_ptr<AVPacket, AvDeleter> packet_{av_packet_alloc()};
    std::unique_ptr<AVFrame, AvDeleter> frame_{av_frame_alloc()};
    int stream_{};
    std::string timebase_;
    std::uint64_t epoch_{}, sequence_{};
};

} // namespace

bool has_ffmpeg_backend() noexcept { return true; }

std::unique_ptr<IVideoSource> make_ffmpeg_source(VideoConfig video, FileSourceConfig source) {
    return std::make_unique<FfmpegSource>(video, std::move(source));
}
#else
bool has_ffmpeg_backend() noexcept { return false; }

std::unique_ptr<IVideoSource> make_ffmpeg_source(VideoConfig, FileSourceConfig) {
    throw std::runtime_error("FFmpeg support is disabled");
}
#endif

} // namespace sv
