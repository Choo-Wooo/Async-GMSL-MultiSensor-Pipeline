// sv_media integration tests: real x264 encoding, LatestFrameGrabber around a
// scripted blocking live source, the OpenCV file source with looping, and a
// full Session over file sources, a CSV sensor, x264 and SegmentWriter.

#include "int_helpers.hpp"
#include "int_spec_doc.hpp"
#include "int_video_fixture.hpp"
#include "../common/fake_clock.hpp"

#include "sv/buffer_pool.hpp"
#include "sv/media_adapters.hpp"
#include "sv/segment_writer.hpp"
#include "sv/sensor_sources.hpp"
#include "sv/session.hpp"
#include "sv/synthetic_source.hpp"
#include "sv/time.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

constexpr std::int64_t kPeriodNs = 40'000'000;  // 25 fps

sv::VideoConfig video_config(int width, int height) {
    sv::VideoConfig video;
    video.width = width;
    video.height = height;
    video.fps_num = 25;
    video.fps_den = 1;
    video.x264_threads = 1;
    video.opencv_threads = 0;
    return video;
}

// ============================================================ x264

// Encodes `before` frames of segment 0, skips `gap` ticks (sets dropped at the
// boundary never reach the encoder) and encodes `after` frames of segment 1.
void run_x264_segment_switch(int width, int height, std::uint64_t before, std::uint64_t gap, std::uint64_t after) {
    const sv::VideoConfig video = video_config(width, height);
    std::unique_ptr<sv::IEncoder> encoder;
    ASSERT_NO_THROW(encoder = sv::make_x264_encoder(video));
    ASSERT_TRUE(encoder);

    const std::uint64_t total = before + after;
    sv::BufferPool pool(static_cast<std::size_t>(total), sv_it::i420_size(width, height));
    std::vector<sv::AccessUnit> units;
    std::vector<std::uint64_t> hashes_at_receipt;
    std::vector<std::uint8_t> first_copy;
    const auto collect = [&](std::vector<sv::AccessUnit> batch) {
        for (auto& unit : batch) {
            hashes_at_receipt.push_back(sv_it::fnv1a(unit.bytes));
            if (units.empty()) first_copy = unit.bytes;
            units.push_back(std::move(unit));
        }
    };

    std::uint64_t tick = 0;
    for (std::uint64_t i = 0; i < total; ++i) {
        if (i == before) tick += gap;
        sv::EncodeJob job;
        job.segment_id = i < before ? 0U : 1U;
        job.frame.lease = pool.try_acquire();
        ASSERT_TRUE(job.frame.lease) << "pool exhausted at frame " << i;
        sv::Slot& slot = *job.frame.lease;
        sv_it::fill_test_pattern(slot.data(), slot.size(), width, height, tick);
        sv::draw_barcode(sv::I420Span{slot.data(), slot.size(), width, height}, 0, static_cast<std::uint32_t>(tick), 0);
        job.frame.info.channel = 0;
        job.frame.info.set_id = tick;
        job.frame.info.source_seq = tick;
        job.frame.info.timebase = "1/25";
        job.frame.info.publish_ns = static_cast<std::int64_t>(tick) * kPeriodNs;
        std::vector<sv::AccessUnit> out;
        ASSERT_NO_THROW(out = encoder->encode(std::move(job)));
        collect(std::move(out));
        ++tick;
    }
    std::vector<sv::AccessUnit> tail;
    ASSERT_NO_THROW(tail = encoder->flush());
    collect(std::move(tail));
    std::vector<sv::AccessUnit> again;
    ASSERT_NO_THROW(again = encoder->flush());
    EXPECT_TRUE(again.empty()) << "flush() must drain every delayed frame";
    EXPECT_EQ(pool.available(), pool.capacity()) << "the encoder must not retain input leases";

    ASSERT_EQ(units.size(), static_cast<std::size_t>(total)) << "every input produces exactly one access unit";
    std::optional<std::size_t> first_seg1;
    for (std::size_t k = 0; k < units.size(); ++k) {
        const auto& unit = units[k];
        SCOPED_TRACE("access unit " + std::to_string(k) + " set " + std::to_string(unit.info.set_id));
        if (k > 0) {
            EXPECT_GT(unit.info.set_id, units[k - 1].info.set_id) << "output must keep input order";
        }
        EXPECT_EQ(unit.output_pts, static_cast<std::int64_t>(unit.info.set_id));
        EXPECT_EQ(unit.segment_id, unit.info.set_id < before ? 0U : 1U);
        const auto nals = sv_it::parse_annexb(unit.bytes);
        ASSERT_FALSE(nals.empty());
        EXPECT_EQ(nals.front().start, std::size_t{0}) << "access unit must start on a start code";
        EXPECT_TRUE(std::any_of(nals.begin(), nals.end(), [](const sv_it::NalUnit& n) { return sv_it::is_vcl(n.type); }));
        EXPECT_EQ(unit.keyframe, sv_it::contains_nal(unit.bytes, 5)) << "keyframe flag must match an IDR slice";
        if (unit.segment_id == 1 && !first_seg1) first_seg1 = k;
    }
    std::size_t idr_units = 0;
    std::size_t total_bytes = 0;
    for (const auto& unit : units) {
        idr_units += unit.keyframe ? 1U : 0U;
        total_bytes += unit.bytes.size();
    }
    SV_METRIC("access_units", units.size());
    SV_METRIC("idr_units", idr_units);
    SV_METRIC("encoded_bytes", total_bytes);
    EXPECT_EQ(sv_it::idr_prefix_error(units.front().bytes), "");
    EXPECT_TRUE(units.front().keyframe);
    ASSERT_TRUE(first_seg1.has_value());
    const auto& boundary = units[*first_seg1];
    EXPECT_EQ(boundary.info.set_id, before + gap) << "first actually submitted tick of segment 1";
    EXPECT_TRUE(boundary.keyframe) << "segment change must force an IDR";
    EXPECT_EQ(sv_it::idr_prefix_error(boundary.bytes), "") << "segment 1 must be decodable on its own";

    // NAL payloads were copied: later encode() calls never rewrote earlier units.
    EXPECT_EQ(units.front().bytes, first_copy);
    for (std::size_t k = 0; k < units.size(); ++k) {
        EXPECT_EQ(sv_it::fnv1a(units[k].bytes), hashes_at_receipt[k]) << "access unit " << k << " changed";
        if (k > 0) {
            EXPECT_NE(units[k].bytes.data(), units[k - 1].bytes.data());
        }
    }
}

TEST(X264Encoder, SegmentSwitchForcesIdrAndCopiesNals320x240) {
    SV_SPEC("REQ-3.3", "INV-2", "x264: 구간 전환 시 IDR 강제와 NAL 복사 (320x240)",
            "실제 libx264 인코더, 구간 0 프레임 20개, 경계에서 폐기된 2 tick, 구간 1 프레임 20개",
            "프레임마다 encode() 후 flush()를 두 번 호출",
            "입력 1개당 AU 1개가 입력 순서대로 나오고 첫 AU와 구간 1 첫 실제 tick이 SPS/PPS+IDR로 시작, "
            "이후 encode가 이전 AU 바이트를 바꾸지 않으며 입력 lease를 모두 반환");
    run_x264_segment_switch(320, 240, 20, 2, 20);
}

TEST(X264Encoder, SegmentSwitchForcesIdrAndCopiesNals1920x1080) {
    SV_SPEC("REQ-3.3", "INV-2", "x264: 구간 전환 시 IDR 강제와 NAL 복사 (1920x1080)",
            "실제 libx264 인코더와 2 MP(1920x1080) 프레임 6+6개, 경계 폐기 2 tick",
            "프레임마다 encode() 후 flush()를 두 번 호출",
            "구간 1 첫 실제 tick이 단독 디코딩 가능한 SPS/PPS+IDR로 시작하고 keyframe 플래그가 IDR 슬라이스와 일치");
    run_x264_segment_switch(1920, 1080, 6, 2, 6);
}

// ============================================================ LatestFrameGrabber

// Blocking live source: read() waits until the test posts a frame or a stop
// is requested, like VideoCapture::read on a camera.
class ScriptedLiveSource final : public sv::IVideoSource {
public:
    explicit ScriptedLiveSource(sv::VideoConfig video) : video_(video) {}

    [[nodiscard]] sv::SourceTraits traits() const override {
        sv::SourceTraits traits;
        traits.sync_basis = sv::SyncBasis::HostObservation;
        traits.live = true;
        traits.width = video_.width;
        traits.height = video_.height;
        traits.fps = 25.0;
        traits.exposure_verified = false;
        return traits;
    }

    sv::ReadVideo read(const sv::VideoRequest& request) override {
        std::unique_lock<std::mutex> lock(mutex_);
        in_read_ = true;
        while (!stopped_ && !request.stop.stop_requested() && pending_.empty()) {
            cv_.wait_for(lock, 5ms);
        }
        in_read_ = false;
        if (stopped_ || request.stop.stop_requested()) return sv::Eof{};
        const std::uint32_t seq = pending_.front();
        pending_.pop_front();
        lock.unlock();

        sv::PreparedFrame frame;
        frame.info.channel = request.channel;
        frame.info.source_seq = seq;
        frame.info.arrival_ns = sv::relative_ns(request.clock.now(), request.t0);
        frame.lease = request.pool.try_acquire();
        if (!frame.lease) return sv::Missing{"pool_exhausted", frame.info};
        sv::Slot& slot = *frame.lease;
        sv_it::fill_test_pattern(slot.data(), slot.size(), video_.width, video_.height, seq);
        sv::draw_barcode(sv::I420Span{slot.data(), slot.size(), video_.width, video_.height},
                         static_cast<std::uint8_t>(request.channel & 0xFFU), seq, 0);
        frame.info.ready_ns = sv::relative_ns(request.clock.now(), request.t0);
        delivered_.fetch_add(1);
        return sv::ReadVideo{std::move(frame)};
    }

    void request_stop() noexcept override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
        }
        cv_.notify_all();
    }

    void post(std::uint32_t seq) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            pending_.push_back(seq);
        }
        cv_.notify_all();
    }

    // Waits until `count` frames were handed to the grabber, plus a settle
    // delay for the grabber to publish the newest one into its slot.
    [[nodiscard]] bool wait_delivered(std::uint64_t count) const {
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        while (delivered_.load() < count) {
            if (std::chrono::steady_clock::now() > deadline) return false;
            std::this_thread::sleep_for(2ms);
        }
        std::this_thread::sleep_for(30ms);
        return true;
    }

    [[nodiscard]] bool in_read() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return in_read_;
    }

private:
    sv::VideoConfig video_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::uint32_t> pending_;
    bool stopped_{false};
    bool in_read_{false};
    std::atomic<std::uint64_t> delivered_{0};
};

class LatestFrameGrabberIntegration : public ::testing::Test {
protected:
    void SetUp() override {
        auto source = std::make_unique<ScriptedLiveSource>(video_);
        live_ = source.get();
        ASSERT_NO_THROW(grabber_ = std::make_unique<sv::LatestFrameGrabber>(std::move(source), video_));
        t0_ = clock_.now();
    }
    void TearDown() override {
        if (grabber_) grabber_->request_stop();
        grabber_.reset();
    }

    sv::ReadVideo read_at(std::uint64_t tick, sv::TimePoint target) {
        const sv::VideoRequest request{std::size_t{0}, tick, t0_, target, sv::Nanoseconds(kPeriodNs),
                                       pool_, clock_, stop_};
        return grabber_->read(request);
    }
    sv::ReadVideo read_now() { return read_at(next_tick_++, clock_.now()); }

    // Returns the decoded barcode of a delivered frame (fails the test otherwise).
    std::optional<sv_it::BarcodePayload> frame_barcode(const sv::ReadVideo& result) {
        if (!std::holds_alternative<sv::PreparedFrame>(result)) {
            ADD_FAILURE() << "expected a frame, got variant index " << result.index();
            return std::nullopt;
        }
        const auto& frame = std::get<sv::PreparedFrame>(result);
        if (!frame.lease) {
            ADD_FAILURE() << "frame without pixels";
            return std::nullopt;
        }
        const auto decoded = sv_it::decode_barcode(frame.lease->data(), static_cast<std::size_t>(video_.width),
                                                   video_.width, video_.height);
        EXPECT_EQ(decoded.status, sv_it::BarcodeStatus::Ok) << sv_it::to_string(decoded.status);
        return decoded.payload;
    }

    sv::VideoConfig video_{video_config(320, 240)};
    sv::SystemClock clock_;
    sv::StopState stop_;
    sv::BufferPool pool_{8, sv_it::i420_size(320, 240)};
    sv::TimePoint t0_{};
    std::uint64_t next_tick_{0};
    ScriptedLiveSource* live_{nullptr};
    std::unique_ptr<sv::LatestFrameGrabber> grabber_;
};

TEST_F(LatestFrameGrabberIntegration, TraitsReportHostObservationWithoutExposureVerification) {
    SV_SPEC("REQ-3.1,REQ-3.2", "INV-4", "실시간 입력은 host_observation·노출 미검증으로 정직하게 보고",
            "블로킹 라이브 소스를 감싼 LatestFrameGrabber",
            "traits()를 조회",
            "sync_basis=host_observation, exposure_verified=false, live=true");
    const sv::SourceTraits traits = grabber_->traits();
    EXPECT_EQ(traits.sync_basis, sv::SyncBasis::HostObservation);
    EXPECT_FALSE(traits.exposure_verified);
    EXPECT_TRUE(traits.live);
    EXPECT_TRUE(traits.owns_pool);
    EXPECT_FALSE(sv::SourceTraits{}.owns_pool);
}

TEST_F(LatestFrameGrabberIntegration, EmptySlotYieldsMissing) {
    SV_SPEC("REQ-3.1,REQ-3.2", "", "최신 프레임 슬롯이 비어 있으면 Missing",
            "아직 프레임을 게시하지 않은 라이브 소스",
            "목표 시각에 read() 호출",
            "대기 없이 Missing을 반환");
    const sv::ReadVideo result = read_now();
    EXPECT_TRUE(std::holds_alternative<sv::Missing>(result)) << "variant index " << result.index();
}

TEST_F(LatestFrameGrabberIntegration, DeliversLatestFrameOnceAndNeverRepeatsIt) {
    SV_SPEC("REQ-3.1,REQ-3.2", "", "최신 프레임은 한 번만 전달되고 반복되지 않음",
            "바코드 seq=7 프레임 하나를 게시한 라이브 소스",
            "read()를 연속 두 번 호출",
            "첫 호출은 seq=7 프레임과 host arrival 시각을, 두 번째 호출은 Missing을 반환");
    (void)read_now();  // starts a lazily started grabber; nothing posted yet
    live_->post(7);
    ASSERT_TRUE(live_->wait_delivered(1));
    {
        const sv::ReadVideo first = read_now();
        const auto barcode = frame_barcode(first);
        ASSERT_TRUE(barcode.has_value());
        EXPECT_EQ(barcode->seq, 7U);
        const auto& info = std::get<sv::PreparedFrame>(first).info;
        EXPECT_TRUE(info.arrival_ns.has_value()) << "live frames carry the host arrival time";
    }
    const sv::ReadVideo second = read_now();
    EXPECT_TRUE(std::holds_alternative<sv::Missing>(second)) << "a consumed frame must never be served again";
}

TEST_F(LatestFrameGrabberIntegration, OverwritesUnconsumedFramesAndServesTheNewest) {
    SV_SPEC("REQ-3.1,REQ-3.2", "", "소비되지 않은 프레임은 덮어쓰고 최신 프레임을 제공",
            "소비 없이 프레임 1, 2, 3을 연속 게시한 라이브 소스",
            "overwritten() 카운터를 확인하고 read() 호출",
            "overwritten이 2 증가하고 seq=3 프레임이 전달됨");
    (void)read_now();
    const std::uint64_t before = grabber_->overwritten();
    live_->post(1);
    live_->post(2);
    live_->post(3);
    ASSERT_TRUE(live_->wait_delivered(3));
    EXPECT_EQ(grabber_->overwritten() - before, 2U) << "frames 1 and 2 were replaced before consumption";
    const sv::ReadVideo result = read_now();
    const auto barcode = frame_barcode(result);
    ASSERT_TRUE(barcode.has_value());
    EXPECT_EQ(barcode->seq, 3U);
}

TEST_F(LatestFrameGrabberIntegration, ExpiresFramesOlderThanTwoPeriods) {
    SV_SPEC("REQ-3.1,REQ-3.2", "INV-4", "두 주기보다 오래된 라이브 프레임은 만료",
            "게시 후 3 주기(120 ms) 동안 소비되지 않은 프레임",
            "read() 호출 후 새 프레임을 게시하고 다시 read() 호출",
            "오래된 프레임은 Missing으로 거부되고 새 프레임(seq=6)은 정상 전달");
    (void)read_now();
    live_->post(5);
    ASSERT_TRUE(live_->wait_delivered(1));
    std::this_thread::sleep_for(std::chrono::nanoseconds(3 * kPeriodNs));  // age > 2 periods
    const sv::ReadVideo stale = read_now();
    EXPECT_TRUE(std::holds_alternative<sv::Missing>(stale)) << "stale frame must expire";

    live_->post(6);
    ASSERT_TRUE(live_->wait_delivered(2));
    const sv::ReadVideo fresh = read_now();
    const auto barcode = frame_barcode(fresh);
    ASSERT_TRUE(barcode.has_value());
    EXPECT_EQ(barcode->seq, 6U);
}

TEST_F(LatestFrameGrabberIntegration, StopReleasesBlockedReaderAndGrabberPromptly) {
    SV_SPEC("REQ-3.1,REQ-3.2", "INV-6", "정지 요청이 대기 중인 reader와 grabber를 즉시 해제",
            "10 s 뒤 목표를 기다리는 reader와 라이브 소스 안에서 블로킹된 grabber 스레드",
            "StopState::request_stop() 후 grabber를 정지·파괴",
            "reader가 2 s 안에 프레임 없이 반환되고 grabber 종료도 2 s 안에 끝나 교착이 없음");
    (void)read_now();
    // A consumer waiting for a far target is released by its stop state.
    auto pending = std::async(std::launch::async, [this] { return read_at(1000, clock_.now() + 10s); });
    std::this_thread::sleep_for(50ms);
    stop_.request_stop();
    ASSERT_EQ(pending.wait_for(2s), std::future_status::ready) << "read() ignored the stop request";
    const sv::ReadVideo released = pending.get();
    EXPECT_FALSE(std::holds_alternative<sv::PreparedFrame>(released));

    // The background grabber is blocked inside the live source; stopping and
    // destroying it must not hang.
    const auto start = std::chrono::steady_clock::now();
    grabber_->request_stop();
    grabber_.reset();
    const auto shutdown = std::chrono::steady_clock::now() - start;
    SV_METRIC("grabber_shutdown_ms", std::chrono::duration<double, std::milli>(shutdown).count());
    EXPECT_LT(shutdown, 2s) << "grabber shutdown blocked";
}

// ============================================================ file source

class FileSourceIntegration : public ::testing::Test {
protected:
    void SetUp() override {
        video_path_ = tmp_.path() / "barcodes.avi";
        if (!sv_it::write_barcode_video(video_path_, 320, 240, kFrames, 25.0)) {
            GTEST_SKIP() << "no OpenCV MJPG writer backend available";
        }
    }

    // Reads ticks [0, count) with targets in the future so preparation is on time.
    std::vector<sv::ReadVideo> read_ticks(sv::IVideoSource& source, std::uint64_t count) {
        std::vector<sv::ReadVideo> results;
        const sv::TimePoint t0 = clock_.now() + 300ms;
        for (std::uint64_t tick = 0; tick < count; ++tick) {
            const sv::VideoRequest request{std::size_t{0}, tick, t0,
                                           t0 + sv::Nanoseconds(static_cast<std::int64_t>(tick) * kPeriodNs),
                                           sv::Nanoseconds(kPeriodNs), pool_, clock_, stop_};
            results.push_back(source.read(request));
            if (std::holds_alternative<sv::Eof>(results.back())) break;
        }
        return results;
    }

    static constexpr int kFrames = 10;
    sv_it::TempDir tmp_{"file_source"};
    fs::path video_path_;
    sv::VideoConfig video_{video_config(320, 240)};
    sv::SystemClock clock_;
    sv::StopState stop_;
    // read_ticks() keeps every result (and its lease) alive, so the pool must
    // hold more slots than the longest read sequence (25 ticks).
    sv::BufferPool pool_{32, sv_it::i420_size(320, 240)};
};

TEST_F(FileSourceIntegration, LoopIncrementsEpochResetsSeqAndKeepsOriginalBarcode) {
    SV_SPEC("REQ-3.1", "", "파일 소스 반복 재생: epoch 증가, seq 초기화, 원본 바코드 유지",
            "바코드가 그려진 10프레임 MJPG AVI와 loop=true 파일 소스",
            "미래 목표 시각으로 25 tick을 읽음",
            "source_epoch=tick/10, source_seq=tick%10이고 ready_ns만 찍히며 publish_ns는 비어 있고 원본 바코드(epoch 0)가 유지");
    std::unique_ptr<sv::IVideoSource> source;
    ASSERT_NO_THROW(source = sv::make_file_source(video_, sv::FileSourceConfig{video_path_, true, false}));
    ASSERT_TRUE(source);
    const sv::SourceTraits traits = source->traits();
    EXPECT_EQ(traits.sync_basis, sv::SyncBasis::Simulation);
    EXPECT_FALSE(traits.live);

    const auto results = read_ticks(*source, 25);
    ASSERT_EQ(results.size(), 25U);
    for (std::size_t tick = 0; tick < results.size(); ++tick) {
        SCOPED_TRACE("tick " + std::to_string(tick));
        ASSERT_TRUE(std::holds_alternative<sv::PreparedFrame>(results[tick])) << "index " << results[tick].index();
        const auto& frame = std::get<sv::PreparedFrame>(results[tick]);
        EXPECT_EQ(frame.info.source_epoch, tick / kFrames) << "loop must increment source_epoch";
        EXPECT_EQ(frame.info.source_seq, tick % kFrames) << "loop must reset source_seq";
        EXPECT_TRUE(frame.info.ready_ns.has_value());
        EXPECT_FALSE(frame.info.publish_ns.has_value()) << "the session stamps publish_ns";
        ASSERT_TRUE(frame.lease);
        const auto decoded = sv_it::decode_barcode(frame.lease->data(), 320, 320, 240);
        ASSERT_EQ(decoded.status, sv_it::BarcodeStatus::Ok) << sv_it::to_string(decoded.status);
        EXPECT_EQ(decoded.payload, (sv_it::BarcodePayload{0, static_cast<std::uint32_t>(tick % kFrames), 0}))
            << "file pixels keep the original barcode (epoch 0)";
    }
}

TEST_F(FileSourceIntegration, WithoutLoopEndsWithEof) {
    SV_SPEC("REQ-3.1", "", "반복 없는 파일 소스는 마지막 프레임 뒤 EOF",
            "10프레임 MJPG AVI와 loop=false 파일 소스",
            "최대 20 tick을 읽음",
            "정확히 10프레임 뒤 Eof를 반환");
    std::unique_ptr<sv::IVideoSource> source;
    ASSERT_NO_THROW(source = sv::make_file_source(video_, sv::FileSourceConfig{video_path_, false, false}));
    const auto results = read_ticks(*source, 20);
    std::size_t frames = 0;
    for (const auto& result : results) {
        if (std::holds_alternative<sv::PreparedFrame>(result)) ++frames;
    }
    EXPECT_EQ(frames, static_cast<std::size_t>(kFrames));
    ASSERT_FALSE(results.empty());
    EXPECT_TRUE(std::holds_alternative<sv::Eof>(results.back()));
}

TEST_F(FileSourceIntegration, LoopRewindPreservesFrameZeroPixelsAcrossEpochs) {
    SV_SPEC("REQ-3.1", "INV-6", "파일 소스 반복 되감기가 전 에포크에서 프레임 0 픽셀을 보존하고 재오픈 지연을 피함",
            "바코드가 그려진 10프레임 MJPG AVI와 loop=true 파일 소스",
            "6회전(60 tick) 동안 슬롯을 즉시 반납하며 연속 읽고 경계 읽기 지연과 프레임 0 바이트를 비교",
            "모든 에포크에서 프레임 0 픽셀과 바코드가 동일하며 source_epoch·source_seq가 정확히 갱신됨");
    std::unique_ptr<sv::IVideoSource> source;
    ASSERT_NO_THROW(source = sv::make_file_source(video_, sv::FileSourceConfig{video_path_, true, false}));
    ASSERT_TRUE(source);

    constexpr std::uint64_t kTotalTicks = 60;
    const sv::TimePoint t0 = clock_.now() + 2s;
    std::vector<std::uint8_t> frame0_bytes;
    double max_wrap_ms = 0.0;
    for (std::uint64_t tick = 0; tick < kTotalTicks; ++tick) {
        const auto start = std::chrono::steady_clock::now();
        const sv::VideoRequest request{std::size_t{0}, tick, t0,
                                       t0 + sv::Nanoseconds(static_cast<std::int64_t>(tick) * kPeriodNs),
                                       sv::Nanoseconds(kPeriodNs), pool_, clock_, stop_};
        sv::ReadVideo res = source->read(request);
        const double elapsed_ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (tick > 0 && tick % kFrames == 0) {
            max_wrap_ms = std::max(max_wrap_ms, elapsed_ms);
        }
        ASSERT_TRUE(std::holds_alternative<sv::PreparedFrame>(res)) << "tick " << tick;
        const auto& frame = std::get<sv::PreparedFrame>(res);
        EXPECT_EQ(frame.info.source_epoch, tick / kFrames);
        EXPECT_EQ(frame.info.source_seq, tick % kFrames);
        ASSERT_TRUE(frame.lease);
        const auto decoded = sv_it::decode_barcode(frame.lease->data(), 320, 320, 240);
        ASSERT_EQ(decoded.status, sv_it::BarcodeStatus::Ok) << sv_it::to_string(decoded.status);
        EXPECT_EQ(decoded.payload, (sv_it::BarcodePayload{0, static_cast<std::uint32_t>(tick % kFrames), 0}));
        if (tick % kFrames == 0) {
            std::vector<std::uint8_t> current(frame.lease->data(), frame.lease->data() + frame.lease->size());
            if (frame0_bytes.empty()) {
                frame0_bytes = std::move(current);
            } else {
                EXPECT_EQ(current, frame0_bytes) << "epoch " << (tick / kFrames) << " frame 0 differed";
            }
        }
    }
    SV_METRIC("epochs_verified", kTotalTicks / kFrames);
    SV_METRIC("max_wrap_ms", max_wrap_ms);
    EXPECT_EQ(pool_.available(), pool_.capacity());
}

// ============================================================ media session

TEST(MediaSessionE2E, PreserveCommitsDecodableSurvivorsAndStrictDropsAll) {
    SV_SPEC("REQ-3.2,REQ-3.3", "INV-1,INV-2,INV-5", "One channel drops out and recovers",
            "Four synthetic channels with channel 1 missing for the first segment and the next tick",
            "Record two segments with strict and preserve policies",
            "Preserve writes all surviving tracks and each file decodes independently");
    for (const auto policy : {sv::DropPolicy::StrictAllChannels, sv::DropPolicy::PreserveAvailable}) {
        const bool preserve = policy == sv::DropPolicy::PreserveAvailable;
        SCOPED_TRACE(preserve);
        sv_it::TempDir tmp("dropout");
        sv::Config config;
        config.video = video_config(320, 240);
        config.out = tmp.path();
        config.max_sets = 8;
        config.queue_depth = 8;
        config.segment_ns = 4 * kPeriodNs;
        config.drop_policy = policy;
        config.queue_mode = sv::QueueMode::LockFreeSpsc;
        config.sources.assign(4, sv::SyntheticSourceConfig{});
        std::get<sv::SyntheticSourceConfig>(config.sources[1]).missing_ticks = {0, 1, 2, 3, 4};
        sv::SessionResources resources;
        for (const auto& source : config.sources) {
            resources.sources.push_back(std::make_unique<sv::SyntheticVideoSource>(
                config.video, std::get<sv::SyntheticSourceConfig>(source)));
            resources.encoders.push_back(sv::make_x264_encoder(config.video));
        }
        resources.sensor = std::make_unique<sv::SimulatedSensorSource>(42);
        sv::test::FakeClock clock(sv::test::WaitMode::AutoAdvance);
        sv::StatusBoard board;
        sv::Session session(config, "dropout", std::move(resources), clock, board);
        session.start();
        session.join();
        const auto status = board.snapshot();
        EXPECT_EQ(status.sync_status.written_sets, preserve ? 8U : 3U);
        EXPECT_EQ(status.sync_status.dropped.missing, preserve ? 0U : 5U);
        EXPECT_EQ(sv::SegmentWriter::count_incomplete(config.out), 0U);
        const auto segments = sv_it::committed_segments(config.out / "run_dropout");
        ASSERT_EQ(segments.size(), 2U);
        for (const auto& segment : segments) {
            const auto sets = sv_it::read_csv(segment.path / "sets.csv");
            ASSERT_EQ(sets.rows.size(), 4U);
            for (std::size_t i = 0; i < 4; ++i) {
                const bool missing = segment.id == 0 || i == 0;
                EXPECT_EQ(sets.cell(i, "missing_mask"), missing ? "2" : "0");
                EXPECT_EQ(sets.cell(i, "verdict"), missing && !preserve ? "dropped" : "accepted");
            }
            for (std::size_t ch = 0; ch < 4; ++ch) {
                const auto path = segment.path / ("channel_" + std::to_string(ch) + ".h264");
                const auto expected = preserve && ch != 1 ? 4 : (segment.id == 0 ? 0 : 3);
                if (!expected) {
                    EXPECT_FALSE(fs::exists(path));
                    continue;
                }
                EXPECT_EQ(sv_it::idr_prefix_error(sv_it::read_bytes(path)), "");
                cv::VideoCapture decoder(path.string(), cv::CAP_FFMPEG);
                ASSERT_TRUE(decoder.isOpened());
                cv::Mat pixels;
                int count = 0;
                while (decoder.read(pixels)) ++count;
                EXPECT_EQ(count, expected);
            }
        }
        EXPECT_DOUBLE_EQ(status.channel_status[1].written_fps, 3.0 / 0.32);
        EXPECT_DOUBLE_EQ(status.channel_status[2].written_fps, (preserve ? 8.0 : 3.0) / 0.32);
    }
}

// Three file channels + CSV sensor + real x264 + SegmentWriter, D = 1 s. The
// shortest EOF (30 frames = 1.2 s) ends the session: segment 0 holds ticks
// 0..24 and the short final segment 1 is still committed.
TEST(MediaSessionE2E, FileSourcesCsvSensorAndX264CommitDecodableSegments) {
    SV_SPEC("REQ-3.1,REQ-3.2,REQ-3.3,REQ-3.7", "INV-1,INV-2,INV-3,INV-5",
            "파일 3채널 + CSV 센서 + x264 + SegmentWriter 종단 세션",
            "30프레임 AVI 3채널, 10 Hz CSV 센서, 실제 x264, D=1 s",
            "가장 짧은 EOF로 세션이 스스로 끝날 때까지 실행하고 커밋된 run을 재검사",
            "2개 구간이 커밋되고(.part 0) 각 .h264가 SPS/PPS+IDR로 시작하며 프레임 열이 tick과 일치, "
            "센서 행이 기록되고 StatusBoard 회계·saved_files가 디스크와 일치");
    sv_it::TempDir tmp("media_session");
    const fs::path video_path = tmp.path() / "input.avi";
    if (!sv_it::write_barcode_video(video_path, 320, 240, 30, 25.0)) {
        GTEST_SKIP() << "no OpenCV MJPG writer backend available";
    }
    const fs::path csv_path = tmp.path() / "sensors.csv";
    std::string csv = "sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid\n";
    for (int i = 0; i < 30; ++i) {
        csv += std::to_string(i) + "," + std::to_string(static_cast<std::int64_t>(i) * 100'000'000) + ",21." +
               std::to_string(i % 10) + ",45.0,9.81,1\n";
    }
    sv_it::write_text(csv_path, csv);

    sv::Config config;
    config.collector_id = "sv-it";
    config.video = video_config(320, 240);
    config.sources.assign(3, sv::FileSourceConfig{video_path, false, false});
    config.sensor = sv::CsvSensorConfig{csv_path};
    config.out = tmp.path() / "out";
    config.segment_ns = 1'000'000'000;
    config.min_free_bytes = 1024ULL * 1024ULL;
    config.codec = sv::Codec::X264;
    config.network.enabled = false;
    ASSERT_NO_THROW(sv::validate_config(config));

    sv::SessionResources resources;
    for (std::size_t ch = 0; ch < 3; ++ch) {
        std::unique_ptr<sv::IVideoSource> source;
        ASSERT_NO_THROW(source = sv::make_file_source(config.video, sv::FileSourceConfig{video_path, false, false}));
        resources.sources.push_back(std::move(source));
        std::unique_ptr<sv::IEncoder> encoder;
        ASSERT_NO_THROW(encoder = sv::make_x264_encoder(config.video));
        resources.encoders.push_back(std::move(encoder));
    }
    resources.sensor = std::make_unique<sv::CsvSensorSource>(csv_path);

    sv::SystemClock clock;
    sv::StatusBoard board;
    const std::string run_id = "itmedia";
    {
        sv::Session session(config, run_id, std::move(resources), clock, board);
        bool finished = false;
        ASSERT_NO_THROW(finished = sv_it::run_until_finished(session, std::chrono::milliseconds(60'000)));
        ASSERT_TRUE(finished) << "EOF must end the session";
    }

    EXPECT_EQ(sv::SegmentWriter::count_incomplete(config.out), 0U);
    sv_it::InspectOptions options;
    options.channels = 3;
    options.segment_ns = 1'000'000'000;
    sv_it::RunReport run;
    ASSERT_NO_FATAL_FAILURE(sv_it::inspect_run(config.out / ("run_" + run_id), options, run));
    EXPECT_EQ(run.segments.size(), 2U);
    const auto sets = run.all_sets();
    ASSERT_GE(sets.size(), 30U);
    EXPECT_LE(sets.size(), 31U);
    for (std::size_t i = 0; i < sets.size(); ++i) EXPECT_EQ(sets[i].set_id, static_cast<std::uint64_t>(i));
    EXPECT_FALSE(run.accepted_ids().empty());
    std::size_t sensor_rows = 0;
    for (const auto& segment : run.segments) {
        sensor_rows += segment.sensors.size();
        for (std::size_t ch = 0; ch < 3; ++ch) {
            for (const auto& row : segment.frames[ch]) {
                EXPECT_EQ(row.source_epoch, 0U);
                EXPECT_EQ(row.source_seq, row.set_id) << "one file frame per tick";
            }
        }
    }
    EXPECT_GE(sensor_rows, 1U);

    const sv::StatusSnapshot status = board.snapshot();
    SV_METRIC("segments", run.segments.size());
    SV_METRIC("expected_sets", status.sync_status.expected_sets);
    SV_METRIC("accepted_sets", status.sync_status.accepted_sets);
    SV_METRIC("sensor_rows", sensor_rows);
    SV_METRIC("max_offset_ms", status.sync_status.max_offset_ms);
    sv_it::expect_board_matches_run(status, run, config.out, run_id);
    EXPECT_EQ(status.sync_status.sync_basis, sv::SyncBasis::Simulation);
}

}  // namespace
