#pragma once

#include "sv/config.hpp"
#include "sv/interfaces.hpp"

namespace sv {

struct RunInfo {
    std::string run_id{};
    TimePoint t0{};
    UtcTime t0_utc{};
};

using CommitHandler = std::function<void(const SegmentManifest&)>;

class SegmentWriter final : public ISegmentSink {
public:
    SegmentWriter(const Config& config, RunInfo run, CommitHandler on_commit = {});
    ~SegmentWriter() override;
    SegmentWriter(const SegmentWriter&) = delete;
    SegmentWriter& operator=(const SegmentWriter&) = delete;
    void write(WriteEvent event) override;
    void finish() override;
    void abort() noexcept override;
    [[nodiscard]] static std::uint64_t count_incomplete(const std::filesystem::path& out);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sv
