#include "sv/frame_set_assembler.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace sv {
namespace {
struct TimeRange {
    std::int64_t first{std::numeric_limits<std::int64_t>::max()};
    std::int64_t last{std::numeric_limits<std::int64_t>::min()};

    void add(std::int64_t time) {
        first = std::min(first, time);
        last = std::max(last, time);
    }
    std::int64_t spread() const {
        if (first < 0 && last > std::numeric_limits<std::int64_t>::max() + first)
            throw std::overflow_error("timestamp range exceeds nanoseconds");
        return last - first;
    }
};
} // namespace

SourceTraits common_traits(const std::vector<SourceTraits>& sources) {
    if (sources.empty()) throw std::invalid_argument("no sources");
    auto result = sources.front();
    bool same = true;
    for (const auto& source : sources) {
        result.live |= source.live;
        result.exposure_verified &= source.exposure_verified;
        same &= source.sync_basis == result.sync_basis &&
                source.clock_domain == result.clock_domain &&
                source.reference_event == result.reference_event;
    }
    const bool simulated = std::all_of(sources.begin(), sources.end(), [](const auto& s) {
        return s.sync_basis == SyncBasis::Simulation && !s.live;
    });
    if (simulated) {
        result.exposure_verified = false;
    } else if (!same || result.clock_domain.empty() || result.reference_event.empty() ||
               result.sync_basis == SyncBasis::Simulation ||
               result.sync_basis == SyncBasis::HostObservation) {
        result.sync_basis = SyncBasis::HostObservation;
        result.exposure_verified = false;
        result.clock_domain.clear();
        result.reference_event.clear();
    }
    return result;
}

FrameSetAssembler::FrameSetAssembler(std::size_t channels, std::int64_t limit,
                                     SyncBasis basis, DropPolicy policy)
    : channels_(channels), max_offset_ns_(limit), basis_(basis), policy_(policy) {
    if (!channels || channels > 64 || limit < 0) throw std::invalid_argument("invalid assembler");
}

AssembledSet FrameSetAssembler::assemble(std::uint64_t tick, std::uint64_t segment_id,
        std::int64_t target_ns, std::int64_t deadline_ns,
        std::vector<std::optional<ReadVideo>> inputs) const {
    if (inputs.size() != channels_) throw std::invalid_argument("wrong input count");
    AssembledSet result;
    auto& record = result.record;
    record.set_id = tick;
    record.segment_id = segment_id;
    record.target_ns = target_ns;
    record.channels.resize(channels_);
    bool timeout = false;
    const bool preserve = policy_ == DropPolicy::PreserveAvailable;
    bool use_hardware = basis_ == SyncBasis::Hardware;
    TimeRange published, hardware;
    std::size_t available = 0;
    for (std::size_t i = 0; i < channels_; ++i) {
        auto& info = record.channels[i];
        auto& input = inputs[i];
        if (!input) {
            timeout = true;
        } else if (auto* frame = std::get_if<PreparedFrame>(&*input)) {
            info = frame->info;
            timeout |= !info.publish_ns || *info.publish_ns > deadline_ns;
        } else if (auto* missing = std::get_if<Missing>(&*input)) {
            info = missing->info;
            info.publish_ns.reset();
        } else if (auto* error = std::get_if<SourceError>(&*input)) {
            throw std::runtime_error(error->message);
        } else {
            throw std::invalid_argument("EOF is not a frame");
        }
        info.channel = i;
        info.set_id = tick;
        if (!info.publish_ns || (preserve && *info.publish_ns > deadline_ns)) {
            record.missing_mask |= std::uint64_t{1} << i;
            continue;
        }
        ++available;
        published.add(*info.publish_ns);
        if (info.hardware_time) hardware.add(*info.hardware_time);
        else use_hardware = false;
    }
    if (published.last > target_ns) record.lateness_ns = TimeRange{target_ns, published.last}.spread();
    // Partial sets are accepted once. Only unmasked channels have an encode job.
    const bool partial = preserve && available != 0;
    if (!record.missing_mask || partial)
        record.offset_ns = use_hardware ? hardware.spread() : published.spread();
    if (timeout && !partial) record.drop_reason = DropReason::Timeout;
    else if (record.missing_mask && !partial) record.drop_reason = DropReason::Missing;
    else if (*record.offset_ns > max_offset_ns_) record.drop_reason = DropReason::Offset;
    else {
        result.jobs.reserve(available);
        for (std::size_t i = 0; i < channels_; ++i) {
            if (record.missing_mask & (std::uint64_t{1} << i)) continue;
            auto& frame = std::get<PreparedFrame>(*inputs[i]);
            frame.info.channel = i;
            frame.info.set_id = tick;
            result.jobs.push_back({std::move(frame), segment_id});
        }
    }
    return result;
}

} // namespace sv
