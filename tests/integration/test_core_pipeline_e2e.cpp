// sv_core end-to-end integration tests. They build and run with SV_CORE_ONLY=ON:
// synthetic sources, simulated/CSV sensors, a fake Annex-B encoder and the real
// SegmentWriter driven by a real Session on the system clock.

#include "int_helpers.hpp"
#include "int_spec_doc.hpp"

#include "sv/config.hpp"
#include "sv/segment_writer.hpp"
#include "sv/sensor_sources.hpp"
#include "sv/session.hpp"
#include "sv/status.hpp"
#include "sv/synthetic_source.hpp"
#include "sv/time.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

constexpr std::int64_t kTwoSecondsNs = 2'000'000'000;
constexpr auto kRunTimeout = std::chrono::milliseconds(90'000);

sv::Config make_config(const fs::path& out, std::size_t channels, std::uint64_t max_sets, std::int64_t segment_ns) {
    sv::Config config;
    config.collector_id = "sv-it";
    config.video.width = 320;
    config.video.height = 240;
    config.video.fps_num = 25;
    config.video.fps_den = 1;
    config.sources.clear();
    for (std::size_t ch = 0; ch < channels; ++ch) {
        sv::SyntheticSourceConfig source;
        source.seed = static_cast<std::uint32_t>(ch + 1);
        config.sources.emplace_back(source);
    }
    config.sensor = sv::SimulatedSensorConfig{42};
    config.sensor_hz = 10;
    config.out = out;
    config.segment_ns = segment_ns;
    config.min_free_bytes = 1024ULL * 1024ULL;
    config.max_sets = max_sets;
    config.codec = sv::Codec::X264;
    config.queue_depth = 3;
    config.pool_slots = 8;
    config.storage_capacity = 64;
    config.idle = false;
    config.network.enabled = false;
    return config;
}

std::unique_ptr<sv::IVideoSource> make_synthetic(const sv::Config& config, std::size_t channel) {
    return std::make_unique<sv::SyntheticVideoSource>(config.video,
                                                      std::get<sv::SyntheticSourceConfig>(config.sources.at(channel)));
}

sv::SessionResources synthetic_resources(const sv::Config& config,
                                         const std::shared_ptr<sv_it::EncodeRecorder>& recorder) {
    sv::SessionResources resources;
    for (std::size_t ch = 0; ch < config.sources.size(); ++ch) {
        resources.sources.push_back(make_synthetic(config, ch));
        resources.encoders.push_back(std::make_unique<sv_it::FakeAnnexBEncoder>(config.video, recorder));
    }
    resources.sensor = std::make_unique<sv::SimulatedSensorSource>(42);
    return resources;
}

// Returns from read() only `delay` after the target for ticks in [from, to).
// The pixels and ready_ns come from the wrapped source, prepared in time, so
// the late return shows up as a late publish (inter-channel offset).
class LateReturnSource final : public sv::IVideoSource {
public:
    LateReturnSource(std::unique_ptr<sv::IVideoSource> inner, std::uint64_t from, std::uint64_t to,
                     sv::Nanoseconds delay)
        : inner_(std::move(inner)), from_(from), to_(to), delay_(delay) {}
    [[nodiscard]] sv::SourceTraits traits() const override { return inner_->traits(); }
    sv::ReadVideo read(const sv::VideoRequest& request) override {
        sv::ReadVideo result = inner_->read(request);
        if (request.tick >= from_ && request.tick < to_) {
            (void)request.clock.wait_until(request.target + delay_, request.stop);
        }
        return result;
    }
    void request_stop() noexcept override { inner_->request_stop(); }

private:
    std::unique_ptr<sv::IVideoSource> inner_;
    std::uint64_t from_, to_;
    sv::Nanoseconds delay_;
};

// Storage stage that stalls on access units of sets in [from, to).
class SlowSink final : public sv::ISegmentSink {
public:
    SlowSink(std::unique_ptr<sv::ISegmentSink> inner, std::uint64_t from, std::uint64_t to,
             std::chrono::milliseconds stall, std::shared_ptr<std::atomic<std::uint64_t>> stalls)
        : inner_(std::move(inner)), from_(from), to_(to), stall_(stall), stalls_(std::move(stalls)) {}
    void write(sv::WriteEvent event) override {
        if (const auto* unit = std::get_if<sv::AccessUnit>(&event)) {
            if (unit->info.set_id >= from_ && unit->info.set_id < to_) {
                std::this_thread::sleep_for(stall_);
                stalls_->fetch_add(1);
            }
        }
        inner_->write(std::move(event));
    }
    void finish() override { inner_->finish(); }
    void abort() noexcept override { inner_->abort(); }

private:
    std::unique_ptr<sv::ISegmentSink> inner_;
    std::uint64_t from_, to_;
    std::chrono::milliseconds stall_;
    std::shared_ptr<std::atomic<std::uint64_t>> stalls_;
};

std::string reason_histogram(const std::vector<sv_it::SetRow>& rows) {
    std::ostringstream out;
    std::size_t accepted = 0;
    std::size_t timeout = 0;
    std::size_t missing = 0;
    std::size_t offset = 0;
    std::size_t overload = 0;
    for (const auto& row : rows) {
        if (row.accepted) ++accepted;
        else if (row.drop_reason == "timeout") ++timeout;
        else if (row.drop_reason == "missing") ++missing;
        else if (row.drop_reason == "offset") ++offset;
        else if (row.drop_reason == "overload") ++overload;
    }
    out << "accepted=" << accepted << " timeout=" << timeout << " missing=" << missing << " offset=" << offset
        << " overload=" << overload;
    return out.str();
}

// Every encoded job decoded a valid barcode that matches its own metadata, and
// was assigned to the segment of its scheduled target.
void expect_recorded_jobs_consistent(const sv_it::EncodeRecorder& recorder, std::int64_t segment_ns) {
    const auto entries = recorder.entries();
    ASSERT_FALSE(entries.empty());
    for (const auto& entry : entries) {
        SCOPED_TRACE("channel " + std::to_string(entry.channel) + " set " + std::to_string(entry.set_id));
        EXPECT_TRUE(entry.had_lease) << "EncodeJob without pixels";
        EXPECT_EQ(entry.barcode, sv_it::BarcodeStatus::Ok) << sv_it::to_string(entry.barcode);
        EXPECT_EQ(entry.decoded, sv_it::payload_for(entry.channel, entry.source_seq, entry.source_epoch));
        EXPECT_EQ(entry.segment_id,
                  static_cast<std::uint64_t>(sv_it::tick_target_ns(entry.set_id, 25, 1) / segment_ns));
    }
}

// Encoders receive whole sets only: every channel sees the same set ids.
void expect_same_jobs_on_all_channels(const sv_it::EncodeRecorder& recorder, std::size_t channels,
                                      const std::vector<std::uint64_t>& accepted) {
    for (std::size_t ch = 0; ch < channels; ++ch) {
        std::vector<std::uint64_t> ids;
        for (const auto& entry : recorder.channel(ch)) ids.push_back(entry.set_id);
        EXPECT_EQ(ids, accepted) << "channel " << ch << " encoded a different set sequence";
    }
}

// ============================================================ barcode contract

TEST(BarcodeContract, ReferenceCodecMatchesPythonTool) {
    SV_SPEC("REQ-3.2,REQ-3.7", "INV-1", "픽셀 바코드 CRC-8 참조 벡터가 Python 검증기와 일치",
            "CRC-8/SMBUS 검사 문자열 \"123456789\"와 tools/barcode_codec.py가 만든 바코드 벡터",
            "C++ 참조 코덱으로 CRC와 8바이트 바코드 페이로드를 계산",
            "CRC=0xF4이고 두 벡터가 Python 도구 출력과 바이트 단위로 같아 오프라인 프레임 정합 검증의 기준이 일치");
    const std::string check = "123456789";
    std::vector<std::uint8_t> bytes;
    for (const char c : check) bytes.push_back(static_cast<std::uint8_t>(c));
    EXPECT_EQ(sv_it::crc8_07(bytes.data(), bytes.size()), 0xF4) << "CRC-8/SMBUS check value";

    // Vectors produced by tools/barcode_codec.py barcode_hex().
    const auto a = sv_it::barcode_bytes(sv_it::BarcodePayload{1, 42U, 0});
    const std::array<std::uint8_t, 8> expected_a{0xB2, 0x01, 0x00, 0x00, 0x00, 0x2A, 0x00, 0x05};
    EXPECT_EQ(a, expected_a);
    const auto b = sv_it::barcode_bytes(sv_it::BarcodePayload{3, 0xFFFFFFFFU, 255});
    const std::array<std::uint8_t, 8> expected_b{0xB2, 0x03, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x9C};
    EXPECT_EQ(b, expected_b);
}

TEST(BarcodeContract, DrawBarcodeMatchesContractLayoutAndDecodes) {
    SV_SPEC("REQ-3.2", "INV-1", "draw_barcode가 계약 레이아웃을 따르고 손상을 검출",
            "320x240~1920x1080 I420 프레임 5종과 채널·seq·epoch 페이로드",
            "sv::draw_barcode로 그린 뒤 디코딩하고 페이로드 셀 1개 또는 프리앰블 셀을 반전",
            "셀 크기 16/32·Y=16/235·MSB 우선 배치가 정확히 일치하고 디코딩 결과가 같으며 손상은 CrcError/BadPreamble로 구분");
    struct Case {
        int width, height;
        sv_it::BarcodePayload payload;
    };
    const std::vector<Case> cases{
        {320, 240, {0, 0U, 0}},          {320, 240, {3, 0xFFFFFFFFU, 255}}, {640, 360, {1, 123456789U, 7}},
        {1280, 720, {2, 42U, 1}},        {1920, 1080, {3, 0x12345678U, 0}},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(std::to_string(c.width) + "x" + std::to_string(c.height));
        std::vector<std::uint8_t> frame(sv_it::i420_size(c.width, c.height), 77);
        sv::draw_barcode(sv::I420Span{frame.data(), frame.size(), c.width, c.height}, c.payload.channel, c.payload.seq,
                         c.payload.epoch);
        const auto layout = sv_it::barcode_layout(c.width, c.height);
        ASSERT_TRUE(layout.has_value());
        EXPECT_EQ(layout->cell, c.width >= 1280 ? 32 : 16);
        const auto stride = static_cast<std::size_t>(c.width);
        EXPECT_EQ(sv_it::barcode_pixel_mismatches(frame.data(), stride, *layout, c.payload), 0U)
            << "cells must be exactly Y=16/235, row-major, MSB first";
        const auto decoded = sv_it::decode_barcode(frame.data(), stride, c.width, c.height);
        EXPECT_EQ(decoded.status, sv_it::BarcodeStatus::Ok) << sv_it::to_string(decoded.status);
        EXPECT_EQ(decoded.payload, c.payload);

        // A single flipped payload cell must be caught by the CRC.
        std::vector<std::uint8_t> corrupt = frame;
        const auto bits = sv_it::barcode_bytes(c.payload);
        sv_it::paint_barcode_cell(corrupt.data(), stride, *layout, 20,
                                  sv_it::barcode_bit(bits, 20) ? sv_it::kBarcodeBlack : sv_it::kBarcodeWhite);
        EXPECT_EQ(sv_it::decode_barcode(corrupt.data(), stride, c.width, c.height).status,
                  sv_it::BarcodeStatus::CrcError);
        // A damaged preamble is reported separately.
        corrupt = frame;
        sv_it::paint_barcode_cell(corrupt.data(), stride, *layout, 0,
                                  sv_it::barcode_bit(bits, 0) ? sv_it::kBarcodeBlack : sv_it::kBarcodeWhite);
        EXPECT_EQ(sv_it::decode_barcode(corrupt.data(), stride, c.width, c.height).status,
                  sv_it::BarcodeStatus::BadPreamble);
    }
}

// ============================================================ sensors

TEST(SensorSourcesIntegration, CsvSkipsMalformedRowsWithLineDiagnostics) {
    SV_SPEC("REQ-3.1", "", "CsvSensorSource가 손상 행을 줄 번호 진단과 함께 건너뜀",
            "4번째 줄 sample_ns가 숫자가 아닌 6열 센서 CSV",
            "EOF까지 CsvSensorSource::read를 반복 호출",
            "정상 3행만 순서대로 반환되고 valid=0 행은 보존되며 error_count=1, last_error가 4번째 줄을 가리킴");
    sv_it::TempDir tmp("csv_sensor");
    const fs::path path = tmp.path() / "sensors.csv";
    sv_it::write_text(path,
                      "sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid\n"
                      "0,0,21.5,40.0,9.81,1\n"
                      "1,100000000,21.6,40.1,9.80,1\n"
                      "2,not_a_number,1,1,1,1\n"
                      "3,300000000,21.7,40.2,9.79,0\n");
    sv::CsvSensorSource source(path);
    std::vector<sv::SensorSample> samples;
    for (std::uint64_t id = 0; id < 10; ++id) {
        sv::ReadSensor result = source.read(id, 0);
        if (std::holds_alternative<sv::Eof>(result)) break;
        ASSERT_TRUE(std::holds_alternative<sv::SensorSample>(result)) << "unexpected SourceError";
        samples.push_back(std::get<sv::SensorSample>(result));
    }
    ASSERT_EQ(samples.size(), 3U);
    EXPECT_EQ(samples[0].sample_ns, 0);
    EXPECT_EQ(samples[1].sample_ns, 100'000'000);
    EXPECT_EQ(samples[2].sample_ns, 300'000'000);
    EXPECT_DOUBLE_EQ(samples[0].temperature_c, 21.5);
    EXPECT_DOUBLE_EQ(samples[1].humidity_pct, 40.1);
    EXPECT_DOUBLE_EQ(samples[2].acceleration_m_s2, 9.79);
    EXPECT_TRUE(samples[0].valid);
    EXPECT_FALSE(samples[2].valid);
    EXPECT_EQ(source.error_count(), 1U);
    EXPECT_FALSE(source.last_error().empty());
    EXPECT_NE(source.last_error().find('4'), std::string::npos)
        << "diagnostic should name line 4: " << source.last_error();
}

TEST(SensorSourcesIntegration, CsvAcceptsMeasurementOnlySchema) {
    SV_SPEC("REQ-3.1", "", "CsvSensorSource가 측정값 4열 스키마를 허용",
            "sample_ns부터 시작하는 4열 측정 전용 CSV",
            "CsvSensorSource로 모든 표본을 읽음",
            "2개 표본이 시각·값 그대로 valid=1로 반환되고 오류 수는 0");
    sv_it::TempDir tmp("csv_sensor_short");
    const fs::path path = tmp.path() / "short.csv";
    sv_it::write_text(path,
                      "sample_ns,temperature_c,humidity_pct,acceleration_m_s2\n"
                      "0,20.0,50.0,9.0\n"
                      "250000000,20.5,51.0,9.1\n");
    sv::CsvSensorSource source(path);
    std::vector<sv::SensorSample> samples;
    for (std::uint64_t id = 0; id < 5; ++id) {
        sv::ReadSensor result = source.read(id, 0);
        if (!std::holds_alternative<sv::SensorSample>(result)) break;
        samples.push_back(std::get<sv::SensorSample>(result));
    }
    ASSERT_EQ(samples.size(), 2U);
    EXPECT_EQ(samples[1].sample_ns, 250'000'000);
    EXPECT_DOUBLE_EQ(samples[1].temperature_c, 20.5);
    EXPECT_TRUE(samples[0].valid);
    EXPECT_EQ(source.error_count(), 0U);
}

TEST(SensorSourcesIntegration, SimulatedSensorIsDeterministicPerSeed) {
    SV_SPEC("REQ-3.1", "", "SimulatedSensorSource(mt19937)는 시드별로 결정적",
            "같은 시드 42로 만든 SimulatedSensorSource 두 개",
            "100 ms 간격 목표 시각 20개로 각각 read 호출",
            "표본 시각이 목표 시각과 같고 온도·습도·가속도가 유한하며 두 소스 값이 완전히 같음");
    sv::SimulatedSensorSource first(42);
    sv::SimulatedSensorSource second(42);
    for (std::uint64_t id = 0; id < 20; ++id) {
        const std::int64_t target = static_cast<std::int64_t>(id) * 100'000'000;
        const sv::ReadSensor a = first.read(id, target);
        const sv::ReadSensor b = second.read(id, target);
        ASSERT_TRUE(std::holds_alternative<sv::SensorSample>(a));
        ASSERT_TRUE(std::holds_alternative<sv::SensorSample>(b));
        const auto& sa = std::get<sv::SensorSample>(a);
        const auto& sb = std::get<sv::SensorSample>(b);
        EXPECT_EQ(sa.sample_ns, target) << "simulated samples use the supplied target";
        EXPECT_TRUE(std::isfinite(sa.temperature_c) && std::isfinite(sa.humidity_pct) &&
                    std::isfinite(sa.acceleration_m_s2));
        EXPECT_DOUBLE_EQ(sa.temperature_c, sb.temperature_c);
        EXPECT_DOUBLE_EQ(sa.humidity_pct, sb.humidity_pct);
        EXPECT_DOUBLE_EQ(sa.acceleration_m_s2, sb.acceleration_m_s2);
    }
}

// ============================================================ full session

// max_sets=150 at 25 fps with D=2 s gives exactly three segments. Channel 0
// misses ticks 50 and 51 (the first two of segment 1), so those sets are
// dropped and the first set actually submitted in segment 1 must be an IDR.
void run_boundary_drop_case(std::size_t channels) {
    sv_it::TempDir tmp("core_boundary_" + std::to_string(channels));
    sv::Config config = make_config(tmp.path() / "out", channels, 150, kTwoSecondsNs);
    std::get<sv::SyntheticSourceConfig>(config.sources[0]).missing_ticks = {50, 51};
    ASSERT_NO_THROW(sv::validate_config(config));

    auto recorder = std::make_shared<sv_it::EncodeRecorder>();
    sv::SystemClock clock;
    sv::StatusBoard board;
    const std::string run_id = "itboundary" + std::to_string(channels);
    {
        sv::Session session(config, run_id, synthetic_resources(config, recorder), clock, board);
        bool finished = false;
        ASSERT_NO_THROW(finished = sv_it::run_until_finished(session, kRunTimeout));
        ASSERT_TRUE(finished) << "session did not stop by itself after max_sets";
    }

    const fs::path out = config.out;
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(out), 0U);
    sv_it::InspectOptions options;
    options.channels = channels;
    options.segment_ns = kTwoSecondsNs;
    options.fake_payload = true;
    sv_it::RunReport run;
    ASSERT_NO_FATAL_FAILURE(sv_it::inspect_run(out / ("run_" + run_id), options, run));
    ASSERT_EQ(run.segments.size(), 3U);

    // Every planned tick is recorded exactly once, including drops.
    const auto sets = run.all_sets();
    ASSERT_EQ(sets.size(), 150U) << reason_histogram(sets);
    for (std::size_t i = 0; i < sets.size(); ++i) EXPECT_EQ(sets[i].set_id, static_cast<std::uint64_t>(i));
    for (const auto& segment : run.segments) EXPECT_EQ(segment.sets.size(), 50U);
    for (const std::uint64_t tick : {std::uint64_t{50}, std::uint64_t{51}}) {
        const auto& row = sets[static_cast<std::size_t>(tick)];
        EXPECT_FALSE(row.accepted) << "tick " << tick;
        EXPECT_EQ(row.drop_reason, "missing") << "tick " << tick;
        EXPECT_NE(row.missing_mask & 1U, 0U) << "bit 0 marks channel 0, tick " << tick;
    }
    for (const auto& segment : run.segments) {
        EXPECT_FALSE(segment.video_empty) << "segment " << segment.id << ": " << reason_histogram(segment.sets);
    }

    const auto seg1_accepted = run.segments[1].accepted_ids();
    ASSERT_FALSE(seg1_accepted.empty());
    const std::uint64_t first_real = seg1_accepted.front();
    EXPECT_GE(first_real, 52U);

    for (std::size_t ch = 0; ch < channels; ++ch) {
        SCOPED_TRACE("channel " + std::to_string(ch));
        const auto jobs = recorder->channel(ch);
        for (const auto& job : jobs) {
            EXPECT_NE(job.set_id, 50U) << "dropped set reached the encoder";
            EXPECT_NE(job.set_id, 51U) << "dropped set reached the encoder";
        }
        const auto first_seg1 = std::find_if(jobs.begin(), jobs.end(),
                                             [](const sv_it::EncodeLogEntry& e) { return e.segment_id == 1; });
        ASSERT_NE(first_seg1, jobs.end());
        EXPECT_EQ(first_seg1->set_id, first_real) << "first submitted set of segment 1";
        EXPECT_TRUE(first_seg1->keyframe) << "segment change must force an IDR on the next real input";
        ASSERT_NE(first_seg1, jobs.begin());
        EXPECT_EQ(std::prev(first_seg1)->segment_id, 0U);
        EXPECT_LT(std::prev(first_seg1)->set_id, 50U);
        const auto& frames = run.segments[1].frames[ch];
        ASSERT_FALSE(frames.empty());
        EXPECT_EQ(frames.front().set_id, first_real);
        EXPECT_TRUE(frames.front().keyframe);
        for (const auto& segment : run.segments) {
            ASSERT_FALSE(segment.frames[ch].empty());
            EXPECT_TRUE(segment.frames[ch].front().keyframe) << "segment " << segment.id;
        }
    }
    expect_recorded_jobs_consistent(*recorder, kTwoSecondsNs);
    expect_same_jobs_on_all_channels(*recorder, channels, run.accepted_ids());

    const sv::StatusSnapshot status = board.snapshot();
    SV_METRIC("channels", channels);
    SV_METRIC("segments", run.segments.size());
    SV_METRIC("expected_sets", status.sync_status.expected_sets);
    SV_METRIC("accepted_sets", status.sync_status.accepted_sets);
    SV_METRIC("dropped_missing", status.sync_status.dropped.missing);
    SV_METRIC("max_offset_ms", status.sync_status.max_offset_ms);
    sv_it::expect_board_matches_run(status, run, out, run_id);
    EXPECT_EQ(status.sync_status.expected_sets, 150U);
    EXPECT_GE(status.sync_status.dropped.missing, 2U);
    ASSERT_EQ(status.channel_status.size(), channels);
    for (const auto& channel : status.channel_status) {
        EXPECT_EQ(channel.sync_basis, sv::SyncBasis::Simulation);
    }
    EXPECT_EQ(status.sync_status.sync_basis, sv::SyncBasis::Simulation);
}

TEST(CorePipelineE2E, ThreeChannelsThreeSegmentsBoundaryDropForcesIdr) {
    SV_SPEC("REQ-3.2,REQ-3.3,REQ-3.7", "INV-1,INV-2,INV-3,INV-5",
            "3채널 3구간 세션: 경계 결손 세트 폐기 후 다음 실제 세트가 IDR",
            "합성 소스 3채널 25 fps, D=2 s, max_sets=150, 채널 0이 tick 50·51(구간 1 첫 두 tick)을 누락",
            "실제 Session을 시스템 시계로 끝까지 실행하고 커밋된 run 디렉터리를 재검사",
            "150개 tick이 한 번씩 기록되고 50·51은 missing으로 폐기되어 인코더에 가지 않으며, 구간 1 첫 실제 세트가 "
            "모든 채널에서 IDR이고 채널별 프레임 열이 동일, 회계식과 saved_files가 커밋 결과와 일치");
    run_boundary_drop_case(3);
}

TEST(CorePipelineE2E, FourChannelsThreeSegmentsBoundaryDropForcesIdr) {
    SV_SPEC("REQ-3.2,REQ-3.3,REQ-3.7", "INV-1,INV-2,INV-3,INV-5",
            "4채널 3구간 세션: 경계 결손 세트 폐기 후 다음 실제 세트가 IDR",
            "합성 소스 4채널(최대 채널 수) 25 fps, D=2 s, max_sets=150, 채널 0이 tick 50·51을 누락",
            "실제 Session을 시스템 시계로 끝까지 실행하고 커밋된 run 디렉터리를 재검사",
            "4채널 모두 같은 set_id 열을 인코딩하고 구간마다 IDR로 시작하며 .part 잔여물 0, 회계식이 sets.csv와 일치");
    run_boundary_drop_case(4);
}

// Channel 2 publishes 8 ms late for every tick of segment 1 (ticks 50..99):
// every set there violates the 2 ms budget, segment 1 commits with
// video_empty=true and no channel files, and segment 2 restarts with an IDR.
TEST(CorePipelineE2E, MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr) {
    SV_SPEC("REQ-3.2,REQ-3.3,REQ-3.7", "INV-1,INV-2,INV-3,INV-4",
            "2 ms 초과 오프셋 구간은 영상 없이 커밋되고 다음 구간은 IDR로 재시작",
            "3채널 세션에서 채널 2가 구간 1(tick 50..99) 동안 매 tick 8 ms 늦게 publish",
            "세션을 끝까지 실행하고 sets.csv·manifest·채널 파일과 StatusBoard를 확인",
            "구간 1의 50세트가 모두 offset(>2,000,000 ns)으로 폐기되어 video_empty=true·채널 파일 없음·센서는 보존, "
            "구간 2는 IDR로 시작하고 max_offset_ms>2로 위반을 숨기지 않음");
    sv_it::TempDir tmp("core_video_empty");
    sv::Config config = make_config(tmp.path() / "out", 3, 150, kTwoSecondsNs);
    ASSERT_NO_THROW(sv::validate_config(config));

    auto recorder = std::make_shared<sv_it::EncodeRecorder>();
    sv::SessionResources resources = synthetic_resources(config, recorder);
    resources.sources[2] = std::make_unique<LateReturnSource>(make_synthetic(config, 2), 50, 100,
                                                              sv::Nanoseconds(8'000'000));
    sv::SystemClock clock;
    sv::StatusBoard board;
    const std::string run_id = "itempty";
    {
        sv::Session session(config, run_id, std::move(resources), clock, board);
        bool finished = false;
        ASSERT_NO_THROW(finished = sv_it::run_until_finished(session, kRunTimeout));
        ASSERT_TRUE(finished);
    }

    const fs::path out = config.out;
    sv_it::InspectOptions options;
    options.channels = 3;
    options.fake_payload = true;
    sv_it::RunReport run;
    ASSERT_NO_FATAL_FAILURE(sv_it::inspect_run(out / ("run_" + run_id), options, run));
    ASSERT_EQ(run.segments.size(), 3U);

    const auto& middle = run.segments[1];
    ASSERT_EQ(middle.sets.size(), 50U);
    for (const auto& row : middle.sets) {
        EXPECT_FALSE(row.accepted) << "set " << row.set_id;
        EXPECT_EQ(row.drop_reason, "offset") << "set " << row.set_id << " (" << reason_histogram(middle.sets) << ")";
        if (row.drop_reason == "offset") {
            ASSERT_TRUE(row.offset_ns.has_value());
            EXPECT_GT(*row.offset_ns, 2'000'000);
        }
    }
    EXPECT_TRUE(middle.video_empty);
    for (std::size_t ch = 0; ch < 3; ++ch) {
        EXPECT_TRUE(middle.frames[ch].empty());
        EXPECT_FALSE(fs::exists(middle.dir / ("channel_" + std::to_string(ch) + ".h264")));
    }
    EXPECT_FALSE(middle.sensors.empty()) << "sensor data still belongs to an empty-video segment";
    EXPECT_FALSE(run.segments[0].video_empty) << reason_histogram(run.segments[0].sets);
    EXPECT_FALSE(run.segments[2].video_empty) << reason_histogram(run.segments[2].sets);

    const auto seg2_accepted = run.segments[2].accepted_ids();
    ASSERT_FALSE(seg2_accepted.empty());
    for (std::size_t ch = 0; ch < 3; ++ch) {
        SCOPED_TRACE("channel " + std::to_string(ch));
        const auto jobs = recorder->channel(ch);
        for (const auto& job : jobs) EXPECT_NE(job.segment_id, 1U) << "set " << job.set_id << " was encoded";
        const auto first_seg2 = std::find_if(jobs.begin(), jobs.end(),
                                             [](const sv_it::EncodeLogEntry& e) { return e.segment_id == 2; });
        ASSERT_NE(first_seg2, jobs.end());
        EXPECT_EQ(first_seg2->set_id, seg2_accepted.front());
        EXPECT_TRUE(first_seg2->keyframe) << "segment 2 must restart with an IDR";
        EXPECT_TRUE(run.segments[2].frames[ch].front().keyframe);
    }
    expect_recorded_jobs_consistent(*recorder, kTwoSecondsNs);
    expect_same_jobs_on_all_channels(*recorder, 3, run.accepted_ids());

    const sv::StatusSnapshot status = board.snapshot();
    SV_METRIC("dropped_offset", status.sync_status.dropped.offset);
    SV_METRIC("accepted_sets", status.sync_status.accepted_sets);
    SV_METRIC("max_offset_ms", status.sync_status.max_offset_ms);
    SV_METRIC("p99_offset_ms", status.sync_status.p99_offset_ms);
    sv_it::expect_board_matches_run(status, run, out, run_id);
    EXPECT_GE(status.sync_status.dropped.offset, 50U);
    EXPECT_GT(status.sync_status.max_offset_ms, 2.0) << "violations must be visible in max_offset_ms";
}

// A stalled storage stage must back-pressure into whole-set drops at the
// assembler, never into per-channel gaps after encoding.
TEST(CorePipelineE2E, SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned) {
    SV_SPEC("REQ-3.2,REQ-3.3", "INV-1,INV-3,INV-5,INV-6",
            "저장 단계 정체는 조립기의 세트 단위 overload 폐기로만 나타남",
            "queue_depth=2, storage_capacity=8인 3채널 세션과 세트 20..59마다 40 ms 멈추는 저장 단계",
            "세션을 tick 한도까지 실행하고 종료 시 큐를 drain",
            "세션이 교착 없이 끝나고 overload 폐기가 생기며(missing/offset 판정 이후), 승인된 세트는 모든 채널에서 "
            "인코딩·기록되어 written_sets=accepted_sets, .part 잔여물 0");
    sv_it::TempDir tmp("core_backpressure");
    sv::Config config = make_config(tmp.path() / "out", 3, 100, kTwoSecondsNs);
    config.queue_depth = 2;
    config.storage_capacity = 8;
    ASSERT_NO_THROW(sv::validate_config(config));

    auto recorder = std::make_shared<sv_it::EncodeRecorder>();
    auto stalls = std::make_shared<std::atomic<std::uint64_t>>(0);
    sv::SessionResources resources = synthetic_resources(config, recorder);
    resources.sink_factory = [stalls](const sv::Config& sink_config, sv::RunInfo run_info,
                                      sv::CommitHandler on_commit) -> std::unique_ptr<sv::ISegmentSink> {
        auto writer = std::make_unique<sv::SegmentWriter>(sink_config, std::move(run_info), std::move(on_commit));
        return std::make_unique<SlowSink>(std::move(writer), 20, 60, std::chrono::milliseconds(40), stalls);
    };
    sv::SystemClock clock;
    sv::StatusBoard board;
    const std::string run_id = "itbackpressure";
    {
        sv::Session session(config, run_id, std::move(resources), clock, board);
        bool finished = false;
        ASSERT_NO_THROW(finished = sv_it::run_until_finished(session, kRunTimeout));
        ASSERT_TRUE(finished);
    }
    EXPECT_GT(stalls->load(), 0U) << "the slow sink never stalled";

    const fs::path out = config.out;
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(out), 0U);
    sv_it::InspectOptions options;
    options.channels = 3;
    options.fake_payload = true;
    sv_it::RunReport run;
    ASSERT_NO_FATAL_FAILURE(sv_it::inspect_run(out / ("run_" + run_id), options, run));
    ASSERT_EQ(run.segments.size(), 2U);

    const auto sets = run.all_sets();
    ASSERT_EQ(sets.size(), 100U);
    const auto accepted = run.accepted_ids();
    EXPECT_LT(accepted.size(), sets.size()) << "the stall should force drops: " << reason_histogram(sets);
    EXPECT_GT(run.count_reason("overload"), 0U) << reason_histogram(sets);
    for (const auto& row : sets) {
        if (row.drop_reason != "overload") continue;
        EXPECT_EQ(row.missing_mask, 0U) << "overload is decided after missing";
        ASSERT_TRUE(row.offset_ns.has_value());
        EXPECT_LE(*row.offset_ns, 2'000'000) << "overload is decided after offset";
    }
    // Everything that was admitted was encoded on every channel and written.
    expect_same_jobs_on_all_channels(*recorder, 3, accepted);
    expect_recorded_jobs_consistent(*recorder, kTwoSecondsNs);

    const sv::StatusSnapshot status = board.snapshot();
    SV_METRIC("sink_stalls", stalls->load());
    SV_METRIC("accepted_sets", status.sync_status.accepted_sets);
    SV_METRIC("dropped_overload", status.sync_status.dropped.overload);
    sv_it::expect_board_matches_run(status, run, out, run_id);
    EXPECT_EQ(status.sync_status.written_sets, status.sync_status.accepted_sets);
    EXPECT_GT(status.sync_status.dropped.overload, 0U);
}

// Two sessions run back to back on one process-owned StatusBoard: the second
// one starts from fresh per-run state (queues, pools, statistics) and its
// counters describe only its own run.
TEST(CorePipelineE2E, BackToBackSessionsOnSharedBoardStartClean) {
    SV_SPEC("REQ-3.2,REQ-3.7", "INV-3,INV-7", "같은 StatusBoard에서 연속 세션이 이전 세션 상태 없이 시작",
            "프로세스 소유 StatusBoard 하나와, 채널 0이 tick 10·11을 누락하는 첫 세션(50 tick)",
            "첫 세션 종료 후 같은 보드로 결손 없는 두 번째 세션(25 tick)을 새 자원으로 실행",
            "두 번째 세션의 run_id·expected_sets·dropped·accepted가 자기 run의 sets.csv와만 일치하고 "
            "첫 세션의 missing 폐기가 남지 않으며 회계식이 성립");
    sv_it::TempDir tmp("core_restart");
    sv::SystemClock clock;
    sv::StatusBoard board;

    sv::Config first = make_config(tmp.path() / "out", 3, 50, kTwoSecondsNs);
    std::get<sv::SyntheticSourceConfig>(first.sources[0]).missing_ticks = {10, 11};
    ASSERT_NO_THROW(sv::validate_config(first));
    {
        auto recorder = std::make_shared<sv_it::EncodeRecorder>();
        sv::Session session(first, "itrestart1", synthetic_resources(first, recorder), clock, board);
        bool finished = false;
        ASSERT_NO_THROW(finished = sv_it::run_until_finished(session, kRunTimeout));
        ASSERT_TRUE(finished);
    }
    const sv::StatusSnapshot after_first = board.snapshot();
    ASSERT_GE(after_first.sync_status.dropped.missing, 2U) << "the first run must leave drops behind";
    ASSERT_EQ(after_first.sync_status.expected_sets, 50U);

    sv::Config second = make_config(tmp.path() / "out", 3, 25, kTwoSecondsNs);
    ASSERT_NO_THROW(sv::validate_config(second));
    auto recorder = std::make_shared<sv_it::EncodeRecorder>();
    {
        sv::Session session(second, "itrestart2", synthetic_resources(second, recorder), clock, board);
        bool finished = false;
        ASSERT_NO_THROW(finished = sv_it::run_until_finished(session, kRunTimeout));
        ASSERT_TRUE(finished);
    }

    sv_it::InspectOptions options;
    options.channels = 3;
    options.segment_ns = kTwoSecondsNs;
    options.fake_payload = true;
    sv_it::RunReport run;
    ASSERT_NO_FATAL_FAILURE(sv_it::inspect_run(second.out / "run_itrestart2", options, run));
    const auto sets = run.all_sets();
    ASSERT_EQ(sets.size(), 25U);

    const sv::StatusSnapshot status = board.snapshot();
    SV_METRIC("first_dropped_missing", after_first.sync_status.dropped.missing);
    SV_METRIC("second_expected_sets", status.sync_status.expected_sets);
    SV_METRIC("second_dropped_missing", status.sync_status.dropped.missing);
    EXPECT_EQ(status.run_id, "itrestart2");
    sv_it::expect_accounting(status.sync_status);
    EXPECT_EQ(status.sync_status.expected_sets, 25U) << "per-run counters must restart from zero";
    EXPECT_EQ(status.sync_status.accepted_sets, static_cast<std::uint64_t>(run.accepted_ids().size()));
    EXPECT_EQ(status.sync_status.written_sets, static_cast<std::uint64_t>(run.accepted_ids().size()));
    EXPECT_EQ(status.sync_status.dropped.missing, static_cast<std::uint64_t>(run.count_reason("missing")));
    EXPECT_EQ(status.sync_status.dropped.timeout, static_cast<std::uint64_t>(run.count_reason("timeout")));
    EXPECT_EQ(status.sync_status.dropped.offset, static_cast<std::uint64_t>(run.count_reason("offset")));
    EXPECT_EQ(status.sync_status.dropped.overload, static_cast<std::uint64_t>(run.count_reason("overload")));
    EXPECT_LT(status.sync_status.dropped.missing, after_first.sync_status.dropped.missing)
        << "missing drops of the first run leaked into the second";
    expect_recorded_jobs_consistent(*recorder, kTwoSecondsNs);
    expect_same_jobs_on_all_channels(*recorder, 3, run.accepted_ids());
}

}  // namespace
