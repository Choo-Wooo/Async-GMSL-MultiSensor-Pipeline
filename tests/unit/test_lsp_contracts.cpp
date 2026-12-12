// Liskov substitution contracts for the input abstractions (REQ-3.1).
//
// Every IVideoSource and ISensorSource implementation that sv_core ships or the test suite
// substitutes for one runs the same typed suite. A new implementation only needs a Maker
// entry in the type list to inherit the whole contract.

#include "sv/buffer_pool.hpp"
#include "sv/config.hpp"
#include "sv/frame.hpp"
#include "sv/interfaces.hpp"
#include "sv/sensor_sources.hpp"
#include "sv/synthetic_source.hpp"
#include "sv/tick_schedule.hpp"
#include "sv/time.hpp"

#include "fake_clock.hpp"
#include "fake_sources.hpp"
#include "spec_doc.hpp"
#include "test_support.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace fs = std::filesystem;

namespace {

constexpr int kWidth = 64;
constexpr int kHeight = 48;
constexpr std::uint32_t kFpsNum = 25;
constexpr std::size_t kChannel = 2;
// Real-time guard against a hung read. Passing runs never come close.
constexpr std::chrono::seconds kHangGuard{10};

[[nodiscard]] sv::VideoConfig video_config() {
    sv::VideoConfig video;
    video.width = kWidth;
    video.height = kHeight;
    video.fps_num = kFpsNum;
    video.fps_den = 1;
    return video;
}

[[nodiscard]] constexpr std::size_t i420_bytes() {
    return static_cast<std::size_t>(kWidth) * static_cast<std::size_t>(kHeight) * 3U / 2U;
}

[[nodiscard]] bool known_basis(sv::SyncBasis basis) {
    switch (basis) {
    case sv::SyncBasis::Simulation:
    case sv::SyncBasis::HostObservation:
    case sv::SyncBasis::SourceClock:
    case sv::SyncBasis::Hardware: return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------
// Video makers
// ---------------------------------------------------------------------------------------

struct FakeVideoMaker {
    static constexpr const char* kName = "FakeVideoSource";
    [[nodiscard]] static std::unique_ptr<sv::IVideoSource> make() {
        sv::test::FakeVideoScript script;
        script.traits.sync_basis = sv::SyncBasis::Simulation;
        script.traits.width = kWidth;
        script.traits.height = kHeight;
        script.traits.fps = static_cast<double>(kFpsNum);
        return std::make_unique<sv::test::FakeVideoSource>(std::move(script));
    }
};

struct SyntheticVideoMaker {
    static constexpr const char* kName = "SyntheticVideoSource";
    [[nodiscard]] static std::unique_ptr<sv::IVideoSource> make() {
        return std::make_unique<sv::SyntheticVideoSource>(video_config());
    }
};

struct MakerNames {
    template<class Maker>
    static std::string GetName(int) {
        return Maker::kName;
    }
};

template<class Maker>
class VideoSourceContract : public ::testing::Test {
protected:
    [[nodiscard]] sv::VideoRequest request(std::uint64_t tick, sv::BufferPool& pool) {
        return sv::VideoRequest{kChannel, tick, t0_, schedule_.target(t0_, tick),
                                period_, pool, clock_, stop_};
    }

    // The clock stays one second before T0, so every target lies in the future and a
    // prepared frame is never late.
    sv::test::FakeClock clock_{sv::test::WaitMode::Manual};
    const sv::TimePoint t0_{clock_.start() + std::chrono::seconds(1)};
    const sv::TickSchedule schedule_{kFpsNum};
    const sv::Nanoseconds period_{schedule_.period_ns()};
    sv::StopState stop_{};
    sv::BufferPool pool_{4, i420_bytes()};
    std::unique_ptr<sv::IVideoSource> source_{Maker::make()};
};

using VideoMakers = ::testing::Types<FakeVideoMaker, SyntheticVideoMaker>;
TYPED_TEST_SUITE(VideoSourceContract, VideoMakers, MakerNames);

TYPED_TEST(VideoSourceContract, TraitsAreValidAndStable) {
    SV_SPEC("REQ-3.1", "", "영상 소스 traits() 유효성",
            "64x48 25fps로 구성한 IVideoSource 구현체",
            "traits()를 두 번 조회",
            "양수·유한 fps, 정의된 SyncBasis, 양수 해상도이며 두 조회 결과가 동일");
    ASSERT_TRUE(this->source_);
    const sv::SourceTraits first = this->source_->traits();
    const sv::SourceTraits second = this->source_->traits();

    EXPECT_GT(first.fps, 0.0);
    EXPECT_TRUE(std::isfinite(first.fps));
    EXPECT_TRUE(known_basis(first.sync_basis)) << static_cast<int>(first.sync_basis);
    EXPECT_GT(first.width, 0);
    EXPECT_GT(first.height, 0);
    if (first.sync_basis == sv::SyncBasis::HostObservation) {
        EXPECT_FALSE(first.exposure_verified) << "host observation cannot verify exposure";
    }

    EXPECT_EQ(second.sync_basis, first.sync_basis);
    EXPECT_EQ(second.live, first.live);
    EXPECT_EQ(second.width, first.width);
    EXPECT_EQ(second.height, first.height);
    EXPECT_DOUBLE_EQ(second.fps, first.fps);
    EXPECT_EQ(second.clock_domain, first.clock_domain);
    EXPECT_EQ(second.reference_event, first.reference_event);
    SV_METRIC("fps", first.fps);
}

TYPED_TEST(VideoSourceContract, SuccessfulReadYieldsFullI420FrameForTheRequestedTick) {
    SV_SPEC("REQ-3.1", "INV-1", "read() 성공 시 요청 tick의 완전한 I420 프레임 반환",
            "I420 크기(width*height*3/2) 슬롯 4개 BufferPool",
            "tick 0~3을 차례로 read()",
            "PreparedFrame의 lease 크기가 I420 크기와 일치하고 channel·set_id가 요청과 같으며 "
            "publish_ns는 비어 있고 프레임 해제 시 슬롯이 풀로 반환");
    for (std::uint64_t tick = 0; tick < 4; ++tick) {
        const sv::VideoRequest req = this->request(tick, this->pool_);
        sv::ReadVideo result = this->source_->read(req);
        auto* frame = std::get_if<sv::PreparedFrame>(&result);
        ASSERT_NE(frame, nullptr) << "tick " << tick << " variant index " << result.index();
        ASSERT_TRUE(frame->lease);
        EXPECT_EQ(frame->lease->size(), i420_bytes()) << "tick " << tick;
        EXPECT_NE(frame->lease->data(), nullptr);
        EXPECT_EQ(frame->info.channel, kChannel);
        EXPECT_EQ(frame->info.set_id, tick) << "a read must serve exactly the requested tick";
        EXPECT_FALSE(frame->info.publish_ns.has_value()) << "publish_ns belongs to Session";
        EXPECT_EQ(this->pool_.available(), this->pool_.capacity() - 1U);
    }
    EXPECT_EQ(this->pool_.available(), this->pool_.capacity()) << "frames must return their slot";
    SV_METRIC("i420_bytes", i420_bytes());
}

TYPED_TEST(VideoSourceContract, RequestStopIsIdempotentAndReadNeverBlocks) {
    SV_SPEC("REQ-3.1,REQ-3.6", "INV-6", "request_stop() 이후 안전 종료·무블로킹",
            "정상 동작 중인 IVideoSource와 공유 StopState",
            "request_stop()을 두 번 호출하고 StopState를 취소한 뒤 별도 스레드에서 read()",
            "read()가 10초 가드 안에 반환하고 어떤 결과든 풀 슬롯을 누수하지 않으며 소멸도 안전");
    this->source_->request_stop();
    this->source_->request_stop();
    this->stop_.request_stop();

    const sv::VideoRequest req = this->request(1, this->pool_);
    auto pending = std::async(std::launch::async, [this, &req] { return this->source_->read(req); });
    ASSERT_EQ(pending.wait_for(kHangGuard), std::future_status::ready) << "read blocked after stop";
    {
        sv::ReadVideo result = pending.get();
        if (const auto* frame = std::get_if<sv::PreparedFrame>(&result)) {
            ASSERT_TRUE(frame->lease);
            EXPECT_EQ(frame->lease->size(), i420_bytes());
        }
    }
    EXPECT_EQ(this->pool_.available(), this->pool_.capacity());
    this->source_.reset();
    SUCCEED();
}

TYPED_TEST(VideoSourceContract, PoolExhaustionYieldsMissingWithoutBlocking) {
    SV_SPEC("REQ-3.1,REQ-3.6", "INV-6", "BufferPool 고갈 시 Missing 반환",
            "슬롯 1개 BufferPool의 유일한 슬롯을 테스트가 점유",
            "별도 스레드에서 read() 후 슬롯을 반환하고 다음 tick을 read()",
            "고갈 중에는 크래시·블로킹 없이 Missing, 반환 후에는 PreparedFrame");
    sv::BufferPool single(1, i420_bytes());
    sv::BufferLease held = single.try_acquire();
    ASSERT_TRUE(held);

    const sv::VideoRequest starved = this->request(5, single);
    auto pending =
        std::async(std::launch::async, [this, &starved] { return this->source_->read(starved); });
    ASSERT_EQ(pending.wait_for(kHangGuard), std::future_status::ready)
        << "read blocked on an exhausted pool";
    const sv::ReadVideo exhausted = pending.get();
    EXPECT_TRUE(std::holds_alternative<sv::Missing>(exhausted))
        << "variant index " << exhausted.index();
    EXPECT_EQ(single.available(), 0U);

    held.reset();
    const sv::VideoRequest next = this->request(6, single);
    const sv::ReadVideo recovered = this->source_->read(next);
    EXPECT_TRUE(std::holds_alternative<sv::PreparedFrame>(recovered))
        << "variant index " << recovered.index();
}

// ---------------------------------------------------------------------------------------
// Sensor makers
// ---------------------------------------------------------------------------------------

constexpr std::int64_t kSampleStepNs = 100'000'000;

struct FakeSensorMaker {
    static constexpr const char* kName = "FakeSensorSource";
    static constexpr std::size_t kFiniteSamples = 0; // unbounded stream
    [[nodiscard]] static std::unique_ptr<sv::ISensorSource> make(const fs::path&) {
        return std::make_unique<sv::test::FakeSensorSource>();
    }
};

struct CsvSensorMaker {
    static constexpr const char* kName = "CsvSensorSource";
    static constexpr std::size_t kFiniteSamples = 6;
    [[nodiscard]] static std::unique_ptr<sv::ISensorSource> make(const fs::path& dir) {
        const fs::path path = dir / "contract.csv";
        // Six valid rows. The NaN row parses as a number and must be skipped as not finite.
        sv::test::write_text(path,
                             "sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid\n"
                             "0,0,20.0,40.0,9.80,1\n"
                             "1,100000000,20.1,40.5,9.79,1\n"
                             "2,200000000,nan,41.0,9.78,1\n"
                             "3,200000000,20.2,41.0,9.78,1\n"
                             "4,300000000,20.3,41.5,9.77,0\n"
                             "5,400000000,20.4,42.0,9.76,1\n"
                             "6,500000000,20.5,42.5,9.75,1\n");
        return std::make_unique<sv::CsvSensorSource>(path);
    }
};

struct SimulatedSensorMaker {
    static constexpr const char* kName = "SimulatedSensorSource";
    static constexpr std::size_t kFiniteSamples = 0;
    [[nodiscard]] static std::unique_ptr<sv::ISensorSource> make(const fs::path&) {
        return std::make_unique<sv::SimulatedSensorSource>(42);
    }
};

template<class Maker>
class SensorSourceContract : public ::testing::Test {
protected:
    sv::test::TempDir tmp_{"lsp_sensor"};
    std::unique_ptr<sv::ISensorSource> source_{Maker::make(tmp_.path())};
};

using SensorMakers = ::testing::Types<FakeSensorMaker, CsvSensorMaker, SimulatedSensorMaker>;
TYPED_TEST_SUITE(SensorSourceContract, SensorMakers, MakerNames);

TYPED_TEST(SensorSourceContract, ValidSamplesAreFiniteAndTimeIsMonotone) {
    SV_SPEC("REQ-3.1", "", "센서 표본의 유한 수치와 단조 증가 시각",
            "ISensorSource 구현체(유한 CSV는 NaN 행 1개 포함)",
            "100ms 간격 목표 시각으로 최대 50회 read()",
            "SensorSample의 수치는 모두 유한하고 sample_ns는 음수가 아니며 감소하지 않음; "
            "유한 소스는 유효 행 수만큼만 표본을 낸 뒤 Eof");
    constexpr std::size_t kProbe = 50;
    std::optional<std::int64_t> previous;
    std::size_t samples = 0;
    bool reached_eof = false;
    for (std::uint64_t id = 0; id < kProbe && !reached_eof; ++id) {
        const sv::ReadSensor result =
            this->source_->read(id, static_cast<std::int64_t>(id) * kSampleStepNs);
        if (std::holds_alternative<sv::Eof>(result)) {
            reached_eof = true;
            break;
        }
        const auto* sample = std::get_if<sv::SensorSample>(&result);
        ASSERT_NE(sample, nullptr) << "unexpected SourceError at sample " << id;
        ++samples;
        EXPECT_GE(sample->sample_ns, 0) << "sample " << id;
        if (previous) {
            EXPECT_GE(sample->sample_ns, *previous) << "time went backwards at " << id;
        }
        previous = sample->sample_ns;
        if (sample->valid) {
            EXPECT_TRUE(std::isfinite(sample->temperature_c)) << "sample " << id;
            EXPECT_TRUE(std::isfinite(sample->humidity_pct)) << "sample " << id;
            EXPECT_TRUE(std::isfinite(sample->acceleration_m_s2)) << "sample " << id;
        }
    }
    if constexpr (TypeParam::kFiniteSamples > 0) {
        EXPECT_TRUE(reached_eof) << "a finite source must end with Eof";
        EXPECT_EQ(samples, TypeParam::kFiniteSamples);
    } else {
        EXPECT_FALSE(reached_eof) << "an unbounded source ended early";
        EXPECT_EQ(samples, kProbe);
    }
    SV_METRIC("samples_read", samples);
}

TYPED_TEST(SensorSourceContract, EndOfStreamIsStickyOrRepeatedReadsStayStable) {
    SV_SPEC("REQ-3.1,REQ-3.6", "", "센서 정상 Eof 또는 반복 읽기 안정성",
            "ISensorSource 구현체",
            "유한 소스는 Eof 이후 5회 추가 read(), 무한 소스는 1,000회 연속 read()",
            "유한 소스는 Eof가 유지되고, 무한 소스는 SourceError·Eof 없이 유한 표본만 반환");
    if constexpr (TypeParam::kFiniteSamples > 0) {
        std::uint64_t id = 0;
        bool reached_eof = false;
        for (; id < 1'000 && !reached_eof; ++id) {
            const sv::ReadSensor result = this->source_->read(id, 0);
            ASSERT_FALSE(std::holds_alternative<sv::SourceError>(result)) << "sample " << id;
            reached_eof = std::holds_alternative<sv::Eof>(result);
        }
        ASSERT_TRUE(reached_eof) << "finite source never reported Eof";
        for (int again = 0; again < 5; ++again, ++id) {
            EXPECT_TRUE(std::holds_alternative<sv::Eof>(this->source_->read(id, 0)))
                << "Eof must be sticky (repeat " << again << ")";
        }
    } else {
        constexpr std::uint64_t kReads = 1'000;
        for (std::uint64_t id = 0; id < kReads; ++id) {
            const sv::ReadSensor result =
                this->source_->read(id, static_cast<std::int64_t>(id) * kSampleStepNs);
            const auto* sample = std::get_if<sv::SensorSample>(&result);
            ASSERT_NE(sample, nullptr) << "unbounded source stopped at " << id;
            ASSERT_TRUE(std::isfinite(sample->temperature_c) && std::isfinite(sample->humidity_pct) &&
                        std::isfinite(sample->acceleration_m_s2))
                << "sample " << id;
        }
        SV_METRIC("stable_reads", kReads);
    }
}

} // namespace
