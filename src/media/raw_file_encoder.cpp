#include "sv/bench_adapters.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace sv {
namespace {

class RawFileEncoder final : public IEncoder {
public:
    explicit RawFileEncoder(VideoConfig video) : bytes_(video.i420_bytes()) {}

    std::vector<AccessUnit> encode(EncodeJob job) override {
        const auto& lease = job.frame.lease;
        if (!lease || lease->size() < bytes_) throw std::invalid_argument("Short I420 input");
        const auto tick = job.frame.info.set_id;
        if (tick > std::numeric_limits<std::int64_t>::max()) {
            throw std::overflow_error("Tick exceeds raw PTS range");
        }
        std::vector<AccessUnit> result(1);
        auto& unit = result.front();
        unit.info = std::move(job.frame.info);
        unit.segment_id = job.segment_id;
        unit.output_pts = static_cast<std::int64_t>(tick);
        unit.keyframe = true;
        unit.bytes.assign(lease->data(), lease->data() + bytes_);
        return result;
    }

    std::vector<AccessUnit> flush() override { return {}; }

private:
    std::size_t bytes_;
};

} // namespace

std::unique_ptr<IEncoder> make_raw_encoder(VideoConfig video) {
    return std::make_unique<RawFileEncoder>(video);
}

} // namespace sv
