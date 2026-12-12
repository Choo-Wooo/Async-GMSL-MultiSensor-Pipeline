#include "sv/media_adapters.hpp"

#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

#ifdef SV_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

namespace sv {
namespace media_detail {

// Function-local initialization serializes the probe and all concurrent source opens.
AVBufferRef* cuda_device() noexcept {
    struct Device {
        AVBufferRef* ref{};
        Device() noexcept {
            if (av_hwdevice_ctx_create(&ref, AV_HWDEVICE_TYPE_CUDA, nullptr, nullptr, 0) < 0)
                av_buffer_unref(&ref);
        }
        ~Device() { av_buffer_unref(&ref); }
    };
    static Device device;
    return device.ref;
}

} // namespace media_detail

bool has_cuda_nvenc_backend() noexcept {
    static const bool available = avcodec_find_encoder_by_name("h264_nvenc") && media_detail::cuda_device();
    return available;
}

namespace {

struct Release {
    void operator()(AVCodecContext* p) const { avcodec_free_context(&p); }
    void operator()(AVFrame* p) const { av_frame_free(&p); }
    void operator()(AVPacket* p) const { av_packet_free(&p); }
};

void check(int result, const char* operation) {
    if (result >= 0) return;
    char reason[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(result, reason, sizeof(reason));
    throw std::runtime_error(std::string(operation) + ": " + reason);
}

class NvencEncoder final : public IEncoder {
public:
    NvencEncoder(VideoConfig video, Codec codec) : video_(video) {
        if (codec != Codec::H264Nvenc && codec != Codec::HevcNvenc)
            throw std::invalid_argument("Expected H.264 or HEVC NVENC codec");
        codec_ = avcodec_find_encoder_by_name(codec == Codec::H264Nvenc ? "h264_nvenc" : "hevc_nvenc");
        if (!codec_) throw std::runtime_error("NVENC codec unavailable");
        if (!packet_) throw std::bad_alloc();
    }

    std::vector<AccessUnit> encode(EncodeJob job) override {
        if (drained_) throw std::logic_error("NVENC already flushed");
        const auto tick = job.frame.info.set_id;
        if (tick > std::numeric_limits<std::int64_t>::max())
            throw std::overflow_error("Tick exceeds NVENC PTS range");
        std::unique_ptr<AVFrame, Release> frame(av_frame_alloc());
        if (!frame) throw std::bad_alloc();
        const auto& hw = job.frame.hw;
        if (hw && hw.kind == FrameMemoryKind::CudaHwFrame) {
            const auto* src = static_cast<const AVFrame*>(hw.owner.get());
            if (!src->hw_frames_ctx || src->format != AV_PIX_FMT_CUDA ||
                src->width != video_.width || src->height != video_.height)
                throw std::invalid_argument("Invalid NVENC CUDA input");
            check(av_frame_ref(frame.get(), src), "Reference CUDA frame");
        } else {
            const auto& lease = job.frame.lease;
            if (!lease || lease->size() < video_.i420_bytes())
                throw std::invalid_argument("Short NVENC I420 input");
            frame->format = AV_PIX_FMT_YUV420P;
            frame->width = video_.width;
            frame->height = video_.height;
            check(av_image_fill_arrays(frame->data, frame->linesize, lease->data(), AV_PIX_FMT_YUV420P,
                                       video_.width, video_.height, 1), "Map I420 planes");
        }
        if (!context_) open(*frame);
        if (frame->format != context_->pix_fmt)
            throw std::invalid_argument("NVENC input memory kind changed");

        const bool boundary = last_segment_ != job.segment_id;
        frame->pts = static_cast<std::int64_t>(tick);
        frame->pict_type = boundary ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
        frame->key_frame = boundary ? 1 : 0;
        auto entry = pending_.try_emplace(frame->pts);
        if (!entry.second) throw std::logic_error("Duplicate pending NVENC PTS");
        entry.first->second.info = std::move(job.frame.info);
        entry.first->second.segment_id = job.segment_id;
        check(avcodec_send_frame(context_.get(), frame.get()), "Submit NVENC frame");
        last_segment_ = job.segment_id;
        return receive();
    }

    std::vector<AccessUnit> flush() override {
        if (!context_ || drained_) return {};
        check(avcodec_send_frame(context_.get(), nullptr), "Drain NVENC");
        auto units = receive();
        if (!pending_.empty()) throw std::runtime_error("Missing NVENC output after flush");
        drained_ = true;
        return units;
    }

private:
    void open(const AVFrame& input) {
        std::unique_ptr<AVCodecContext, Release> ctx(avcodec_alloc_context3(codec_));
        if (!ctx) throw std::bad_alloc();
        ctx->width = video_.width;
        ctx->height = video_.height;
        ctx->framerate = {static_cast<int>(video_.fps_num), static_cast<int>(video_.fps_den)};
        ctx->time_base = av_inv_q(ctx->framerate);
        ctx->pix_fmt = static_cast<AVPixelFormat>(input.format);
        if (input.hw_frames_ctx) {
            ctx->hw_frames_ctx = av_buffer_ref(input.hw_frames_ctx);
            if (!ctx->hw_frames_ctx) throw std::bad_alloc();
        }
        ctx->max_b_frames = 0;
        ctx->gop_size = std::numeric_limits<int>::max();
        // With global headers disabled NVENC repeats parameter sets inline at every IDR.
        ctx->flags &= ~AV_CODEC_FLAG_GLOBAL_HEADER;
        auto option = [&](const char* name, const char* value) {
            check(av_opt_set(ctx->priv_data, name, value, 0), name);
        };
        option("preset", "p1");
        option("zerolatency", "1");
        option("delay", "0");
        option("rc", "vbr");
        check(av_opt_set_double(ctx->priv_data, "cq", video_.crf, 0), "NVENC quality");
        option("forced-idr", "1");
        option("aud", "1");
        check(avcodec_open2(ctx.get(), codec_, nullptr), "Open NVENC");
        context_ = std::move(ctx);
    }

    std::vector<AccessUnit> receive() {
        std::vector<AccessUnit> units;
        for (;;) {
            const int result = avcodec_receive_packet(context_.get(), packet_.get());
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) return units;
            check(result, "Receive NVENC packet");
            auto entry = pending_.extract(packet_->pts);
            if (entry.empty()) throw std::runtime_error("Unknown NVENC output PTS");
            auto& unit = entry.mapped();
            unit.output_pts = packet_->pts;
            unit.keyframe = (packet_->flags & AV_PKT_FLAG_KEY) != 0;
            unit.bytes.assign(packet_->data, packet_->data + packet_->size);
            av_packet_unref(packet_.get());
            units.push_back(std::move(unit));
        }
    }

    VideoConfig video_;
    const AVCodec* codec_{};
    std::unique_ptr<AVCodecContext, Release> context_;
    std::unique_ptr<AVPacket, Release> packet_{av_packet_alloc()};
    std::optional<std::uint64_t> last_segment_;
    std::map<std::int64_t, AccessUnit> pending_;
    bool drained_{};
};

} // namespace

std::unique_ptr<IEncoder> make_nvenc_encoder(VideoConfig video, Codec codec) {
    return std::make_unique<NvencEncoder>(video, codec);
}
#else
namespace sv {
bool has_cuda_nvenc_backend() noexcept { return false; }
std::unique_ptr<IEncoder> make_nvenc_encoder(VideoConfig, Codec) {
    throw std::runtime_error("NVENC requires FFmpeg");
}
#endif
} // namespace sv
