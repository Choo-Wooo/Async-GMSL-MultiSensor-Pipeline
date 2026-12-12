// sv_bench integration tests: raw I420 encoder, null sink and the preloaded
// file source.

#include "int_helpers.hpp"
#include "int_spec_doc.hpp"
#include "int_video_fixture.hpp"

#include "sv/bench_adapters.hpp"
#include "sv/buffer_pool.hpp"
#include "sv/sensor_sources.hpp"
#include "sv/session.hpp"
#include "sv/synthetic_source.hpp"
#include "sv/time.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

constexpr std::int64_t kPeriodNs = 40'000'000;

sv::VideoConfig video_config(int width, int height) {
    sv::VideoConfig video;
    video.width = width;
    video.height = height;
    video.fps_num = 25;
    video.fps_den = 1;
    return video;
}

// ============================================================ raw encoder

void run_raw_encoder_case(int width, int height, std::uint64_t frames) {
    const sv::VideoConfig video = video_config(width, height);
    std::unique_ptr<sv::IEncoder> encoder;
    ASSERT_NO_THROW(encoder = sv::make_raw_encoder(video));
    ASSERT_TRUE(encoder);
    const std::size_t frame_bytes = sv_it::i420_size(width, height);
    sv::BufferPool pool(4, frame_bytes);

    std::vector<std::uint64_t> input_hashes;
    std::vector<sv::AccessUnit> units;
    for (std::uint64_t tick = 0; tick < frames; ++tick) {
        sv::EncodeJob job;
        job.segment_id = 0;
        job.frame.lease = pool.try_acquire();
        ASSERT_TRUE(job.frame.lease);
        sv::Slot& slot = *job.frame.lease;
        ASSERT_GE(slot.size(), frame_bytes);
        sv_it::fill_test_pattern(slot.data(), frame_bytes, width, height, tick * 7 + 3);
        sv::draw_barcode(sv::I420Span{slot.data(), frame_bytes, width, height}, 1, static_cast<std::uint32_t>(tick), 0);
        input_hashes.push_back(sv_it::fnv1a(slot.data(), frame_bytes));
        job.frame.info.channel = 1;
        job.frame.info.set_id = tick;
        job.frame.info.source_seq = tick;
        std::vector<sv::AccessUnit> out;
        ASSERT_NO_THROW(out = encoder->encode(std::move(job)));
        for (auto& unit : out) units.push_back(std::move(unit));
    }
    std::vector<sv::AccessUnit> tail;
    ASSERT_NO_THROW(tail = encoder->flush());
    for (auto& unit : tail) units.push_back(std::move(unit));
    EXPECT_EQ(pool.available(), pool.capacity()) << "raw encoder must release input leases";

    ASSERT_EQ(units.size(), static_cast<std::size_t>(frames));
    std::uint64_t total = 0;
    for (std::size_t k = 0; k < units.size(); ++k) {
        SCOPED_TRACE("frame " + std::to_string(k));
        const auto& unit = units[k];
        total += unit.bytes.size();
        EXPECT_EQ(unit.bytes.size(), frame_bytes) << "raw output is exactly one I420 frame";
        EXPECT_EQ(unit.info.set_id, static_cast<std::uint64_t>(k));
        EXPECT_EQ(unit.output_pts, static_cast<std::int64_t>(k));
        EXPECT_EQ(sv_it::fnv1a(unit.bytes), input_hashes[k]) << "pixels must be preserved bit-exactly";
        const auto decoded = sv_it::decode_barcode(unit.bytes.data(), static_cast<std::size_t>(width), width, height);
        EXPECT_EQ(decoded.status, sv_it::BarcodeStatus::Ok);
        EXPECT_EQ(decoded.payload, (sv_it::BarcodePayload{1, static_cast<std::uint32_t>(k), 0}));
    }
    SV_METRIC("raw_bytes", total);
    EXPECT_EQ(total, frames * static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) * 3U / 2U);
}

TEST(RawEncoder, OutputIsExactI420Frames320x240) {
    SV_SPEC("REQ-3.3", "", "Raw 인코더는 입력 I420 프레임을 그대로 출력 (320x240)",
            "바코드가 그려진 320x240 I420 프레임 12개와 make_raw_encoder",
            "프레임마다 encode() 후 flush()",
            "AU마다 정확히 W*H*3/2 바이트이고 바코드가 원본과 같으며 총 바이트가 프레임 수와 일치");
    run_raw_encoder_case(320, 240, 12);
}

TEST(RawEncoder, OutputIsExactI420Frames1920x1080) {
    SV_SPEC("REQ-3.3", "", "Raw 인코더는 입력 I420 프레임을 그대로 출력 (1920x1080)",
            "바코드가 그려진 2 MP I420 프레임 3개와 make_raw_encoder",
            "프레임마다 encode() 후 flush()",
            "AU마다 정확히 3,110,400 바이트이고 바코드가 원본과 같음");
    run_raw_encoder_case(1920, 1080, 3);
}

// ============================================================ null sink

sv::SetRecord make_set(std::uint64_t id, std::size_t channels) {
    sv::SetRecord record;
    record.set_id = id;
    record.segment_id = id / 50;
    record.target_ns = static_cast<std::int64_t>(id) * kPeriodNs;
    record.channels.resize(channels);
    for (std::size_t ch = 0; ch < channels; ++ch) {
        record.channels[ch].channel = ch;
        record.channels[ch].set_id = id;
        record.channels[ch].publish_ns = record.target_ns;
    }
    record.offset_ns = 0;
    record.drop_reason = id % 7 == 0 ? sv::DropReason::Overload : sv::DropReason::None;
    return record;
}

TEST(NullSink, ConsumesLargeMixedEventStreamWithoutThrowing) {
    SV_SPEC("REQ-3.3", "", "NullSink는 대량 혼합 이벤트를 막힘 없이 소비",
            "4채널 5,000세트 분량의 SetRecord·AccessUnit·SensorSample·SegmentDone 이벤트",
            "모든 이벤트를 write()하고 finish() 호출",
            "예외 없이 30 s 안에 끝남");
    std::unique_ptr<sv::ISegmentSink> sink;
    ASSERT_NO_THROW(sink = sv::make_null_sink());
    ASSERT_TRUE(sink);
    const auto start = std::chrono::steady_clock::now();
    for (std::uint64_t id = 0; id < 5000; ++id) {
        ASSERT_NO_THROW(sink->write(make_set(id, 4)));
        for (std::size_t ch = 0; ch < 4; ++ch) {
            sv::AccessUnit unit;
            unit.info.channel = ch;
            unit.info.set_id = id;
            unit.segment_id = id / 50;
            unit.output_pts = static_cast<std::int64_t>(id);
            unit.keyframe = id % 50 == 0;
            unit.bytes.assign(1024, static_cast<std::uint8_t>(id & 0xFFU));
            ASSERT_NO_THROW(sink->write(std::move(unit)));
        }
        if (id % 4 == 0) {
            sv::SensorSample sample;
            sample.sample_id = id / 4;
            sample.sample_ns = static_cast<std::int64_t>(id) * kPeriodNs;
            ASSERT_NO_THROW(sink->write(sample));
        }
        if (id % 50 == 49) {
            ASSERT_NO_THROW(sink->write(sv::SegmentDone{sv::Producer::Assembler, 0, id / 50}));
            for (std::size_t ch = 0; ch < 4; ++ch) {
                ASSERT_NO_THROW(sink->write(sv::SegmentDone{sv::Producer::Encoder, ch, id / 50}));
            }
            ASSERT_NO_THROW(sink->write(sv::SegmentDone{sv::Producer::Sensor, 0, id / 50}));
        }
    }
    ASSERT_NO_THROW(sink->write(sv::SegmentDone{sv::Producer::Assembler, 0, UINT64_MAX}));
    EXPECT_NO_THROW(sink->finish());
    const auto elapsed = std::chrono::steady_clock::now() - start;
    SV_METRIC("events_ms", std::chrono::duration<double, std::milli>(elapsed).count());
    EXPECT_LT(elapsed, 30s) << "null sink must not block";
}

TEST(NullSink, AbortIsSafeAtAnyPoint) {
    SV_SPEC("REQ-3.3", "INV-6", "NullSink abort는 어느 시점에서도 안전",
            "이벤트를 하나 받은 sink와 아무것도 받지 않은 sink",
            "abort()를 반복 호출",
            "예외·대기 없이 반환되고 중복 abort도 안전");
    std::unique_ptr<sv::ISegmentSink> sink = sv::make_null_sink();
    ASSERT_TRUE(sink);
    ASSERT_NO_THROW(sink->write(make_set(0, 3)));
    sink->abort();
    sink->abort();
    std::unique_ptr<sv::ISegmentSink> untouched = sv::make_null_sink();
    untouched->abort();
}

// A whole session with the null sink as storage (codec "null" path): it runs to
// the tick limit, writes no segment and keeps the accounting identities.
TEST(NullSink, DrivesSessionToCompletionWithoutCommits) {
    SV_SPEC("REQ-3.2,REQ-3.3", "INV-3,INV-5", "NullSink 저장으로 세션이 커밋 없이 끝까지 실행",
            "합성 3채널, codec=null, max_sets=50, sink_factory가 make_null_sink를 반환",
            "세션을 tick 한도까지 실행",
            "커밋된 구간과 saved_files가 없고 회계식이 성립하며 프레임은 인코더를 통과");
    sv_it::TempDir tmp("null_sink_session");
    sv::Config config;
    config.collector_id = "sv-it";
    config.video = video_config(320, 240);
    config.sources.assign(3, sv::SyntheticSourceConfig{});
    config.out = tmp.path() / "out";
    config.segment_ns = 1'000'000'000;
    config.min_free_bytes = 1024ULL * 1024ULL;
    config.max_sets = 50;
    config.codec = sv::Codec::Null;
    config.network.enabled = false;
    ASSERT_NO_THROW(sv::validate_config(config));

    auto recorder = std::make_shared<sv_it::EncodeRecorder>();
    sv::SessionResources resources;
    for (std::size_t ch = 0; ch < 3; ++ch) {
        sv::SyntheticSourceConfig source;
        source.seed = static_cast<std::uint32_t>(ch + 1);
        resources.sources.push_back(std::make_unique<sv::SyntheticVideoSource>(config.video, source));
        resources.encoders.push_back(std::make_unique<sv_it::FakeAnnexBEncoder>(config.video, recorder));
    }
    resources.sensor = std::make_unique<sv::SimulatedSensorSource>(7);
    resources.sink_factory = [](const sv::Config&, sv::RunInfo, sv::CommitHandler) { return sv::make_null_sink(); };

    sv::SystemClock clock;
    sv::StatusBoard board;
    {
        sv::Session session(config, "itnull", std::move(resources), clock, board);
        bool finished = false;
        ASSERT_NO_THROW(finished = sv_it::run_until_finished(session, std::chrono::milliseconds(60'000)));
        ASSERT_TRUE(finished);
    }
    if (fs::exists(config.out / "run_itnull")) {
        EXPECT_TRUE(sv_it::committed_segments(config.out / "run_itnull").empty()) << "null sink must not commit";
    }
    const sv::StatusSnapshot status = board.snapshot();
    SV_METRIC("expected_sets", status.sync_status.expected_sets);
    SV_METRIC("accepted_sets", status.sync_status.accepted_sets);
    sv_it::expect_accounting(status.sync_status);
    EXPECT_EQ(status.sync_status.expected_sets, 50U);
    EXPECT_TRUE(status.saved_files.empty());
    EXPECT_FALSE(recorder->entries().empty()) << "frames still flow through the encoders";
}

// ============================================================ preloaded source

TEST(PreloadedSource, LoopsPreloadedFramesWithOriginalBarcodesAndNewEpochs) {
    SV_SPEC("REQ-3.1", "", "사전 적재 소스는 원본 바코드·픽셀로 반복하고 epoch를 증가",
            "8프레임 AVI를 loop=true, preloaded=true로 적재한 소스와 4슬롯 풀",
            "27 tick을 순서대로 읽음",
            "매 tick 프레임이 나오고 epoch=tick/8, seq=tick%8이며 반복 프레임의 픽셀 해시와 원본 바코드가 같음");
    sv_it::TempDir tmp("preloaded");
    const fs::path path = tmp.path() / "clip.avi";
    constexpr int kFrames = 8;
    if (!sv_it::write_barcode_video(path, 320, 240, kFrames, 25.0)) {
        GTEST_SKIP() << "no OpenCV MJPG writer backend available";
    }
    const sv::VideoConfig video = video_config(320, 240);
    std::unique_ptr<sv::IVideoSource> source;
    ASSERT_NO_THROW(source = sv::make_preloaded_source(video, sv::FileSourceConfig{path, true, true}));
    ASSERT_TRUE(source);
    EXPECT_EQ(source->traits().sync_basis, sv::SyncBasis::Simulation);

    sv::SystemClock clock;
    sv::StopState stop;
    sv::BufferPool pool(4, sv_it::i420_size(320, 240));
    const sv::TimePoint t0 = clock.now() + 200ms;
    std::map<std::uint64_t, std::uint64_t> hash_by_seq;
    constexpr std::uint64_t kTicks = 3 * kFrames + 3;
    for (std::uint64_t tick = 0; tick < kTicks; ++tick) {
        SCOPED_TRACE("tick " + std::to_string(tick));
        const sv::VideoRequest request{std::size_t{0}, tick, t0,
                                       t0 + sv::Nanoseconds(static_cast<std::int64_t>(tick) * kPeriodNs),
                                       sv::Nanoseconds(kPeriodNs), pool, clock, stop};
        const sv::ReadVideo result = source->read(request);
        ASSERT_TRUE(std::holds_alternative<sv::PreparedFrame>(result)) << "index " << result.index();
        const auto& frame = std::get<sv::PreparedFrame>(result);
        EXPECT_EQ(frame.info.source_epoch, tick / kFrames) << "each loop increments source_epoch";
        EXPECT_EQ(frame.info.source_seq, tick % kFrames) << "each loop resets source_seq";
        ASSERT_TRUE(frame.lease);
        const auto decoded = sv_it::decode_barcode(frame.lease->data(), 320, 320, 240);
        ASSERT_EQ(decoded.status, sv_it::BarcodeStatus::Ok);
        EXPECT_EQ(decoded.payload, (sv_it::BarcodePayload{0, static_cast<std::uint32_t>(tick % kFrames), 0}))
            << "preloaded pixels keep the original barcode";
        const std::uint64_t hash = sv_it::fnv1a(frame.lease->data(), sv_it::i420_size(320, 240));
        const auto [it, inserted] = hash_by_seq.emplace(tick % kFrames, hash);
        if (!inserted) {
            EXPECT_EQ(it->second, hash) << "a looped frame must repeat the preloaded pixels";
        }
    }
}

}  // namespace
