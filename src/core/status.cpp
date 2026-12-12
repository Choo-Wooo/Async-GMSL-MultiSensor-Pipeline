#include "sv/status.hpp"

#include <algorithm>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <utility>

namespace sv {

const char* to_string(CollectorState value) noexcept {
    switch (value) {
    case CollectorState::Idle: return "idle";
    case CollectorState::Starting: return "starting";
    case CollectorState::Running: return "running";
    case CollectorState::Stopping: return "stopping";
    case CollectorState::Failed: return "failed";
    }
    return "unknown";
}

const char* to_string(SyncBasis value) noexcept {
    switch (value) {
    case SyncBasis::Simulation: return "simulation";
    case SyncBasis::HostObservation: return "host_observation";
    case SyncBasis::SourceClock: return "source_clock";
    case SyncBasis::Hardware: return "hardware";
    }
    return "unknown";
}

const char* to_string(DropReason value) noexcept {
    switch (value) {
    case DropReason::None: return "";
    case DropReason::Timeout: return "timeout";
    case DropReason::Missing: return "missing";
    case DropReason::Offset: return "offset";
    case DropReason::Overload: return "overload";
    }
    return "unknown";
}

StatusBoard::StatusBoard(StatusSnapshot initial) : status_(std::move(initial)) {}

StatusSnapshot StatusBoard::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

StatusSnapshot StatusBoard::next_report(UtcTime now) {
    auto timestamp = format_utc(now);
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_.status_seq == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("status sequence exhausted");
    }
    ++status_.status_seq;
    status_.generated_at = std::move(timestamp);
    return status_;
}

void StatusBoard::update(const std::function<void(StatusSnapshot&)>& change) {
    std::lock_guard<std::mutex> lock(mutex_);
    change(status_);
}

void StatusBoard::record_segment(const SegmentManifest& manifest) {
    if (!manifest.complete) return;
    constexpr std::size_t history_limit = 50;
    auto id = std::to_string(manifest.segment_id);
    if (id.size() < 3) id.insert(0, 3 - id.size(), '0');
    const auto prefix = "run_" + manifest.run_id + "/segment_" + id + "/";

    std::lock_guard<std::mutex> lock(mutex_);
    constexpr auto limit = std::numeric_limits<std::uint64_t>::max();
    if (manifest.files.size() > limit - status_.total_files ||
        manifest.written_sets > limit - status_.sync_status.written_sets) {
        throw std::overflow_error("segment counters exhausted");
    }

    // Stage the bounded history before committing either counter.
    std::vector<SavedFileInfo> history;
    history.reserve(history_limit);
    const auto added = std::min(history_limit, manifest.files.size());
    const auto kept = std::min(history_limit - added, status_.saved_files.size());
    for (auto i = status_.saved_files.size() - kept; i < status_.saved_files.size(); ++i) {
        history.push_back(status_.saved_files[i]);
    }
    for (auto i = manifest.files.size() - added; i < manifest.files.size(); ++i) {
        const auto& file = manifest.files[i];
        const auto name = std::filesystem::path(file.path).filename().string();
        history.push_back({prefix + name, manifest.run_id, manifest.segment_id,
                           file.bytes, file.channel});
    }
    status_.saved_files.swap(history);
    status_.total_files += manifest.files.size();
    status_.sync_status.written_sets += manifest.written_sets;
}

} // namespace sv
