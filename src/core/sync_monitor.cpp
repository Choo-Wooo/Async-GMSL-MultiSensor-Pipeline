#include "sv/sync_monitor.hpp"

#include <algorithm>
#include <queue>
#include <stdexcept>
#include <utility>

namespace sv {
namespace {
double milliseconds(std::int64_t ns) { return static_cast<double>(ns) / 1e6; }
}

struct SyncMonitor::Impl {
    explicit Impl(SourceTraits source) : traits(std::move(source)) {}

    const SourceTraits traits;
    std::mutex mutex;
    SyncStatus status;
    Nanoseconds freshness;
    std::optional<TimePoint> last_pass;
    std::uint64_t passes{}, failures{};
    std::vector<std::optional<std::uint64_t>> epochs;
    std::priority_queue<std::int64_t> lower;
    std::priority_queue<std::int64_t, std::vector<std::int64_t>, std::greater<>> upper;

    void reset_lock() {
        status.locked = false;
        last_pass.reset();
        passes = failures = 0;
    }

    void expire(TimePoint now) {
        if (last_pass && now - *last_pass >= freshness) reset_lock();
    }

    // Keep exactly floor(N/100) largest observations above the nearest rank.
    void offset(std::int64_t value) {
        lower.push(value);
        if (upper.size() < (lower.size() + upper.size()) / 100 ||
            (!upper.empty() && lower.top() > upper.top())) {
            upper.push(lower.top());
            lower.pop();
        }
        if (upper.size() > (lower.size() + upper.size()) / 100) {
            lower.push(upper.top());
            upper.pop();
        }
        status.max_offset_ms = std::max(status.max_offset_ms, milliseconds(value));
        status.p99_offset_ms = milliseconds(lower.top());
    }
};

SyncMonitor::SyncMonitor(Nanoseconds freshness, SourceTraits traits)
    : impl_(std::make_unique<Impl>(std::move(traits))) {
    if (freshness.count() <= 0) throw std::invalid_argument("invalid freshness");
    impl_->freshness = freshness;
    impl_->status.sync_basis = impl_->traits.sync_basis;
    impl_->status.exposure_verified = impl_->traits.exposure_verified;
}

SyncMonitor::~SyncMonitor() = default;

void SyncMonitor::observe(const SetRecord& record, TimePoint now) {
    auto& m = *impl_;
    std::lock_guard<std::mutex> lock(m.mutex);
    m.expire(now);
    auto& s = m.status;
    m.epochs.resize(record.channels.size());
    for (std::size_t i = 0; i < record.channels.size(); ++i) {
        const auto& info = record.channels[i];
        if (info.publish_ns) {
            if (m.epochs[i] && *m.epochs[i] != info.source_epoch) m.reset_lock();
            m.epochs[i] = info.source_epoch;
            if (info.arrival_ns) {
                const auto age = milliseconds(*info.publish_ns - *info.arrival_ns);
                s.max_source_age_ms = std::max(s.max_source_age_ms.value_or(0), age);
            }
        }
        if (info.ready_ns) {
            const auto margin = milliseconds(record.target_ns - *info.ready_ns);
            s.min_prefetch_margin_ms = std::min(s.min_prefetch_margin_ms.value_or(margin), margin);
        }
    }
    if (record.offset_ns) m.offset(*record.offset_ns);
    s.max_lateness_ms = std::max(s.max_lateness_ms, milliseconds(record.lateness_ns));
    ++s.expected_sets;
    if (!record.accepted()) ++s.dropped_sets;
    switch (record.drop_reason) {
    case DropReason::None: ++s.accepted_sets; break;
    case DropReason::Overload: ++s.dropped.overload; break;
    case DropReason::Timeout: ++s.dropped.timeout; break;
    case DropReason::Offset: ++s.dropped.offset; break;
    case DropReason::Missing: ++s.dropped.missing; break;
    }
    if (record.accepted() || record.drop_reason == DropReason::Overload) {
        ++s.sync_passed;
        m.last_pass = now;
        m.failures = 0;
        if (++m.passes >= 30) s.locked = true;
    } else {
        m.passes = 0;
        if (++m.failures >= 3) s.locked = false;
    }
    s.sync_success_rate = static_cast<double>(s.sync_passed) / static_cast<double>(s.expected_sets);
}

void SyncMonitor::generation_changed() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->reset_lock();
    impl_->epochs.clear();
}

void SyncMonitor::stop() { generation_changed(); }

SyncStatus SyncMonitor::sync_status(TimePoint now) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->expire(now);
    return impl_->status;
}

} // namespace sv
