#pragma once

#include "sv/interfaces.hpp"

namespace sv {

class SyncMonitor final : public ISyncStatusProvider {
public:
    explicit SyncMonitor(Nanoseconds freshness = std::chrono::seconds(1),
                         SourceTraits traits = {});
    ~SyncMonitor() override;
    SyncMonitor(const SyncMonitor&) = delete;
    SyncMonitor& operator=(const SyncMonitor&) = delete;
    void observe(const SetRecord& record, TimePoint now);
    void generation_changed();
    void stop();
    [[nodiscard]] SyncStatus sync_status(TimePoint now) const override;
    // Bytes allocated for exact offsets or histogram counters.
    [[nodiscard]] std::size_t offset_storage_bytes() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sv
