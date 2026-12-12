#pragma once

// Scriptable test doubles for the sv_core interfaces. Header-only so that unit and
// integration tests can share them. All injected failures are std::runtime_error with a
// message containing "injected" so tests can recognise them in last_error.

#include "sv/config.hpp"
#include "sv/interfaces.hpp"
#include "sv/session.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace sv::test {

// Shared live/created counters used to prove that restarts leave no resources behind.
struct InstanceCounter {
    std::atomic<int> live{0};
    std::atomic<int> created{0};
};

class CountedInstance {
public:
    explicit CountedInstance(std::shared_ptr<InstanceCounter> counter)
        : counter_(std::move(counter)) {
        if (counter_) {
            counter_->live.fetch_add(1);
            counter_->created.fetch_add(1);
        }
    }
    ~CountedInstance() {
        if (counter_) counter_->live.fetch_sub(1);
    }
    CountedInstance(const CountedInstance&) = delete;
    CountedInstance& operator=(const CountedInstance&) = delete;

private:
    std::shared_ptr<InstanceCounter> counter_;
};

[[nodiscard]] inline bool contains_tick(const std::vector<std::uint64_t>& ticks,
                                        std::uint64_t tick) {
    return std::find(ticks.begin(), ticks.end(), tick) != ticks.end();
}

// ---------------------------------------------------------------------------------------
// Video
// ---------------------------------------------------------------------------------------

struct FakeVideoScript {
    sv::SourceTraits traits{};
    std::optional<std::uint64_t> eof_at_tick{};    // Eof for every tick >= value
    std::optional<std::uint64_t> error_at_tick{};  // SourceError for every tick >= value
    std::optional<std::uint64_t> throw_at_tick{};  // throws for every tick >= value
    std::vector<std::uint64_t> missing_ticks{};    // explicit Missing for these ticks
    std::vector<std::uint64_t> epoch_change_ticks{}; // epoch++ and seq reset before tick
    std::int64_t ready_lead_ns{1'000'000};         // ready_ns = target - lead
    std::optional<std::int64_t> hardware_offset_ns{}; // hardware_time = target + offset
    // Arbitrary timestamp injection, applied last.
    std::function<void(sv::FrameInfo&, const sv::VideoRequest&)> stamp{};
    bool throw_on_construct{false};
    bool throw_on_traits{false};
    bool error_after_stop{false}; // SourceError for any read made after stop was requested
    std::string message{"injected capture failure"};
};

class FakeVideoSource final : public sv::IVideoSource {
public:
    explicit FakeVideoSource(FakeVideoScript script = {},
                             std::shared_ptr<InstanceCounter> counter = {})
        : counted_(std::move(counter)), script_(std::move(script)) {
        if (script_.throw_on_construct) {
            throw std::runtime_error(script_.message + " (construct)");
        }
    }

    [[nodiscard]] sv::SourceTraits traits() const override {
        if (script_.throw_on_traits) throw std::runtime_error(script_.message + " (traits)");
        return script_.traits;
    }

    sv::ReadVideo read(const sv::VideoRequest& request) override {
        reads_.fetch_add(1);
        const std::uint64_t tick = request.tick;
        last_tick_.store(tick);
        if (script_.error_after_stop && request.stop.stop_requested()) {
            return sv::SourceError{script_.message + " (after stop)"};
        }
        if (script_.throw_at_tick && tick >= *script_.throw_at_tick) {
            throw std::runtime_error(script_.message);
        }
        if (script_.error_at_tick && tick >= *script_.error_at_tick) {
            return sv::SourceError{script_.message};
        }
        if (script_.eof_at_tick && tick >= *script_.eof_at_tick) return sv::Eof{};
        if (contains_tick(script_.epoch_change_ticks, tick)) {
            ++epoch_;
            seq_ = 0;
        }

        sv::FrameInfo info;
        info.channel = request.channel;
        info.set_id = tick;
        info.source_epoch = epoch_;
        info.source_seq = seq_++;
        const std::int64_t target_rel = sv::relative_ns(request.target, request.t0);
        info.source_pts = target_rel;
        info.timebase = "1/1000000000";
        info.ready_ns = target_rel - script_.ready_lead_ns;
        if (script_.hardware_offset_ns) info.hardware_time = target_rel + *script_.hardware_offset_ns;
        if (script_.stamp) script_.stamp(info, request);

        if (contains_tick(script_.missing_ticks, tick)) {
            return sv::Missing{"injected_missing", std::move(info)};
        }
        sv::BufferLease lease = request.pool.try_acquire();
        if (!lease) {
            pool_exhausted_.fetch_add(1);
            return sv::Missing{"pool_exhausted", std::move(info)};
        }
        const auto pattern = static_cast<std::uint8_t>((request.channel * 31U + tick) & 0xFFU);
        std::fill_n(lease->data(), std::min<std::size_t>(lease->size(), 64), pattern);
        frames_.fetch_add(1);
        return sv::PreparedFrame{std::move(info), std::move(lease)};
    }

    void request_stop() noexcept override { stop_requests_.fetch_add(1); }

    [[nodiscard]] std::uint64_t reads() const noexcept { return reads_.load(); }
    [[nodiscard]] std::uint64_t frames() const noexcept { return frames_.load(); }
    [[nodiscard]] std::uint64_t pool_exhausted() const noexcept { return pool_exhausted_.load(); }
    [[nodiscard]] std::uint64_t stop_requests() const noexcept { return stop_requests_.load(); }
    [[nodiscard]] std::uint64_t last_tick() const noexcept { return last_tick_.load(); }

private:
    CountedInstance counted_;
    FakeVideoScript script_;
    std::uint64_t epoch_{};
    std::uint64_t seq_{};
    std::atomic<std::uint64_t> reads_{0}, frames_{0}, pool_exhausted_{0}, stop_requests_{0},
        last_tick_{0};
};

// ---------------------------------------------------------------------------------------
// Sensor
// ---------------------------------------------------------------------------------------

struct FakeSensorScript {
    std::optional<std::uint64_t> eof_at_sample{};
    std::optional<std::uint64_t> error_at_sample{};
    std::optional<std::uint64_t> throw_at_sample{};
    bool throw_on_construct{false};
    double temperature_c{21.5}, humidity_pct{40.0}, acceleration_m_s2{9.81};
    std::string message{"injected sensor failure"};
};

class FakeSensorSource final : public sv::ISensorSource {
public:
    explicit FakeSensorSource(FakeSensorScript script = {},
                              std::shared_ptr<InstanceCounter> counter = {})
        : counted_(std::move(counter)), script_(std::move(script)) {
        if (script_.throw_on_construct) {
            throw std::runtime_error(script_.message + " (construct)");
        }
    }

    sv::ReadSensor read(std::uint64_t sample_id, std::int64_t target_ns) override {
        reads_.fetch_add(1);
        if (script_.throw_at_sample && sample_id >= *script_.throw_at_sample) {
            throw std::runtime_error(script_.message);
        }
        if (script_.error_at_sample && sample_id >= *script_.error_at_sample) {
            return sv::SourceError{script_.message};
        }
        if (script_.eof_at_sample && sample_id >= *script_.eof_at_sample) return sv::Eof{};
        sv::SensorSample sample;
        sample.sample_id = sample_id;
        sample.sample_ns = target_ns;
        const double step = 0.001 * static_cast<double>(sample_id % 1000U);
        sample.temperature_c = script_.temperature_c + step;
        sample.humidity_pct = script_.humidity_pct + step;
        sample.acceleration_m_s2 = script_.acceleration_m_s2 - step;
        sample.valid = true;
        return sample;
    }

    [[nodiscard]] std::uint64_t reads() const noexcept { return reads_.load(); }

private:
    CountedInstance counted_;
    FakeSensorScript script_;
    std::atomic<std::uint64_t> reads_{0};
};

// ---------------------------------------------------------------------------------------
// Encoder
// ---------------------------------------------------------------------------------------

struct FakeEncoderScript {
    std::size_t delay_frames{0};               // outputs lag inputs like x264 lookahead
    std::optional<std::uint64_t> throw_at_job{}; // 0-based encode() call index
    bool throw_on_flush{false};
    bool throw_on_construct{false};
    std::size_t payload_bytes{16};
    std::string message{"injected encoder failure"};
};

class FakeEncoder final : public sv::IEncoder {
public:
    explicit FakeEncoder(FakeEncoderScript script = {},
                         std::shared_ptr<InstanceCounter> counter = {})
        : counted_(std::move(counter)), script_(std::move(script)) {
        if (script_.throw_on_construct) {
            throw std::runtime_error(script_.message + " (construct)");
        }
    }

    std::vector<sv::AccessUnit> encode(sv::EncodeJob job) override {
        const std::uint64_t index = jobs_.fetch_add(1);
        if (script_.throw_at_job && index >= *script_.throw_at_job) {
            throw std::runtime_error(script_.message);
        }
        sv::AccessUnit unit;
        unit.info = job.frame.info;
        unit.segment_id = job.segment_id;
        unit.output_pts = static_cast<std::int64_t>(job.frame.info.set_id);
        unit.keyframe = !last_segment_ || *last_segment_ != job.segment_id;
        last_segment_ = job.segment_id;
        unit.bytes = payload(unit.keyframe, job.frame.info.set_id);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            encoded_ids_.push_back(job.frame.info.set_id);
        }
        pending_.push_back(std::move(unit));
        std::vector<sv::AccessUnit> out;
        while (pending_.size() > script_.delay_frames) {
            out.push_back(std::move(pending_.front()));
            pending_.pop_front();
        }
        emitted_.fetch_add(out.size());
        return out;
    }

    std::vector<sv::AccessUnit> flush() override {
        flushes_.fetch_add(1);
        if (script_.throw_on_flush) throw std::runtime_error(script_.message + " (flush)");
        std::vector<sv::AccessUnit> out;
        while (!pending_.empty()) {
            out.push_back(std::move(pending_.front()));
            pending_.pop_front();
        }
        emitted_.fetch_add(out.size());
        return out;
    }

    [[nodiscard]] std::uint64_t jobs() const noexcept { return jobs_.load(); }
    [[nodiscard]] std::uint64_t emitted() const noexcept { return emitted_.load(); }
    [[nodiscard]] std::uint64_t flushes() const noexcept { return flushes_.load(); }
    [[nodiscard]] std::vector<std::uint64_t> encoded_ids() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return encoded_ids_;
    }

private:
    [[nodiscard]] std::vector<std::uint8_t> payload(bool keyframe, std::uint64_t set_id) const {
        std::vector<std::uint8_t> bytes;
        if (keyframe) {
            bytes.insert(bytes.end(), {0, 0, 0, 1, 0x67, 0x42, 0, 0, 0, 1, 0x68, 0xCE});
        }
        bytes.insert(bytes.end(), {0, 0, 0, 1, static_cast<std::uint8_t>(keyframe ? 0x65 : 0x41)});
        for (std::size_t i = 0; bytes.size() < script_.payload_bytes + (keyframe ? 12U : 0U); ++i) {
            bytes.push_back(static_cast<std::uint8_t>(((set_id >> (8U * (i % 8U))) & 0x7FU) | 0x01U));
        }
        return bytes;
    }

    CountedInstance counted_;
    FakeEncoderScript script_;
    std::optional<std::uint64_t> last_segment_{};
    std::deque<sv::AccessUnit> pending_{};
    mutable std::mutex mutex_;
    std::vector<std::uint64_t> encoded_ids_{};
    std::atomic<std::uint64_t> jobs_{0}, emitted_{0}, flushes_{0};
};

// ---------------------------------------------------------------------------------------
// HTTP
// ---------------------------------------------------------------------------------------

enum class HttpOutcome { Success, Timeout, ServerError, Throw };

struct HttpCall {
    sv::TimePoint at{};
    std::uint64_t status_seq{}, boot_seq{}, http_failures{};
    sv::CollectorState state{sv::CollectorState::Idle};
    std::string run_id{};
    HttpOutcome outcome{HttpOutcome::Success};
};

class FakeHttpClient final : public sv::IHttpClient {
public:
    explicit FakeHttpClient(const sv::IClock* clock = nullptr) : clock_(clock) {}

    void set_default(HttpOutcome outcome) {
        std::lock_guard<std::mutex> lock(mutex_);
        default_ = outcome;
    }
    void enqueue(std::initializer_list<HttpOutcome> outcomes) {
        std::lock_guard<std::mutex> lock(mutex_);
        script_.insert(script_.end(), outcomes.begin(), outcomes.end());
    }
    // Runs inside post() after the outcome is chosen and before it is recorded, e.g. to
    // advance a FakeClock by a simulated 4 s timeout.
    void set_on_call(std::function<void(const HttpCall&)> hook) {
        std::lock_guard<std::mutex> lock(mutex_);
        hook_ = std::move(hook);
    }

    bool post(const sv::StatusSnapshot& status) override {
        HttpCall call;
        std::function<void(const HttpCall&)> hook;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            call.outcome = default_;
            if (!script_.empty()) {
                call.outcome = script_.front();
                script_.pop_front();
            }
            hook = hook_;
        }
        call.at = clock_ ? clock_->now() : sv::TimePoint{};
        call.status_seq = status.status_seq;
        call.boot_seq = status.boot_seq;
        call.http_failures = status.http_failures;
        call.state = status.state;
        call.run_id = status.run_id;
        if (hook) hook(call);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            calls_.push_back(call);
        }
        cv_.notify_all();
        switch (call.outcome) {
        case HttpOutcome::Success: return true;
        case HttpOutcome::Timeout: return false;
        case HttpOutcome::ServerError: return false;
        case HttpOutcome::Throw: throw std::runtime_error("injected http failure");
        }
        return false;
    }

    [[nodiscard]] bool wait_for_calls(std::size_t count,
                                      std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return calls_.size() >= count; });
    }
    [[nodiscard]] std::vector<HttpCall> calls() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return calls_;
    }
    [[nodiscard]] std::size_t call_count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return calls_.size();
    }

private:
    const sv::IClock* clock_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    HttpOutcome default_{HttpOutcome::Success};
    std::deque<HttpOutcome> script_{};
    std::function<void(const HttpCall&)> hook_{};
    std::vector<HttpCall> calls_{};
};

// ---------------------------------------------------------------------------------------
// In-memory segment sink
// ---------------------------------------------------------------------------------------

struct SinkLog {
    mutable std::mutex mutex;
    std::uint64_t sinks_created{}, writes{}, finishes{}, aborts{};
    std::uint64_t set_records{}, accepted_sets{}, units{}, sensor_samples{}, watermarks{};
    std::vector<std::string> run_ids{};
    // Populated only when the sink keeps events.
    std::vector<sv::SetRecord> sets{};
    std::vector<std::vector<std::uint64_t>> unit_ids{}; // per channel, in arrival order
    std::vector<sv::SegmentDone> dones{};
};

class RecordingSegmentSink final : public sv::ISegmentSink {
public:
    RecordingSegmentSink(std::shared_ptr<SinkLog> log, bool keep_events,
                         std::shared_ptr<InstanceCounter> counter = {})
        : counted_(std::move(counter)), log_(std::move(log)), keep_(keep_events) {}

    void write(sv::WriteEvent event) override {
        std::lock_guard<std::mutex> lock(log_->mutex);
        ++log_->writes;
        std::visit(Recorder{*log_, keep_}, event);
    }
    void finish() override {
        std::lock_guard<std::mutex> lock(log_->mutex);
        ++log_->finishes;
    }
    void abort() noexcept override {
        std::lock_guard<std::mutex> lock(log_->mutex);
        ++log_->aborts;
    }

private:
    struct Recorder {
        SinkLog& log;
        bool keep;
        void operator()(sv::SetRecord& record) const {
            ++log.set_records;
            if (record.accepted()) ++log.accepted_sets;
            if (keep) log.sets.push_back(std::move(record));
        }
        void operator()(sv::AccessUnit& unit) const {
            ++log.units;
            if (!keep) return;
            if (log.unit_ids.size() <= unit.info.channel) log.unit_ids.resize(unit.info.channel + 1);
            log.unit_ids[unit.info.channel].push_back(unit.info.set_id);
        }
        void operator()(sv::SensorSample&) const { ++log.sensor_samples; }
        void operator()(sv::SegmentDone& done) const {
            ++log.watermarks;
            if (keep) log.dones.push_back(done);
        }
    };

    CountedInstance counted_;
    std::shared_ptr<SinkLog> log_;
    bool keep_;
};

[[nodiscard]] inline sv::SinkFactory make_recording_sink_factory(
    std::shared_ptr<SinkLog> log, bool keep_events = false,
    std::shared_ptr<InstanceCounter> counter = {}) {
    return [log, keep_events, counter](const sv::Config&, sv::RunInfo run,
                                       sv::CommitHandler) -> std::unique_ptr<sv::ISegmentSink> {
        {
            std::lock_guard<std::mutex> lock(log->mutex);
            ++log->sinks_created;
            log->run_ids.push_back(run.run_id);
        }
        return std::make_unique<RecordingSegmentSink>(log, keep_events, counter);
    };
}

// ---------------------------------------------------------------------------------------
// Configuration for core-only fixtures (small frames, no network, few channels).
// ---------------------------------------------------------------------------------------

[[nodiscard]] inline sv::Config make_test_config(const std::filesystem::path& out,
                                                 std::size_t channels = 2) {
    sv::Config config;
    config.collector_id = "sv-test";
    config.video.width = 64;
    config.video.height = 48;
    config.video.fps_num = 25;
    config.video.fps_den = 1;
    config.sources.assign(channels, sv::VideoSourceConfig{sv::SyntheticSourceConfig{}});
    config.sensor = sv::SimulatedSensorConfig{};
    config.sensor_hz = 10;
    config.out = out;
    config.segment_ns = 2'000'000'000;
    config.min_free_bytes = 4096;
    config.codec = sv::Codec::X264;
    config.queue_depth = 3;
    config.pool_slots = 8;
    config.storage_capacity = 64;
    config.idle = false;
    config.network.enabled = false;
    return config;
}

} // namespace sv::test
