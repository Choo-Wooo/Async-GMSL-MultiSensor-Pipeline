#include "sv/segment_clock.hpp"
#include "sv/tick_schedule.hpp"
#include "sv/time.hpp"

#include "fake_clock.hpp"
#include "spec_doc.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <exception>
#include <limits>
#include <thread>

namespace {

constexpr std::int64_t kSecond = 1'000'000'000;

// "Excluded" has no in-band value in a uint64 return. Accept a throw or an explicit
// UINT64_MAX sentinel. Anything else silently maps a pre-T0 sample into a segment.
bool excluded_from_segments(const sv::SegmentClock& clock, std::int64_t relative_ns) {
    try {
        return clock.segment_for_ns(relative_ns) == std::numeric_limits<std::uint64_t>::max();
    } catch (const std::exception&) {
        return true;
    }
}

bool sensor_excluded(const sv::SegmentClock& clock, sv::TimePoint sample) {
    try {
        return clock.sensor_segment(sample) == std::numeric_limits<std::uint64_t>::max();
    } catch (const std::exception&) {
        return true;
    }
}

} // namespace

TEST(TickSchedule, IntegerRatesAreExact) {
    SV_SPEC("REQ-3.2", "", "정수 fps 틱 목표 시각 정확성",
            "25/1, 30/1 fps TickSchedule",
            "target_ns(tick)과 period_ns() 계산",
            "40,000,000ns·33,333,333ns 등 바닥값과 정확히 일치");
    const sv::TickSchedule fps25(25);
    EXPECT_EQ(fps25.target_ns(0), 0);
    EXPECT_EQ(fps25.target_ns(1), 40'000'000);
    EXPECT_EQ(fps25.period_ns(), 40'000'000);
    EXPECT_EQ(fps25.target_ns(25), kSecond);
    EXPECT_EQ(fps25.target_ns(4'500), 180 * kSecond);

    const sv::TickSchedule fps30(30, 1);
    EXPECT_EQ(fps30.target_ns(1), 33'333'333);
    EXPECT_EQ(fps30.target_ns(2), 66'666'666);
    EXPECT_EQ(fps30.target_ns(3), 100'000'000);
}

TEST(TickSchedule, NtscRateFloorsWithoutDrift) {
    SV_SPEC("REQ-3.2", "", "29.97fps 누적 드리프트 없음",
            "30000/1001 fps TickSchedule",
            "0~90,000 틱의 목표 시각을 순회",
            "틱 간격은 33,366,666 또는 33,366,667ns이고 30,000틱마다 정확히 1001s 전진");
    const sv::TickSchedule ntsc(30'000, 1'001);
    EXPECT_EQ(ntsc.target_ns(1), 33'366'666);
    EXPECT_EQ(ntsc.target_ns(2), 66'733'333);
    EXPECT_EQ(ntsc.target_ns(3), 100'100'000);
    EXPECT_EQ(ntsc.target_ns(30'000), 1'001 * kSecond);

    // Every 30000 ticks advance by exactly 1001 s: no accumulated rounding drift.
    std::int64_t previous = ntsc.target_ns(0);
    for (std::uint64_t tick = 1; tick <= 90'000; ++tick) {
        const std::int64_t current = ntsc.target_ns(tick);
        const std::int64_t step = current - previous;
        ASSERT_TRUE(step == 33'366'666 || step == 33'366'667) << "tick " << tick;
        if (tick >= 30'000) {
            ASSERT_EQ(current - ntsc.target_ns(tick - 30'000), 1'001 * kSecond) << "tick " << tick;
        }
        previous = current;
    }
}

TEST(TickSchedule, LargeTicksDoNotOverflowIntermediateProducts) {
    SV_SPEC("REQ-3.2", "", "대형 틱 중간 곱 오버플로 방지",
            "tick×den×1e9가 64비트를 넘는 틱 값",
            "target_ns(tick) 계산",
            "분해 연산 결과가 정확한 기대값과 일치");
    const sv::TickSchedule ntsc(30'000, 1'001);
    // tick * den * 1e9 = 9.009e22 overflows 64 bits; the decomposed result fits.
    const std::uint64_t k = 3'000'000;
    const std::uint64_t tick = 30'000 * k;
    const std::int64_t whole = static_cast<std::int64_t>(k) * 1'001 * kSecond; // 3.003e18
    EXPECT_EQ(ntsc.target_ns(tick), whole);
    EXPECT_EQ(ntsc.target_ns(tick + 1), whole + 33'366'666);
    EXPECT_EQ(ntsc.target_ns(tick + 3), whole + 100'100'000);

    const sv::TickSchedule fps25(25);
    const std::uint64_t big = 200'000'000'000ULL; // 8e18 ns, close to INT64_MAX
    EXPECT_EQ(fps25.target_ns(big), static_cast<std::int64_t>(big) * 40'000'000);
}

TEST(TickSchedule, TargetIsOffsetFromT0) {
    SV_SPEC("REQ-3.2", "", "목표 시각은 T0 기준 오프셋",
            "T0=100s, 25fps TickSchedule",
            "target(t0, tick) 계산",
            "t0 + tick×40ms와 일치");
    const sv::TickSchedule fps25(25);
    const sv::TimePoint t0 = sv::TimePoint{} + std::chrono::seconds(100);
    EXPECT_EQ(fps25.target(t0, 0), t0);
    EXPECT_EQ(fps25.target(t0, 3), t0 + sv::Nanoseconds(120'000'000));
}

TEST(SegmentClock, HalfOpenIntervalBoundaries) {
    SV_SPEC("REQ-3.3", "", "구간 반개구간 [kD,(k+1)D) 경계",
            "D=2s SegmentClock",
            "경계 ±1ns 상대 시각을 segment_for_ns로 매핑",
            "D-1ns→0, D→1, 2D-1ns→1, 2D→2");
    const std::int64_t d = 2 * kSecond;
    const sv::SegmentClock clock(d);
    EXPECT_EQ(clock.duration_ns(), d);
    EXPECT_EQ(clock.segment_for_ns(0), 0U);
    EXPECT_EQ(clock.segment_for_ns(d - 1), 0U);
    EXPECT_EQ(clock.segment_for_ns(d), 1U);
    EXPECT_EQ(clock.segment_for_ns(d + 1), 1U);
    EXPECT_EQ(clock.segment_for_ns(2 * d - 1), 1U);
    EXPECT_EQ(clock.segment_for_ns(2 * d), 2U);
}

TEST(SegmentClock, NegativeRelativeTimesAreExcluded) {
    SV_SPEC("REQ-3.3", "", "T0 이전 표본은 구간에서 제외",
            "D=2s SegmentClock",
            "-1ns, -2s 상대 시각을 매핑",
            "예외 또는 UINT64_MAX 표지로 어떤 구간에도 배정되지 않음");
    const sv::SegmentClock clock(2 * kSecond);
    // C++ division truncates toward zero, so a naive implementation maps -1 ns to segment 0.
    EXPECT_TRUE(excluded_from_segments(clock, -1));
    EXPECT_TRUE(excluded_from_segments(clock, -2 * kSecond));
}

TEST(SegmentClock, VideoSegmentsUseScheduledTargetForNtsc) {
    SV_SPEC("REQ-3.2,REQ-3.3", "", "영상 구간은 예정 target_ns 기준",
            "29.97fps·25fps TickSchedule과 180s·2s SegmentClock",
            "경계 직전·직후 tick의 video_segment 계산",
            "tick 5394→0, 5395→1(NTSC), 49→0, 50→1, 124→2(25fps)");
    const sv::TickSchedule ntsc(30'000, 1'001);
    const sv::SegmentClock clock(180 * kSecond);
    ASSERT_EQ(ntsc.target_ns(5'394), 179'979'800'000);
    ASSERT_EQ(ntsc.target_ns(5'395), 180'013'166'666);
    EXPECT_EQ(clock.video_segment(0, ntsc), 0U);
    EXPECT_EQ(clock.video_segment(5'394, ntsc), 0U);
    EXPECT_EQ(clock.video_segment(5'395, ntsc), 1U);

    const sv::TickSchedule fps25(25);
    const sv::SegmentClock two_seconds(2 * kSecond);
    EXPECT_EQ(two_seconds.video_segment(49, fps25), 0U);
    EXPECT_EQ(two_seconds.video_segment(50, fps25), 1U);
    EXPECT_EQ(two_seconds.video_segment(124, fps25), 2U);
}

TEST(SegmentClock, SensorSegmentsAreRelativeToT0) {
    SV_SPEC("REQ-3.3", "", "센서 구간은 T0 상대 표본 시각 기준",
            "T0=1000s, D=2s SegmentClock",
            "T0 전후 경계 시각의 sensor_segment 계산",
            "T0와 T0+D-1ns→0, T0+D→1, T0-1ns는 제외");
    const sv::TimePoint t0 = sv::TimePoint{} + std::chrono::seconds(1'000);
    const sv::Nanoseconds d(2 * kSecond);
    const sv::SegmentClock clock(t0, d);
    EXPECT_EQ(clock.sensor_segment(t0), 0U);
    EXPECT_EQ(clock.sensor_segment(t0 + d - sv::Nanoseconds(1)), 0U);
    EXPECT_EQ(clock.sensor_segment(t0 + d), 1U);
    EXPECT_EQ(clock.sensor_segment(t0 + d + sv::Nanoseconds(1)), 1U);
    EXPECT_TRUE(sensor_excluded(clock, t0 - sv::Nanoseconds(1)));
}

TEST(SegmentClock, VideoAndSensorShareOneBoundaryFunction) {
    SV_SPEC("REQ-3.2,REQ-3.3", "", "영상·센서 구간 경계 함수 공유",
            "T0=7s, D=10s, 29.97fps",
            "0~2000 tick의 video_segment와 해당 target 시각의 sensor_segment 비교",
            "모든 tick에서 두 구간 번호가 동일");
    const sv::TimePoint t0 = sv::TimePoint{} + std::chrono::seconds(7);
    const sv::TickSchedule ntsc(30'000, 1'001);
    const sv::SegmentClock clock(t0, sv::Nanoseconds(10 * kSecond));
    for (std::uint64_t tick = 0; tick < 2'000; tick += 7) {
        const sv::TimePoint target = ntsc.target(t0, tick);
        ASSERT_EQ(clock.video_segment(tick, ntsc), clock.sensor_segment(target)) << tick;
    }
}

TEST(RelativeNs, SignedDifference) {
    SV_SPEC("REQ-3.2", "", "relative_ns 부호 있는 차이",
            "원점 T=5s",
            "원점 ±3ns 시각의 relative_ns 계산",
            "+3과 -3 반환");
    const sv::TimePoint origin = sv::TimePoint{} + std::chrono::seconds(5);
    EXPECT_EQ(sv::relative_ns(origin + sv::Nanoseconds(3), origin), 3);
    EXPECT_EQ(sv::relative_ns(origin - sv::Nanoseconds(3), origin), -3);
}

TEST(FakeClock, ManualModeBlocksUntilAdvanced) {
    SV_SPEC("REQ-3.7", "", "수동 FakeClock은 전진 전까지 대기",
            "Manual 모드 FakeClock과 40ms 마감 대기 스레드",
            "39ms 전진 후 1ms 추가 전진",
            "39ms에서는 계속 대기, 40ms 도달 시 true로 깨어나고 now가 마감과 같음");
    sv::test::FakeClock clock(sv::test::WaitMode::Manual);
    sv::StopState stop;
    const sv::TimePoint deadline = clock.at(std::chrono::milliseconds(40));
    bool reached = false;
    std::thread waiter([&] { reached = clock.wait_until(deadline, stop); });
    ASSERT_TRUE(clock.await_blocked_on(deadline));
    clock.advance(std::chrono::milliseconds(39));
    EXPECT_EQ(clock.blocked_deadlines().size(), 1U);
    clock.advance(std::chrono::milliseconds(1));
    waiter.join();
    EXPECT_TRUE(reached);
    EXPECT_EQ(clock.now(), deadline);
}

TEST(FakeClock, StopCancelsBlockedWait) {
    SV_SPEC("REQ-3.7", "INV-6", "StopState 취소가 FakeClock 대기를 해제",
            "1시간 마감으로 대기 중인 스레드",
            "StopState::request_stop() 호출",
            "대기가 false로 즉시 반환되고 시간은 전진하지 않음");
    sv::test::FakeClock clock(sv::test::WaitMode::Manual);
    sv::StopState stop;
    bool reached = true;
    std::thread waiter([&] { reached = clock.wait_until(clock.at(std::chrono::hours(1)), stop); });
    ASSERT_TRUE(clock.await_blocked(1));
    stop.request_stop();
    waiter.join();
    EXPECT_FALSE(reached);
    EXPECT_EQ(clock.now(), clock.start());
}

TEST(FakeClock, AutoAdvanceJumpsToDeadline) {
    SV_SPEC("REQ-3.7", "", "AutoAdvance FakeClock은 마감으로 점프",
            "AutoAdvance 모드 FakeClock",
            "3s 마감 대기 후 과거 1s 마감 대기",
            "3s로 점프하고 과거 마감에서는 되돌아가지 않으며 utc_now도 3s 전진");
    sv::test::FakeClock clock(sv::test::WaitMode::AutoAdvance);
    sv::StopState stop;
    EXPECT_TRUE(clock.wait_until(clock.at(std::chrono::seconds(3)), stop));
    EXPECT_EQ(clock.elapsed_ns(), 3 * kSecond);
    EXPECT_TRUE(clock.wait_until(clock.at(std::chrono::seconds(1)), stop));
    EXPECT_EQ(clock.elapsed_ns(), 3 * kSecond); // never moves backwards
    EXPECT_EQ(clock.utc_now() - sv::UtcTime(std::chrono::seconds(sv::test::kFakeUtcEpochSeconds)),
              std::chrono::duration_cast<sv::UtcTime::duration>(std::chrono::seconds(3)));
}

TEST(StopStateContract, WaitReturnsFalseAfterStop) {
    SV_SPEC("REQ-3.6", "INV-6", "정지 후 대기는 false 반환",
            "새 StopState",
            "request_stop() 후 1시간 마감 wait_until",
            "stop_requested()가 true이고 wait_until은 즉시 false");
    sv::StopState stop;
    EXPECT_FALSE(stop.stop_requested());
    stop.request_stop();
    EXPECT_TRUE(stop.stop_requested());
    EXPECT_FALSE(stop.wait_until(sv::Clock::now() + std::chrono::hours(1)));
}

TEST(StopStateContract, PastDeadlineReturnsTrue) {
    SV_SPEC("REQ-3.6", "", "지난 마감 대기는 true 반환",
            "정지되지 않은 StopState",
            "1초 전 마감으로 wait_until",
            "즉시 true 반환");
    sv::StopState stop;
    EXPECT_TRUE(stop.wait_until(sv::Clock::now() - std::chrono::seconds(1)));
}
