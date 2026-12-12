#pragma once

#include "sv/frame.hpp"

#include <functional>
#include <mutex>

namespace sv {

enum class CollectorState { Idle, Starting, Running, Stopping, Failed };
[[nodiscard]] const char* to_string(CollectorState value) noexcept;

struct ChannelStatus {
    std::size_t id{};
    double fps{};
    std::size_t queue_length{};
    double encoded_fps{}, written_fps{};
    SyncBasis sync_basis{SyncBasis::Simulation};
    std::uint64_t source_epoch{};
};
struct DroppedCounts {
    std::uint64_t offset{}, missing{}, timeout{}, overload{};
};
struct SyncStatus {
    double max_offset_ms{}, p99_offset_ms{};
    bool locked{}, exposure_verified{};
    SyncBasis sync_basis{SyncBasis::Simulation};
    std::uint64_t expected_sets{}, sync_passed{}, accepted_sets{}, written_sets{}, dropped_sets{};
    DroppedCounts dropped{};
    double sync_success_rate{};
    std::optional<double> min_prefetch_margin_ms{};
    double max_lateness_ms{};
    std::optional<double> max_source_age_ms{};
    std::optional<std::string> last_valid_time{};
};
struct SensorStatus {
    std::optional<double> temperature{}, humidity{}, acceleration{}, age_ms{};
};
struct SavedFileInfo {
    std::string path{}, run_id{};
    std::uint64_t segment_id{}, bytes{};
    std::optional<std::size_t> channel{};
};
struct StatusSnapshot {
    int schema_version{1};
    std::string collector_id{"sv-01"};
    std::uint64_t boot_seq{};
    std::string run_id{};
    std::uint64_t status_seq{};
    CollectorState state{CollectorState::Idle};
    std::string generated_at{};
    std::vector<ChannelStatus> channel_status{};
    SyncStatus sync_status{};
    SensorStatus sensor_status{};
    std::vector<SavedFileInfo> saved_files{};
    std::uint64_t total_files{}, incomplete_segments{};
    std::optional<std::string> last_command_id{}, last_command_result{}, last_error{};
    std::uint64_t http_failures{};
};

class StatusBoard {
public:
    explicit StatusBoard(StatusSnapshot initial = {});
    [[nodiscard]] StatusSnapshot snapshot() const;
    // Atomically increments status_seq, stamps generated_at and returns a copy.
    [[nodiscard]] StatusSnapshot next_report(UtcTime now);
    void update(const std::function<void(StatusSnapshot&)>& change);
    void record_segment(const SegmentManifest& manifest);
private:
    mutable std::mutex mutex_;
    StatusSnapshot status_;
};

} // namespace sv
