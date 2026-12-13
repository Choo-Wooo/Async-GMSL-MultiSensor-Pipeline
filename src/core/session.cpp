#include "sv/session.hpp"

#include "sv/bounded_queue.hpp"
#include "sv/encode_fanout.hpp"
#include "sv/frame_set_assembler.hpp"
#include "sv/joining_thread.hpp"
#include "sv/segment_clock.hpp"
#include "sv/sync_monitor.hpp"

#include <algorithm>
#include <atomic>
#include <future>
#include <limits>
#include <map>
#include <pthread.h>
#include <stdexcept>
#include <utility>

namespace sv {
namespace {
constexpr auto end_stream = std::numeric_limits<std::uint64_t>::max();

// The assembler and each encoder write disjoint cache lines. Publication
// samples cumulative counters, so a concurrent increment is never cleared.
struct alignas(64) CaptureCount {
    std::atomic<std::uint64_t> frames{0}, epoch{0};
};
struct alignas(64) EncodeCount {
    std::atomic<std::uint64_t> frames{0};
};

std::int64_t delay_for(const VideoSourceConfig& config, std::uint64_t tick) {
    const auto* source = std::get_if<SyntheticSourceConfig>(&config);
    if (!source) return 0;
    const auto drift = source->drift_ns_per_tick;
    const auto delay = source->delay_ns;
    if (!drift || !tick) return delay;
    if (drift < 0) {
        const auto magnitude = std::uint64_t{0} - static_cast<std::uint64_t>(drift);
        if (tick > static_cast<std::uint64_t>(delay) / magnitude) return 0;
    } else if (tick > static_cast<std::uint64_t>(
                   (std::numeric_limits<std::int64_t>::max() - delay) / drift)) {
        throw std::overflow_error("synthetic delay overflow");
    }
    return delay + static_cast<std::int64_t>(tick) * drift;
}

// On the writer thread, reconcile each encoder's actual output with the
// assembler's closed input range. Either stream can arrive first. Empty
// segments advance even when no encoder has received a job for many ticks.
struct OutputProgress {
    struct Counts {
        std::uint64_t expected{}, emitted{};
    };
    std::map<std::uint64_t, std::vector<Counts>> segments;
    std::vector<std::optional<std::uint64_t>> sent;
    std::optional<std::uint64_t> closed;

    explicit OutputProgress(std::size_t channels) : sent(channels) {}

    std::vector<Counts>& counts(std::uint64_t segment) {
        return segments.try_emplace(segment, sent.size()).first->second;
    }

    void write(ISegmentSink& sink, WriteEvent event) {
        bool advance = false;
        if (const auto* set = std::get_if<SetRecord>(&event)) {
            if (set->accepted()) {
                auto& tracks = counts(set->segment_id);
                for (std::size_t i = 0; i < tracks.size(); ++i)
                    if (!(set->missing_mask & (std::uint64_t{1} << i))) ++tracks[i].expected;
            }
        } else if (const auto* unit = std::get_if<AccessUnit>(&event)) {
            ++counts(unit->segment_id).at(unit->info.channel).emitted;
            advance = closed && unit->segment_id <= *closed;
        } else if (const auto* done = std::get_if<SegmentDone>(&event)) {
            if (done->producer == Producer::Assembler && done->segment_id != end_stream) {
                closed = done->segment_id;
                advance = true;
            } else if (done->producer == Producer::Encoder) {
                sent.at(done->channel) = done->segment_id;
            }
        }
        sink.write(std::move(event));
        if (!advance) return;
        for (std::size_t i = 0; i < sent.size(); ++i) {
            if (sent[i] && *sent[i] >= *closed) continue;
            auto through = *closed;
            bool blocked = false;
            for (const auto& entry : segments) {
                if (entry.first > through) break;
                if (entry.second[i].emitted != entry.second[i].expected) {
                    blocked = entry.first == 0;
                    through = entry.first - 1;
                    break;
                }
            }
            if (!blocked && (!sent[i] || *sent[i] < through)) {
                sink.write(SegmentDone{Producer::Encoder, i, through});
                sent[i] = through;
            }
        }
        const auto minimum = *std::min_element(sent.begin(), sent.end());
        if (minimum) segments.erase(segments.begin(), segments.upper_bound(std::min(*minimum, *closed)));
    }
};
} // namespace

struct Session::Impl {
    Config config;
    RunInfo run;
    SessionResources resources;
    IClock& clock;
    StatusBoard& board;
    const std::size_t channels;
    const TickSchedule ticks;
    const SegmentClock segments;
    EncodeFanout fanout;
    BoundedQueue<WriteEvent> storage;
    std::vector<SourceTraits> traits;
    std::vector<std::unique_ptr<BufferPool>> pools;
    std::unique_ptr<SyncMonitor> monitor;
    std::unique_ptr<ISegmentSink> sink;
    StopState video_stop, sensor_stop;
    std::atomic<bool> aborted{}, done{};
    std::atomic<std::size_t> remaining;
    bool started{}, joined{};
    std::mutex gate;
    std::condition_variable changed;
    std::uint64_t current{};
    std::vector<std::optional<ReadVideo>> inputs;
    std::size_t prepared{}, received{};
    bool eof{}, video_done{};
    std::int64_t sensor_limit{};
    std::optional<std::int64_t> last_sensor;
    std::atomic<bool> status_ready{false};
    std::atomic<std::int64_t> last_valid_ns{-1}, last_refresh_ns{0};
    std::vector<CaptureCount> captured;
    std::vector<EncodeCount> encoded;
    std::vector<std::uint64_t> written; // Protected by the status board lock.
    std::vector<std::future<void>> results;
    std::vector<JoiningThread> threads;

    Impl(Config cfg, std::string id, SessionResources res, IClock& timer, StatusBoard& status)
        : config(std::move(cfg)), run{std::move(id), {}, {}}, resources(std::move(res)),
          clock(timer), board(status), channels(config.sources.size()),
          ticks(config.video.fps_num, config.video.fps_den), segments(config.segment_ns),
          fanout(channels, config.queue_depth, config.queue_mode, config.drop_policy),
          storage(config.storage_capacity),
          remaining(2 * channels + 2), inputs(channels), captured(channels), encoded(channels),
          written(channels) {
        validate_config(config);
        if (resources.sources.size() != channels || resources.encoders.size() != channels ||
            !resources.sensor) throw std::invalid_argument("incomplete session resources");
        for (std::size_t i = 0; i < channels; ++i) {
            if (!resources.sources[i] || !resources.encoders[i])
                throw std::invalid_argument("null video resource");
        }
    }

    void stop_video() noexcept {
        video_stop.request_stop();
        bool first;
        {
            std::lock_guard<std::mutex> lock(gate);
            first = !std::exchange(video_done, true);
        }
        if (first) {
            changed.notify_all();
            for (auto& source : resources.sources) source->request_stop();
        }
        poll_status(true);
    }

    bool batch_due(std::int64_t elapsed) const noexcept {
        const auto previous = last_refresh_ns.load(std::memory_order_relaxed);
        return elapsed >= previous && elapsed - previous >= config.status_batch_ms * 1'000'000;
    }

    // Keep the one-second lock expiry even for long batches and stalled input.
    // Cancellation can also arrive before the initial snapshot exists.
    void poll_status(bool force = false) noexcept {
        if (!status_ready.load(std::memory_order_acquire)) return;
        try {
            const auto elapsed = relative_ns(clock.now(), run.t0);
            const auto valid = last_valid_ns.load(std::memory_order_relaxed);
            const bool expired = valid >= 0 && elapsed >= valid && elapsed - valid >= 1'000'000'000 &&
                last_refresh_ns.load(std::memory_order_relaxed) - valid < 1'000'000'000;
            if (force || (config.status_batch_ms && batch_due(elapsed)) || expired)
                refresh_status();
        } catch (...) {
            // Telemetry must not interrupt cancellation.
        }
    }

    void stop() noexcept {
        sensor_stop.request_stop();
        stop_video();
        changed.notify_all();
    }

    void abort() noexcept {
        aborted = true;
        storage.abort();
        fanout.abort();
        stop();
    }

    template<class F>
    void launch(std::string name, F work, bool writer = false) {
        std::promise<void> completion;
        auto result = completion.get_future();
        threads.emplace_back([this, writer, name = std::move(name), work = std::move(work),
                              promise = std::move(completion)]() mutable {
            std::exception_ptr failure;
            try {
                pthread_setname_np(pthread_self(), name.c_str());
                work();
            } catch (...) {
                failure = std::current_exception();
                abort();
            }
            if (writer && aborted) sink->abort();
            if (failure) promise.set_exception(failure);
            else promise.set_value();
            if (writer) done = true;
            else if (--remaining == 0) storage.close();
        });
        results.push_back(std::move(result));
    }

    void start() {
        if (started) throw std::logic_error("session already started");
        started = true;
        try {
            threads.reserve(2 * channels + 3);
            results.reserve(2 * channels + 3);
            for (std::size_t i = 0; i < channels; ++i) {
                traits.push_back(resources.sources[i]->traits());
                const auto* file = std::get_if<FileSourceConfig>(&config.sources[i]);
                const bool unused_pool = traits[i].owns_pool ||
                    (file && file->backend == FileBackend::FfmpegCuda && !file->preloaded);
                pools.push_back(std::make_unique<BufferPool>(
                    unused_pool ? std::size_t{1} : config.pool_slots,
                    unused_pool ? std::size_t{64} : config.video.i420_bytes()));
            }
            const auto common = common_traits(traits);
            monitor = std::make_unique<SyncMonitor>(std::chrono::seconds(1), common);
            const auto lead = std::chrono::milliseconds(config.prefetch_ms);
            const auto steady = clock.now();
            const auto utc = clock.utc_now();
            if (steady > TimePoint::max() - lead || utc > UtcTime::max() - lead)
                throw std::overflow_error("prefetch exceeds clock range");
            run.t0 = steady + lead;
            run.t0_utc = utc + lead;
            board.update([this](StatusSnapshot& s) {
                s.run_id = run.run_id;
                s.saved_files.clear();
                s.total_files = 0;
                s.last_error.reset();
                s.sensor_status = {};
                s.sync_status = monitor->sync_status(clock.now());
                s.channel_status.assign(channels, {});
                for (std::size_t i = 0; i < channels; ++i) {
                    s.channel_status[i].id = i;
                    s.channel_status[i].sync_basis = traits[i].sync_basis;
                }
            });
            status_ready.store(true, std::memory_order_release);
            CommitHandler commit = [this](const SegmentManifest& manifest) {
                board.record_segment(manifest);
                refresh_status(&manifest);
            };
            if (resources.sink_factory) sink = resources.sink_factory(config, run, std::move(commit));
            else sink = std::make_unique<SegmentWriter>(config, run, std::move(commit));
            if (!sink) throw std::runtime_error("null segment sink");
            launch("writer", [this] { write(); }, true);
            for (std::size_t i = 0; i < channels; ++i)
                launch("enc" + std::to_string(i), [this, i] { encode(i); });
            launch("sensor", [this] { sense(); });
            for (std::size_t i = 0; i < channels; ++i)
                launch("cap" + std::to_string(i), [this, i] { capture(i); });
            launch("assembler", [this, basis = common.sync_basis] { assemble(basis); });
        } catch (...) {
            const auto failure = std::current_exception();
            abort();
            if (threads.empty() && sink) sink->abort();
            drain();
            done = true;
            report(failure);
        }
    }

    std::exception_ptr drain() {
        std::exception_ptr first;
        for (auto& thread : threads) thread.join();
        for (auto& result : results) {
            try {
                result.get();
            } catch (...) {
                if (!first) first = std::current_exception();
            }
        }
        joined = true;
        return first;
    }

    [[noreturn]] void report(const std::exception_ptr& failure) {
        std::string message{"unknown stage exception"};
        try {
            std::rethrow_exception(failure);
        } catch (const std::exception& e) {
            message = e.what();
        } catch (...) {}
        board.update([&message](StatusSnapshot& s) {
            s.last_error = message;
            s.sync_status.locked = false;
        });
        std::rethrow_exception(failure);
    }

    void join() {
        if (!started || joined) return;
        auto failure = drain();
        monitor->stop();
        refresh_status();
        if (failure) report(failure);
    }

    // A clock advanced by its callers must not jump to another channel's
    // later deadline before the earlier channel has sampled its publication.
    bool can_publish(std::uint64_t tick, std::int64_t delay) const {
        for (std::size_t j = 0; j < channels; ++j) {
            if (!inputs[j] && delay_for(config.sources[j], tick) < delay) return false;
        }
        return true;
    }

    void capture(std::size_t i) {
        const auto period = Nanoseconds(ticks.period_ns());
        const bool realtime = dynamic_cast<SystemClock*>(&clock) != nullptr;
        // A publication wakes peers whose timers may still be queued by the OS.
        // Each peer checks its own deadline and samples its own publication time.
        const auto wait_for_target = [this, realtime](TimePoint when) {
            if (!realtime) return clock.wait_until(when, video_stop);
            std::unique_lock<std::mutex> lock(gate);
            changed.wait_until(lock, when, [this, when] {
                return video_done || eof || clock.now() >= when;
            });
            return !video_done && !eof;
        };
        for (std::uint64_t tick = 0; !config.max_sets || tick < *config.max_sets; ++tick) {
            const auto target = ticks.target(run.t0, tick);
            const auto delay = delay_for(config.sources[i], tick);
            {
                std::unique_lock<std::mutex> lock(gate);
                changed.wait(lock, [this, tick] {
                    return video_done || eof || current >= tick;
                });
                if (video_done || eof) return;
            }
            if (traits[i].live && !wait_for_target(target)) return;
            auto value = resources.sources[i]->read(
                {i, tick, run.t0, target, period, *pools[i], clock, video_stop});
            if (const auto* error = std::get_if<SourceError>(&value))
                throw std::runtime_error(error->message);
            if (std::holds_alternative<Eof>(value)) {
                {
                    std::lock_guard<std::mutex> lock(gate);
                    eof = true;
                }
                changed.notify_all();
                return;
            }

            if (auto* frame = std::get_if<PreparedFrame>(&value)) {
                if (!frame->info.ready_ns) frame->info.ready_ns = relative_ns(clock.now(), run.t0);
                if (!traits[i].live && *frame->info.ready_ns > ticks.target_ns(tick))
                    value = Missing{"not_ready", frame->info};
            }
            if (!realtime) {
                std::unique_lock<std::mutex> lock(gate);
                if (current != tick) continue;
                ++prepared;
                changed.notify_all();
                changed.wait(lock, [this, tick, delay] {
                    return video_done || eof || current != tick ||
                           (prepared == channels && can_publish(tick, delay));
                });
                if (video_done || eof) return;
                if (current != tick) continue;
            }
            if (target > TimePoint::max() - Nanoseconds(delay))
                throw std::overflow_error("publication time overflow");
            if ((!traits[i].live || delay) && !wait_for_target(target + Nanoseconds(delay)))
                return;
            const auto published = relative_ns(clock.now(), run.t0);
            if (auto* frame = std::get_if<PreparedFrame>(&value)) frame->info.publish_ns = published;
            {
                std::lock_guard<std::mutex> lock(gate);
                if (video_done || eof) return;
                if (current != tick) continue; // Already timed out. Never relabel stale pixels.
                inputs[i].emplace(std::move(value));
                ++received;
            }
            changed.notify_all();
        }
    }

    void refresh_status(const SegmentManifest* committed = nullptr) {
        // Sample under the board lock so a concurrent commit, poll or stop
        // cannot overwrite a newer snapshot with an earlier observation.
        board.update([this, committed](StatusSnapshot& s) {
            const auto now = clock.now();
            const auto elapsed = relative_ns(now, run.t0);
            auto sync = monitor->sync_status(now);
            sync.written_sets = s.sync_status.written_sets;
            if (video_stop.stop_requested()) sync.locked = false;
            const auto valid = last_valid_ns.load(std::memory_order_relaxed);
            if (valid >= 0) sync.last_valid_time = format_utc(run.t0_utc + Nanoseconds(valid));
            const auto duration = std::max(elapsed, ticks.target_ns(sync.expected_sets));
            const auto scale = duration > 0 ? 1e9 / static_cast<double>(duration) : 0.0;
            if (committed && committed->complete) {
                for (const auto& file : committed->files)
                    if (file.channel) written.at(*file.channel) += file.count;
            }
            for (std::size_t i = 0; i < channels; ++i) {
                auto& channel = s.channel_status[i];
                channel.queue_length = fanout.queue_length(i);
                channel.source_epoch = captured[i].epoch.load(std::memory_order_relaxed);
                channel.fps = static_cast<double>(captured[i].frames.load(std::memory_order_relaxed)) * scale;
                channel.encoded_fps = static_cast<double>(encoded[i].frames.load(std::memory_order_relaxed)) * scale;
                const auto count = config.drop_policy == DropPolicy::PreserveAvailable
                    ? written[i] : sync.written_sets;
                channel.written_fps = static_cast<double>(count) * scale;
            }
            s.sync_status = std::move(sync);
            if (last_sensor)
                s.sensor_status.age_ms = std::max(0.0, static_cast<double>(elapsed - *last_sensor) / 1e6);
            last_refresh_ns.store(std::max<std::int64_t>(0, elapsed), std::memory_order_relaxed);
        });
    }

    void account(const SetRecord& record) {
        const auto now = clock.now();
        const auto elapsed = relative_ns(now, run.t0);
        for (std::size_t i = 0; i < channels; ++i) {
            const auto& info = record.channels[i];
            if (!info.publish_ns) continue;
            captured[i].frames.fetch_add(1, std::memory_order_relaxed);
            captured[i].epoch.store(info.source_epoch, std::memory_order_relaxed);
        }
        if (record.accepted() || record.drop_reason == DropReason::Overload)
            last_valid_ns.store(elapsed, std::memory_order_relaxed);
        monitor->observe(record, now);
        if (!config.status_batch_ms || batch_due(elapsed)) refresh_status();
    }

    void assemble(SyncBasis basis) {
        const FrameSetAssembler assembler(channels, 2'000'000, basis, config.drop_policy);
        std::uint64_t previous = 0;
        for (std::uint64_t tick = 0; !config.max_sets || tick < *config.max_sets; ++tick) {
            const auto target = ticks.target_ns(tick);
            const auto allowance = ticks.period_ns() / 2;
            if (target > Nanoseconds::max().count() - allowance ||
                run.t0 > TimePoint::max() - Nanoseconds(target + allowance))
                throw std::overflow_error("assembly deadline exceeds clock range");
            const auto deadline = target + allowance;
            std::vector<std::optional<ReadVideo>> batch(channels);
            {
                std::unique_lock<std::mutex> lock(gate);
                const auto ready = [this] { return video_done || eof || received == channels; };
                while (!ready()) {
                    const Nanoseconds left(relative_ns(run.t0 + Nanoseconds(deadline), clock.now()));
                    if (left <= Nanoseconds::zero()) break;
                    changed.wait_for(lock, left, ready);
                }
                if (eof || (video_done && received != channels)) break;
                batch.swap(inputs);
                prepared = received = 0;
                ++current;
                sensor_limit = ticks.target_ns(current);
            }
            changed.notify_all();
            const auto segment = segments.segment_for_ns(target);
            if (segment > previous) {
                // Publish accepted sets before the writer can commit their segment.
                if (config.status_batch_ms) refresh_status();
                if (!storage.push(SegmentDone{Producer::Assembler, 0, segment - 1})) return;
                previous = segment;
            }
            auto set = assembler.assemble(tick, segment, target, deadline, std::move(batch));
            if (set.record.accepted()) {
                // Budget one record and one output per available channel before admission.
                // Other producers can still fill the queue, so the actual writes
                // remain blocking and no admitted access unit is discarded.
                const auto needed = std::min(storage.capacity(), set.jobs.size() + 1);
                // Absorb a brief writer scheduling delay without allowing an
                // indefinitely slow sink to hold up the next capture tick.
                const auto budget = std::min(Nanoseconds(ticks.period_ns() / 8), Nanoseconds(2'000'000));
                if (!storage.wait_for_space(needed, budget) ||
                    !fanout.try_push(std::move(set.jobs)))
                    set.record.drop_reason = DropReason::Overload;
            }
            account(set.record);
            if (!storage.push(std::move(set.record))) return;
        }
        stop_video();
        fanout.close();
        storage.push(SegmentDone{Producer::Assembler, 0, end_stream});
    }

    void sense() {
        TickSchedule schedule(config.sensor_hz);
        std::uint64_t previous = 0;
        for (std::uint64_t id = 0; !sensor_stop.stop_requested(); ++id) {
            auto value = resources.sensor->read(id, schedule.target_ns(id));
            if (const auto* error = std::get_if<SourceError>(&value))
                throw std::runtime_error(error->message);
            if (std::holds_alternative<Eof>(value)) break;
            const auto sample = std::get<SensorSample>(value);
            if (sample.sample_ns < 0) continue;
            const auto segment = segments.segment_for_ns(sample.sample_ns);
            if (segment < previous) throw std::runtime_error("sensor clock regressed");
            if (segment > previous) {
                if (!storage.push(SegmentDone{Producer::Sensor, 0, segment - 1})) return;
                previous = segment;
            }
            {
                std::unique_lock<std::mutex> lock(gate);
                changed.wait(lock, [this, &sample] {
                    return video_done || sensor_stop.stop_requested() || sample.sample_ns < sensor_limit;
                });
                if (sample.sample_ns >= sensor_limit) break;
            }
            if (run.t0 > TimePoint::max() - Nanoseconds(sample.sample_ns))
                throw std::overflow_error("sensor timestamp exceeds clock range");
            if (!clock.wait_until(run.t0 + Nanoseconds(sample.sample_ns), sensor_stop)) break;
            if (sample.valid) {
                board.update([this, &sample](StatusSnapshot& s) {
                    last_sensor = sample.sample_ns;
                    s.sensor_status = {sample.temperature_c, sample.humidity_pct,
                        sample.acceleration_m_s2, std::max(0.0, static_cast<double>(
                            relative_ns(clock.now(), run.t0) - sample.sample_ns) / 1e6)};
                });
            }
            if (!storage.push(sample)) return;
        }
        storage.push(SegmentDone{Producer::Sensor, 0, end_stream});
    }

    void encode(std::size_t i) {
        auto& encoder = *resources.encoders[i];
        auto emit = [this, i](std::vector<AccessUnit> units) {
            for (auto& unit : units) {
                if (unit.info.channel != i) throw std::runtime_error("wrong output channel");
                // A writer awakened by push may immediately commit this segment.
                encoded[i].frames.fetch_add(1, std::memory_order_relaxed);
                if (!storage.push(std::move(unit))) return;
            }
        };
        while (auto job = fanout.pop(i)) emit(encoder.encode(std::move(*job)));
        if (aborted) return;
        emit(encoder.flush());
        storage.push(SegmentDone{Producer::Encoder, i, end_stream});
    }

    void write() {
        OutputProgress progress(channels);
        while (auto event = storage.pop()) progress.write(*sink, std::move(*event));
        if (!aborted) sink->finish();
    }
};

Session::Session(Config config, std::string run_id, SessionResources resources,
                 IClock& clock, StatusBoard& board)
    : impl_(std::make_unique<Impl>(std::move(config), std::move(run_id), std::move(resources),
                                   clock, board)) {}

Session::~Session() {
    if (impl_->started && !impl_->joined) {
        request_stop();
        try { join(); } catch (...) {}
    }
}

void Session::start() { impl_->start(); }
void Session::request_stop() noexcept { impl_->stop(); }
void Session::abort_all_noexcept() noexcept { impl_->abort(); }
bool Session::finished() const noexcept {
    if (!impl_->done) impl_->poll_status();
    return impl_->done;
}
void Session::join() { impl_->join(); }

} // namespace sv
