#include "sv/sync_monitor.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace sv {
namespace {
double milliseconds(std::int64_t ns) { return static_cast<double>(ns) / 1e6; }

constexpr std::size_t fine_bins = 10'000;
constexpr std::size_t overflow_bin = fine_bins + 9'900;
constexpr std::int64_t fine_limit_ns = 10'000'000;
using Exact = std::array<std::int64_t, 4096>;
using Histogram = std::array<std::uint64_t, overflow_bin + 1>;

std::size_t bucket(std::int64_t ns) {
    if (ns <= 0) return 0;
    if (ns < fine_limit_ns) return static_cast<std::size_t>(ns / 1000);
    if (ns >= 1'000'000'000) return overflow_bin;
    return fine_bins + static_cast<std::size_t>((ns - fine_limit_ns) / 100'000);
}

// Report the lower edge of each bucket, including 1 s for overflow.
std::int64_t lower_edge(std::size_t index) {
    if (index < fine_bins) return static_cast<std::int64_t>(index) * 1000;
    return fine_limit_ns + static_cast<std::int64_t>(index - fine_bins) * 100'000;
}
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
    std::unique_ptr<Exact> exact = std::make_unique<Exact>();
    std::unique_ptr<Histogram> histogram;
    std::uint64_t offset_count{};

    void reset_lock() {
        status.locked = false;
        last_pass.reset();
        passes = failures = 0;
    }

    void expire(TimePoint now) {
        if (last_pass && now - *last_pass >= freshness) reset_lock();
    }

    void offset(std::int64_t value) {
        if (exact && offset_count == exact->size()) {
            histogram = std::make_unique<Histogram>();
            for (auto ns : *exact) ++(*histogram)[bucket(ns)];
            exact.reset();
        }
        if (exact) {
            auto end = exact->begin() + offset_count;
            auto pos = std::upper_bound(exact->begin(), end, value);
            std::move_backward(pos, end, end + 1);
            *pos = value;
        } else {
            ++(*histogram)[bucket(value)];
        }
        ++offset_count;
        status.max_offset_ms = std::max(status.max_offset_ms, milliseconds(value));
    }

    double p99_ms() const {
        if (!offset_count) return 0;
        auto rank = offset_count - offset_count / 100;
        if (exact) return milliseconds((*exact)[rank - 1]);
        for (std::size_t i = 0; i < overflow_bin; ++i) {
            if (rank <= (*histogram)[i]) return milliseconds(lower_edge(i));
            rank -= (*histogram)[i];
        }
        return milliseconds(lower_edge(overflow_bin));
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
    auto result = impl_->status;
    result.p99_offset_ms = impl_->p99_ms();
    return result;
}

std::size_t SyncMonitor::offset_storage_bytes() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return (impl_->exact ? sizeof(Exact) : 0) + (impl_->histogram ? sizeof(Histogram) : 0);
}

} // namespace sv
