#pragma once

#include "sv/config.hpp"
#include "sv/frame.hpp"

namespace sv {

struct AssembledSet {
    SetRecord record{};
    std::vector<EncodeJob> jobs{};
};

// Inputs are indexed by channel. A missing optional means the deadline expired.
// Explicit Missing has lower precedence. No thread or clock is owned here.
class FrameSetAssembler {
public:
    explicit FrameSetAssembler(std::size_t channels, std::int64_t max_offset_ns = 2'000'000,
        SyncBasis basis = SyncBasis::Simulation, DropPolicy policy = DropPolicy::StrictAllChannels);
    [[nodiscard]] AssembledSet assemble(std::uint64_t tick, std::uint64_t segment_id,
        std::int64_t target_ns, std::int64_t deadline_ns,
        std::vector<std::optional<ReadVideo>> inputs) const;
private:
    std::size_t channels_;
    std::int64_t max_offset_ns_;
    SyncBasis basis_;
    DropPolicy policy_;
};

[[nodiscard]] SourceTraits common_traits(const std::vector<SourceTraits>& sources);

} // namespace sv
