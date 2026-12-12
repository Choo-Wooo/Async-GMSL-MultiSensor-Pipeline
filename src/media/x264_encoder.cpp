#include "sv/media_adapters.hpp"

#include <cstdint>
#include <x264.h>

#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace sv {
namespace {

struct X264Close {
    void operator()(x264_t* encoder) const noexcept { x264_encoder_close(encoder); }
};

class X264Encoder final : public IEncoder {
public:
    explicit X264Encoder(VideoConfig video) : video_(video), bytes_(video.i420_bytes()) {
        x264_param_t params{};
        if (x264_param_default_preset(&params, "ultrafast", "zerolatency") < 0) {
            throw std::runtime_error("Cannot initialize x264 preset");
        }
        params.i_width = video.width;
        params.i_height = video.height;
        params.i_csp = X264_CSP_I420;
        params.i_threads = video.x264_threads;
        params.i_fps_num = params.i_timebase_den = video.fps_num;
        params.i_fps_den = params.i_timebase_num = video.fps_den;
        params.b_vfr_input = 0;
        params.b_annexb = 1;
        params.b_repeat_headers = 1;
        params.b_open_gop = 0;
        params.i_bframe = 0;
        params.rc.i_rc_method = X264_RC_CRF;
        params.rc.f_rf_constant = static_cast<float>(video.crf);
        params.i_log_level = X264_LOG_WARNING;
        encoder_.reset(x264_encoder_open(&params));
        if (!encoder_) throw std::runtime_error("Cannot open x264 encoder");
    }

    std::vector<AccessUnit> encode(EncodeJob job) override {
        const auto& lease = job.frame.lease;
        if (!lease || lease->size() < bytes_) throw std::invalid_argument("Short I420 input");
        const auto tick = job.frame.info.set_id;
        if (tick > std::numeric_limits<std::int64_t>::max()) {
            throw std::overflow_error("Tick exceeds x264 PTS range");
        }

        // The lease owns all three planes for the duration of the encode call.
        x264_picture_t input;
        x264_picture_init(&input);
        input.i_pts = static_cast<std::int64_t>(tick);
        input.i_type = last_segment_ == job.segment_id ? X264_TYPE_AUTO : X264_TYPE_IDR;
        input.img.i_csp = X264_CSP_I420;
        input.img.i_plane = 3;
        input.img.i_stride[0] = video_.width;
        input.img.i_stride[1] = input.img.i_stride[2] = video_.width / 2;
        const auto luma = static_cast<std::size_t>(video_.width) * video_.height;
        input.img.plane[0] = lease->data();
        input.img.plane[1] = lease->data() + luma;
        input.img.plane[2] = input.img.plane[1] + luma / 4;

        auto entry = pending_.try_emplace(input.i_pts);
        if (!entry.second) throw std::logic_error("Duplicate pending x264 PTS");
        entry.first->second.info = std::move(job.frame.info);
        entry.first->second.segment_id = job.segment_id;
        std::vector<AccessUnit> result;
        submit(&input, result);
        last_segment_ = job.segment_id;
        return result;
    }

    std::vector<AccessUnit> flush() override {
        std::vector<AccessUnit> result;
        while (x264_encoder_delayed_frames(encoder_.get()) > 0) submit(nullptr, result);
        if (!pending_.empty()) throw std::runtime_error("Missing x264 output after flush");
        return result;
    }

private:
    void submit(x264_picture_t* input, std::vector<AccessUnit>& result) {
        x264_picture_t output{};
        x264_nal_t* nals = nullptr;
        int count = 0;
        const int size = x264_encoder_encode(encoder_.get(), &nals, &count, input, &output);
        if (size < 0) throw std::runtime_error("x264 encoding failed");
        if (size == 0) return;

        auto entry = pending_.extract(output.i_pts);
        if (entry.empty()) throw std::runtime_error("Unknown x264 output PTS");
        auto& unit = entry.mapped();
        unit.output_pts = output.i_pts;
        unit.keyframe = output.b_keyframe != 0;
        unit.bytes.reserve(static_cast<std::size_t>(size));
        // The next encode call, including a flush, invalidates all NAL payloads.
        for (int i = 0; i < count; ++i) {
            const auto& nal = nals[i];
            unit.bytes.insert(unit.bytes.end(), nal.p_payload, nal.p_payload + nal.i_payload);
        }
        result.push_back(std::move(unit));
    }

    VideoConfig video_;
    std::size_t bytes_;
    std::unique_ptr<x264_t, X264Close> encoder_;
    std::optional<std::uint64_t> last_segment_;
    std::map<std::int64_t, AccessUnit> pending_;
};

} // namespace

std::unique_ptr<IEncoder> make_x264_encoder(VideoConfig video) {
    return std::make_unique<X264Encoder>(video);
}

} // namespace sv
