#include "sv/media_adapters.hpp"

#include <stdexcept>
#include <utility>

#ifdef SV_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
}

namespace sv {
namespace media_detail {
AVBufferRef* cuda_device() noexcept;
}
namespace {

void check(int result, const char* operation) {
    if (result >= 0) return;
    char reason[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(result, reason, sizeof(reason));
    throw std::runtime_error(std::string(operation) + ": " + reason);
}

AVPixelFormat cuda_format(AVCodecContext*, const AVPixelFormat* formats) {
    for (; *formats != AV_PIX_FMT_NONE; ++formats)
        if (*formats == AV_PIX_FMT_CUDA) return *formats;
    return AV_PIX_FMT_NONE;
}

struct Release {
    void operator()(AVFormatContext* p) const { avformat_close_input(&p); }
    void operator()(AVCodecContext* p) const { avcodec_free_context(&p); }
    void operator()(AVPacket* p) const { av_packet_free(&p); }
    void operator()(AVFrame* p) const { av_frame_free(&p); }
};

class CudaSource final : public IVideoSource {
public:
    CudaSource(VideoConfig video, const FileSourceConfig& source) : video_(video), loop_(source.loop) {
        if (!packet_) throw std::bad_alloc();
        AVFormatContext* input = nullptr;
        check(avformat_open_input(&input, source.path.c_str(), nullptr, nullptr), "Open CUDA input");
        input_.reset(input);
        check(avformat_find_stream_info(input, nullptr), "Read stream info");
        for (unsigned i = 0; i < input->nb_streams; ++i) {
            auto* stream = input->streams[i];
            const auto* params = stream->codecpar;
            if (params->codec_type != AVMEDIA_TYPE_VIDEO ||
                (params->codec_id != AV_CODEC_ID_H264 && params->codec_id != AV_CODEC_ID_HEVC)) continue;
            stream_ = stream->index;
            const auto tb = stream->time_base;
            timebase_ = std::to_string(tb.num) + "/" + std::to_string(tb.den);
            const auto* codec = avcodec_find_decoder(params->codec_id);
            if (!codec) throw std::runtime_error("Missing H.264/HEVC decoder");
            decoder_.reset(avcodec_alloc_context3(codec));
            if (!decoder_) throw std::bad_alloc();
            check(avcodec_parameters_to_context(decoder_.get(), params), "Configure NVDEC");
            auto* device = media_detail::cuda_device();
            if (!device) throw std::runtime_error("CUDA device unavailable");
            decoder_->hw_device_ctx = av_buffer_ref(device);
            if (!decoder_->hw_device_ctx) throw std::bad_alloc();
            decoder_->get_format = cuda_format;
            decoder_->thread_count = source.decoder_threads;
            decoder_->extra_hw_frames = 8;
            check(avcodec_open2(decoder_.get(), codec, nullptr), "Open NVDEC");
            return;
        }
        throw std::runtime_error("Expected an H.264 or HEVC stream");
    }

    SourceTraits traits() const override {
        return {SyncBasis::Simulation, false, video_.width, video_.height,
                static_cast<double>(video_.fps_num) / video_.fps_den};
    }

    ReadVideo read(const VideoRequest& request) override {
        if (request.stop.stop_requested()) return Eof{};
        try {
            std::unique_ptr<AVFrame, Release> frame(av_frame_alloc());
            if (!frame) throw std::bad_alloc();
            while (!request.stop.stop_requested()) {
                const int result = avcodec_receive_frame(decoder_.get(), frame.get());
                if (result == AVERROR_EOF) {
                    if (!sequence_) return SourceError{"Empty CUDA input"};
                    if (!loop_) return Eof{};
                    check(av_seek_frame(input_.get(), stream_, 0, AVSEEK_FLAG_BACKWARD), "Loop CUDA input");
                    avcodec_flush_buffers(decoder_.get());
                    ++epoch_;
                    sequence_ = 0;
                } else if (result == AVERROR(EAGAIN)) {
                    feed();
                } else {
                    check(result, "Decode CUDA frame");
                    if (frame->format != AV_PIX_FMT_CUDA || !frame->hw_frames_ctx ||
                        frame->width != video_.width || frame->height != video_.height)
                        return SourceError{"Unexpected CUDA frame format or dimensions"};
                    PreparedFrame out;
                    out.info.channel = request.channel;
                    out.info.set_id = request.tick;
                    out.info.source_seq = sequence_++;
                    out.info.source_epoch = epoch_;
                    if (frame->best_effort_timestamp != AV_NOPTS_VALUE)
                        out.info.source_pts = frame->best_effort_timestamp;
                    out.info.timebase = timebase_;
                    out.hw = {FrameMemoryKind::CudaHwFrame, frame->width, frame->height,
                              static_cast<std::uint64_t>(AV_PIX_FMT_CUDA), -1,
                              std::shared_ptr<void>(std::move(frame))};
                    out.info.ready_ns = relative_ns(request.clock.now(), request.t0);
                    return out;
                }
            }
            return Eof{};
        } catch (const std::runtime_error& e) {
            return SourceError{e.what()};
        }
    }

private:
    void feed() {
        for (;;) {
            const int result = av_read_frame(input_.get(), packet_.get());
            if (result == AVERROR_EOF) {
                check(avcodec_send_packet(decoder_.get(), nullptr), "Drain NVDEC");
                return;
            }
            check(result, "Read CUDA input");
            const bool selected = packet_->stream_index == stream_;
            const int sent = selected ? avcodec_send_packet(decoder_.get(), packet_.get()) : 0;
            av_packet_unref(packet_.get());
            check(sent, "Submit NVDEC packet");
            if (selected) return;
        }
    }

    VideoConfig video_;
    bool loop_;
    int stream_{};
    std::string timebase_;
    std::uint64_t epoch_{}, sequence_{};
    std::unique_ptr<AVFormatContext, Release> input_;
    std::unique_ptr<AVCodecContext, Release> decoder_;
    std::unique_ptr<AVPacket, Release> packet_{av_packet_alloc()};
};

} // namespace

std::unique_ptr<IVideoSource> make_cuda_source(VideoConfig video, FileSourceConfig source) {
    return std::make_unique<CudaSource>(video, source);
}
#else
namespace sv {
std::unique_ptr<IVideoSource> make_cuda_source(VideoConfig, FileSourceConfig) {
    throw std::runtime_error("CUDA decoding requires FFmpeg");
}
#endif
} // namespace sv
