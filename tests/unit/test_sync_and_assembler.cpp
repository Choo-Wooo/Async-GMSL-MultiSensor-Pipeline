#include "sv/buffer_pool.hpp"
#include "sv/encode_fanout.hpp"
#include "sv/frame_set_assembler.hpp"
#include "sv/sync_monitor.hpp"

#include "spec_doc.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::int64_t kTarget = 1'000'000'000;
constexpr std::int64_t kDeadline = kTarget + 20'000'000; // target + half of a 40 ms period
constexpr std::size_t kChannels = 3;

using Inputs = std::vector<std::optional<sv::ReadVideo>>;

sv::FrameInfo info_for(std::size_t channel, std::uint64_t tick, std::int64_t publish_ns) {
    sv::FrameInfo info;
    info.channel = channel;
    info.set_id = tick;
    info.source_seq = tick;
    info.timebase = "1/25";
    info.ready_ns = publish_ns - 5'000'000;
    info.publish_ns = publish_ns;
    return info;
}

sv::ReadVideo frame(sv::BufferPool& pool, std::size_t channel, std::uint64_t tick,
                    std::int64_t publish_ns) {
    sv::BufferLease lease = pool.try_acquire();
    EXPECT_TRUE(lease) << "test pool too small";
    return sv::PreparedFrame{info_for(channel, tick, publish_ns), std::move(lease)};
}

sv::ReadVideo missing(std::size_t channel, std::uint64_t tick) {
    return sv::Missing{"not_ready", info_for(channel, tick, kTarget)};
}

// Three complete frames whose publish times span exactly `spread` nanoseconds.
Inputs spread_inputs(sv::BufferPool& pool, std::uint64_t tick, std::int64_t spread) {
    Inputs inputs;
    inputs.emplace_back(frame(pool, 0, tick, kTarget));
    inputs.emplace_back(frame(pool, 1, tick, kTarget + spread / 2));
    inputs.emplace_back(frame(pool, 2, tick, kTarget + spread));
    return inputs;
}

sv::SetRecord record(std::uint64_t set_id, sv::DropReason reason,
                     std::optional<std::int64_t> offset_ns = 0) {
    sv::SetRecord result;
    result.set_id = set_id;
    result.target_ns = static_cast<std::int64_t>(set_id) * 40'000'000;
    result.drop_reason = reason;
    result.offset_ns = offset_ns;
    return result;
}

sv::TimePoint at_tick(std::uint64_t tick) {
    return sv::TimePoint{} + std::chrono::hours(1) +
           sv::Nanoseconds(static_cast<std::int64_t>(tick) * 40'000'000);
}

void expect_accounting_identity(const sv::SyncStatus& s) {
    EXPECT_EQ(s.expected_sets,
              s.dropped.missing + s.dropped.timeout + s.dropped.offset + s.sync_passed);
    EXPECT_EQ(s.sync_passed, s.accepted_sets + s.dropped.overload);
    EXPECT_EQ(s.dropped_sets,
              s.dropped.missing + s.dropped.timeout + s.dropped.offset + s.dropped.overload);
    EXPECT_GE(s.sync_success_rate, 0.0);
    EXPECT_LE(s.sync_success_rate, 1.0);
}

} // namespace

// ---------------------------------------------------------------------------------------
// FrameSetAssembler
// ---------------------------------------------------------------------------------------

TEST(FrameSetAssembler, OffsetBoundaryAtPlusMinusOneNanosecond) {
    SV_SPEC("REQ-3.2", "INV-4", "2ms 경계값 통과 및 2ms+1ns 거부",
            "3채널 동일 tick에 최대 오프셋 1,999,999 / 2,000,000 / 2,000,001ns 주입",
            "FrameSetAssembler::assemble 호출",
            "1,999,999·2,000,000ns는 accepted, 2,000,001ns는 dropped(offset)이며 작업 없음");
    sv::BufferPool pool(16, 8);
    const sv::FrameSetAssembler assembler(kChannels);

    auto below = assembler.assemble(0, 0, kTarget, kDeadline, spread_inputs(pool, 0, 1'999'999));
    EXPECT_TRUE(below.record.accepted());
    ASSERT_TRUE(below.record.offset_ns.has_value());
    EXPECT_EQ(*below.record.offset_ns, 1'999'999);

    auto equal = assembler.assemble(1, 0, kTarget, kDeadline, spread_inputs(pool, 1, 2'000'000));
    EXPECT_TRUE(equal.record.accepted()) << "offset equal to 2 ms must pass";
    ASSERT_TRUE(equal.record.offset_ns.has_value());
    EXPECT_EQ(*equal.record.offset_ns, 2'000'000);

    auto above = assembler.assemble(2, 0, kTarget, kDeadline, spread_inputs(pool, 2, 2'000'001));
    EXPECT_FALSE(above.record.accepted());
    EXPECT_EQ(above.record.drop_reason, sv::DropReason::Offset);
    ASSERT_TRUE(above.record.offset_ns.has_value());
    EXPECT_EQ(*above.record.offset_ns, 2'000'001);
    EXPECT_TRUE(above.jobs.empty());
}

TEST(FrameSetAssembler, CustomMaxOffset) {
    SV_SPEC("REQ-3.2", "INV-4", "사용자 지정 최대 오프셋",
            "max_offset 500,000ns 조립기",
            "500,000ns / 500,001ns 오프셋 조립",
            "경계값은 accepted, +1ns는 offset으로 폐기");
    sv::BufferPool pool(8, 8);
    const sv::FrameSetAssembler strict(kChannels, 500'000);
    EXPECT_TRUE(strict.assemble(0, 0, kTarget, kDeadline, spread_inputs(pool, 0, 500'000))
                    .record.accepted());
    EXPECT_EQ(strict.assemble(1, 0, kTarget, kDeadline, spread_inputs(pool, 1, 500'001))
                  .record.drop_reason,
              sv::DropReason::Offset);
}

TEST(FrameSetAssembler, AcceptedSetCarriesOneJobPerChannel) {
    SV_SPEC("REQ-3.2", "INV-1", "승인 세트는 채널당 작업 1개",
            "tick 42, segment 3의 3채널 정상 프레임",
            "assemble 호출",
            "채널 순서대로 같은 set_id·segment_id 작업 3개, 해제 시 lease 전부 반환");
    sv::BufferPool pool(4, 8);
    const sv::FrameSetAssembler assembler(kChannels);
    auto set = assembler.assemble(42, 3, kTarget, kDeadline, spread_inputs(pool, 42, 1'000));
    ASSERT_TRUE(set.record.accepted());
    EXPECT_EQ(set.record.set_id, 42U);
    EXPECT_EQ(set.record.segment_id, 3U);
    EXPECT_EQ(set.record.target_ns, kTarget);
    EXPECT_EQ(set.record.missing_mask, 0U);
    EXPECT_EQ(set.record.channels.size(), kChannels);
    ASSERT_EQ(set.jobs.size(), kChannels);
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        EXPECT_EQ(set.jobs[ch].frame.info.channel, ch);
        EXPECT_EQ(set.jobs[ch].frame.info.set_id, 42U);
        EXPECT_EQ(set.jobs[ch].segment_id, 3U);
        EXPECT_TRUE(set.jobs[ch].frame.lease);
    }
    EXPECT_EQ(pool.available(), 1U);
    set.jobs.clear();
    EXPECT_EQ(pool.available(), 4U);
}

TEST(FrameSetAssembler, DroppedSetReturnsEveryLease) {
    SV_SPEC("REQ-3.2", "INV-7", "폐기 세트는 lease 전부 반환",
            "슬롯 3개 풀과 9ms 오프셋 프레임",
            "assemble 호출",
            "offset 폐기, 작업 없음, 가용 슬롯 3");
    sv::BufferPool pool(3, 8);
    const sv::FrameSetAssembler assembler(kChannels);
    auto set = assembler.assemble(0, 0, kTarget, kDeadline, spread_inputs(pool, 0, 9'000'000));
    EXPECT_EQ(set.record.drop_reason, sv::DropReason::Offset);
    EXPECT_TRUE(set.jobs.empty());
    EXPECT_EQ(pool.available(), 3U);
}

TEST(FrameSetAssembler, AbsentInputIsTimeout) {
    SV_SPEC("REQ-3.2", "INV-3", "입력 부재는 timeout",
            "채널 1 입력이 nullopt",
            "assemble 호출",
            "timeout 폐기, lease 전부 반환");
    sv::BufferPool pool(4, 8);
    const sv::FrameSetAssembler assembler(kChannels);
    Inputs inputs;
    inputs.emplace_back(frame(pool, 0, 0, kTarget));
    inputs.emplace_back(std::nullopt);
    inputs.emplace_back(frame(pool, 2, 0, kTarget));
    auto set = assembler.assemble(0, 0, kTarget, kDeadline, std::move(inputs));
    EXPECT_EQ(set.record.drop_reason, sv::DropReason::Timeout);
    EXPECT_TRUE(set.jobs.empty());
    EXPECT_EQ(pool.available(), 4U);
}

TEST(FrameSetAssembler, PublishPastDeadlineIsTimeout) {
    SV_SPEC("REQ-3.2", "INV-3", "마감 초과 게시는 timeout",
            "한 채널이 마감+1ns 게시 / 모두 정확히 마감에 게시",
            "각각 assemble 호출",
            "마감+1ns는 timeout, 정확히 마감은 accepted");
    sv::BufferPool pool(4, 8);
    const sv::FrameSetAssembler assembler(kChannels);
    Inputs late;
    late.emplace_back(frame(pool, 0, 0, kDeadline));
    late.emplace_back(frame(pool, 1, 0, kDeadline));
    late.emplace_back(frame(pool, 2, 0, kDeadline + 1));
    EXPECT_EQ(assembler.assemble(0, 0, kTarget, kDeadline, std::move(late)).record.drop_reason,
              sv::DropReason::Timeout);

    Inputs on_time;
    on_time.emplace_back(frame(pool, 0, 1, kDeadline));
    on_time.emplace_back(frame(pool, 1, 1, kDeadline));
    on_time.emplace_back(frame(pool, 2, 1, kDeadline));
    EXPECT_TRUE(assembler.assemble(1, 0, kTarget, kDeadline, std::move(on_time)).record.accepted())
        << "publishing exactly at the deadline is not past it";
}

TEST(FrameSetAssembler, ReasonPriorityTimeoutMissingOffset) {
    SV_SPEC("REQ-3.2", "INV-3", "폐기 사유 우선순위 timeout > missing > offset",
            "사유가 겹친 4가지 입력 조합",
            "각각 assemble 호출",
            "timeout, timeout, missing(마스크 bit1), offset 순으로 판정");
    sv::BufferPool pool(16, 8);
    const sv::FrameSetAssembler assembler(kChannels);

    // timeout beats missing and offset
    Inputs all_faults;
    all_faults.emplace_back(std::nullopt);
    all_faults.emplace_back(missing(1, 0));
    all_faults.emplace_back(frame(pool, 2, 0, kTarget + 9'000'000));
    EXPECT_EQ(assembler.assemble(0, 0, kTarget, kDeadline, std::move(all_faults)).record.drop_reason,
              sv::DropReason::Timeout);

    // late publish (timeout) beats explicit missing
    Inputs late_and_missing;
    late_and_missing.emplace_back(frame(pool, 0, 1, kDeadline + 1));
    late_and_missing.emplace_back(missing(1, 1));
    late_and_missing.emplace_back(frame(pool, 2, 1, kTarget));
    EXPECT_EQ(assembler.assemble(1, 0, kTarget, kDeadline, std::move(late_and_missing))
                  .record.drop_reason,
              sv::DropReason::Timeout);

    // missing beats offset
    Inputs missing_and_offset;
    missing_and_offset.emplace_back(frame(pool, 0, 2, kTarget));
    missing_and_offset.emplace_back(missing(1, 2));
    missing_and_offset.emplace_back(frame(pool, 2, 2, kTarget + 9'000'000));
    auto set = assembler.assemble(2, 0, kTarget, kDeadline, std::move(missing_and_offset));
    EXPECT_EQ(set.record.drop_reason, sv::DropReason::Missing);
    EXPECT_NE(set.record.missing_mask & (std::uint64_t{1} << 1U), 0U);
    EXPECT_EQ(set.record.missing_mask & std::uint64_t{1}, 0U);

    // offset alone
    EXPECT_EQ(assembler.assemble(3, 0, kTarget, kDeadline, spread_inputs(pool, 3, 9'000'000))
                  .record.drop_reason,
              sv::DropReason::Offset);
    EXPECT_EQ(pool.available(), 16U);
}

TEST(FrameSetAssembler, NeverReportsOverloadItself) {
    SV_SPEC("REQ-3.2", "INV-3", "조립기는 overload를 판정하지 않음",
            "오프셋 0인 정상 3채널",
            "assemble 호출",
            "drop_reason은 None(overload는 fanout 몫)");
    // Overload is decided by EncodeFanout admission after the assembler accepted the set.
    sv::BufferPool pool(3, 8);
    const sv::FrameSetAssembler assembler(kChannels);
    auto set = assembler.assemble(0, 0, kTarget, kDeadline, spread_inputs(pool, 0, 0));
    EXPECT_EQ(set.record.drop_reason, sv::DropReason::None);
}

// ---------------------------------------------------------------------------------------
// common_traits: clock promotion requires every channel to share domain and reference event
// ---------------------------------------------------------------------------------------

namespace {

sv::SourceTraits hardware(const std::string& domain, const std::string& event) {
    sv::SourceTraits traits;
    traits.sync_basis = sv::SyncBasis::Hardware;
    traits.clock_domain = domain;
    traits.reference_event = event;
    traits.exposure_verified = true;
    return traits;
}

sv::SourceTraits basis(sv::SyncBasis value, bool exposure = false) {
    sv::SourceTraits traits;
    traits.sync_basis = value;
    traits.exposure_verified = exposure;
    return traits;
}

} // namespace

TEST(CommonTraits, PromotesOnlyWhenAllChannelsShareDomainAndEvent) {
    SV_SPEC("REQ-3.2", "INV-4", "전 채널 동일 도메인·이벤트일 때만 hardware 승격",
            "3채널 모두 ptp0/fsync hardware",
            "common_traits 계산",
            "Hardware 기준, exposure_verified=true");
    const auto all = sv::common_traits({hardware("ptp0", "fsync"), hardware("ptp0", "fsync"),
                                        hardware("ptp0", "fsync")});
    EXPECT_EQ(all.sync_basis, sv::SyncBasis::Hardware);
    EXPECT_TRUE(all.exposure_verified);
}

TEST(CommonTraits, PartialHardwareChannelsAreNotPromoted) {
    SV_SPEC("REQ-3.2", "INV-4", "일부 hardware 채널은 승격 불가",
            "hardware 2채널 + host_observation 또는 simulation 1채널",
            "common_traits 계산",
            "Hardware·SourceClock으로 승격되지 않고 exposure 미검증");
    const auto mixed = sv::common_traits(
        {hardware("ptp0", "fsync"), hardware("ptp0", "fsync"), basis(sv::SyncBasis::HostObservation)});
    EXPECT_NE(mixed.sync_basis, sv::SyncBasis::Hardware);
    EXPECT_NE(mixed.sync_basis, sv::SyncBasis::SourceClock);
    EXPECT_FALSE(mixed.exposure_verified);

    const auto with_sim = sv::common_traits(
        {hardware("ptp0", "fsync"), basis(sv::SyncBasis::Simulation), hardware("ptp0", "fsync")});
    EXPECT_NE(with_sim.sync_basis, sv::SyncBasis::Hardware);
}

TEST(CommonTraits, DomainOrEventMismatchBlocksPromotion) {
    SV_SPEC("REQ-3.2", "INV-4", "도메인·이벤트 불일치 시 승격 차단",
            "도메인 또는 기준 이벤트가 다르거나 빈 hardware 채널",
            "common_traits 계산",
            "Hardware로 승격되지 않음");
    EXPECT_NE(sv::common_traits({hardware("ptp0", "fsync"), hardware("ptp1", "fsync")}).sync_basis,
              sv::SyncBasis::Hardware);
    EXPECT_NE(sv::common_traits({hardware("ptp0", "fsync"), hardware("ptp0", "pps")}).sync_basis,
              sv::SyncBasis::Hardware);
    EXPECT_NE(sv::common_traits({hardware("", ""), hardware("", "")}).sync_basis,
              sv::SyncBasis::Hardware);
}

TEST(CommonTraits, SourceClockPromotionFollowsTheSameRule) {
    SV_SPEC("REQ-3.2", "INV-4", "source_clock 승격도 동일 규칙",
            "동일 도메인 source_clock 2채널",
            "공통 계산 후 한 채널 도메인 변경",
            "동일하면 SourceClock, 다르면 승격 안 됨");
    sv::SourceTraits a = hardware("cam-clock", "frame-start");
    a.sync_basis = sv::SyncBasis::SourceClock;
    sv::SourceTraits b = a;
    EXPECT_EQ(sv::common_traits({a, b}).sync_basis, sv::SyncBasis::SourceClock);
    b.clock_domain = "other";
    EXPECT_NE(sv::common_traits({a, b}).sync_basis, sv::SyncBasis::SourceClock);
}

TEST(CommonTraits, UniformBasesAreKept) {
    SV_SPEC("REQ-3.2", "", "균일한 기준은 유지",
            "모두 simulation 또는 모두 host_observation",
            "common_traits 계산",
            "해당 기준 유지, host_observation은 exposure 미검증");
    EXPECT_EQ(sv::common_traits({basis(sv::SyncBasis::Simulation), basis(sv::SyncBasis::Simulation)})
                  .sync_basis,
              sv::SyncBasis::Simulation);
    const auto live = sv::common_traits(
        {basis(sv::SyncBasis::HostObservation), basis(sv::SyncBasis::HostObservation)});
    EXPECT_EQ(live.sync_basis, sv::SyncBasis::HostObservation);
    EXPECT_FALSE(live.exposure_verified);
}

// ---------------------------------------------------------------------------------------
// SyncMonitor
// ---------------------------------------------------------------------------------------

TEST(SyncMonitor, LocksOnThirtiethConsecutivePass) {
    SV_SPEC("REQ-3.2", "", "연속 30회 통과 시 lock",
            "새 SyncMonitor",
            "통과 세트 29회 후 1회 추가 관측",
            "29회는 unlocked, 30회에 locked");
    sv::SyncMonitor monitor;
    for (std::uint64_t i = 0; i < 29; ++i) monitor.observe(record(i, sv::DropReason::None), at_tick(i));
    EXPECT_FALSE(monitor.sync_status(at_tick(28)).locked) << "29 passes must not lock";
    monitor.observe(record(29, sv::DropReason::None), at_tick(29));
    EXPECT_TRUE(monitor.sync_status(at_tick(29)).locked) << "30 passes must lock";
}

TEST(SyncMonitor, OverloadCountsAsSyncPass) {
    SV_SPEC("REQ-3.2", "INV-3", "overload는 동기 통과로 계산",
            "accepted와 overload가 번갈아 30회",
            "sync_status 조회",
            "locked, sync_passed 30 = accepted 15 + overload 15, 회계 항등식 성립");
    sv::SyncMonitor monitor;
    for (std::uint64_t i = 0; i < 30; ++i) {
        monitor.observe(record(i, i % 2 == 0 ? sv::DropReason::Overload : sv::DropReason::None),
                        at_tick(i));
    }
    const auto status = monitor.sync_status(at_tick(29));
    EXPECT_TRUE(status.locked);
    EXPECT_EQ(status.sync_passed, 30U);
    EXPECT_EQ(status.accepted_sets, 15U);
    EXPECT_EQ(status.dropped.overload, 15U);
    expect_accounting_identity(status);
}

TEST(SyncMonitor, FailureInterruptsLockStreak) {
    SV_SPEC("REQ-3.2", "", "실패가 lock 연속 기록을 끊음",
            "통과 29회 후 missing 1회",
            "통과 1회 추가",
            "연속 기록이 재시작되어 unlocked");
    sv::SyncMonitor monitor;
    std::uint64_t tick = 0;
    for (int i = 0; i < 29; ++i, ++tick) monitor.observe(record(tick, sv::DropReason::None), at_tick(tick));
    monitor.observe(record(tick, sv::DropReason::Missing, std::nullopt), at_tick(tick));
    ++tick;
    monitor.observe(record(tick, sv::DropReason::None), at_tick(tick));
    EXPECT_FALSE(monitor.sync_status(at_tick(tick)).locked) << "streak restarts after a failure";
}

TEST(SyncMonitor, UnlocksOnThirdConsecutiveFailure) {
    SV_SPEC("REQ-3.2", "", "연속 3회 실패 시 unlock",
            "locked 상태 모니터",
            "offset·timeout·missing 연속 관측",
            "2회까지 locked, 3회째 unlocked");
    sv::SyncMonitor monitor;
    std::uint64_t tick = 0;
    for (; tick < 30; ++tick) monitor.observe(record(tick, sv::DropReason::None), at_tick(tick));
    ASSERT_TRUE(monitor.sync_status(at_tick(tick - 1)).locked);

    monitor.observe(record(tick, sv::DropReason::Offset, 3'000'000), at_tick(tick));
    ++tick;
    monitor.observe(record(tick, sv::DropReason::Timeout, std::nullopt), at_tick(tick));
    EXPECT_TRUE(monitor.sync_status(at_tick(tick)).locked) << "2 failures keep the lock";
    ++tick;
    monitor.observe(record(tick, sv::DropReason::Missing, std::nullopt), at_tick(tick));
    EXPECT_FALSE(monitor.sync_status(at_tick(tick)).locked) << "3 failures unlock";
}

TEST(SyncMonitor, PassBetweenFailuresResetsUnlockCount) {
    SV_SPEC("REQ-3.2", "", "실패 사이 통과는 unlock 계수 초기화",
            "locked 상태 모니터",
            "실패 2회+통과 1회를 3라운드 반복",
            "locked 유지");
    sv::SyncMonitor monitor;
    std::uint64_t tick = 0;
    for (; tick < 30; ++tick) monitor.observe(record(tick, sv::DropReason::None), at_tick(tick));
    for (int round = 0; round < 3; ++round) {
        monitor.observe(record(tick, sv::DropReason::Offset, 3'000'000), at_tick(tick));
        ++tick;
        monitor.observe(record(tick, sv::DropReason::Offset, 3'000'000), at_tick(tick));
        ++tick;
        monitor.observe(record(tick, sv::DropReason::None), at_tick(tick));
        ++tick;
    }
    EXPECT_TRUE(monitor.sync_status(at_tick(tick - 1)).locked);
}

TEST(SyncMonitor, StopUnlocksImmediately) {
    SV_SPEC("REQ-3.2", "", "stop 즉시 unlock",
            "40회 통과로 locked",
            "stop() 호출",
            "즉시 unlocked");
    sv::SyncMonitor monitor;
    for (std::uint64_t i = 0; i < 40; ++i) monitor.observe(record(i, sv::DropReason::None), at_tick(i));
    ASSERT_TRUE(monitor.sync_status(at_tick(39)).locked);
    monitor.stop();
    EXPECT_FALSE(monitor.sync_status(at_tick(39)).locked);
}

TEST(SyncMonitor, ExpiryUnlocksWithoutFreshSamples) {
    SV_SPEC("REQ-3.2", "", "신선도 만료 시 unlock",
            "freshness 1s, locked 상태",
            "0.5s 후와 2s 후 sync_status 조회",
            "0.5s는 locked, 2s는 unlocked");
    sv::SyncMonitor monitor(std::chrono::seconds(1));
    for (std::uint64_t i = 0; i < 40; ++i) monitor.observe(record(i, sv::DropReason::None), at_tick(i));
    ASSERT_TRUE(monitor.sync_status(at_tick(39)).locked);
    EXPECT_TRUE(monitor.sync_status(at_tick(39) + std::chrono::milliseconds(500)).locked);
    EXPECT_FALSE(monitor.sync_status(at_tick(39) + std::chrono::seconds(2)).locked);
}

TEST(SyncMonitor, GenerationChangeUnlocksAndRequiresNewStreak) {
    SV_SPEC("REQ-3.2", "", "세대 변경 시 unlock 후 재시작",
            "locked 상태 모니터",
            "generation_changed() 후 통과 1회, 이후 29회 추가",
            "즉시 unlocked, 새 연속 30회에서 다시 locked");
    sv::SyncMonitor monitor;
    std::uint64_t tick = 0;
    for (; tick < 40; ++tick) monitor.observe(record(tick, sv::DropReason::None), at_tick(tick));
    ASSERT_TRUE(monitor.sync_status(at_tick(tick - 1)).locked);
    monitor.generation_changed();
    EXPECT_FALSE(monitor.sync_status(at_tick(tick - 1)).locked);
    monitor.observe(record(tick, sv::DropReason::None), at_tick(tick));
    EXPECT_FALSE(monitor.sync_status(at_tick(tick)).locked);
    ++tick;
    for (int i = 1; i < 30; ++i, ++tick) monitor.observe(record(tick, sv::DropReason::None), at_tick(tick));
    EXPECT_TRUE(monitor.sync_status(at_tick(tick - 1)).locked);
}

TEST(SyncMonitor, MaxAndP99IncludeOffsetViolations) {
    SV_SPEC("REQ-3.2", "INV-3,INV-4", "max·p99에 오프셋 위반 포함",
            "1ms 통과 98회 + 7ms offset 위반 2회",
            "sync_status 조회",
            "max·p99 = 7ms, dropped.offset 2, expected 100, 회계 항등식 성립");
    sv::SyncMonitor monitor;
    std::uint64_t tick = 0;
    for (; tick < 98; ++tick) monitor.observe(record(tick, sv::DropReason::None, 1'000'000), at_tick(tick));
    monitor.observe(record(tick, sv::DropReason::Offset, 7'000'000), at_tick(tick));
    ++tick;
    monitor.observe(record(tick, sv::DropReason::Offset, 7'000'000), at_tick(tick));
    const auto status = monitor.sync_status(at_tick(tick));
    EXPECT_NEAR(status.max_offset_ms, 7.0, 1e-9);
    EXPECT_NEAR(status.p99_offset_ms, 7.0, 1e-9);
    EXPECT_EQ(status.dropped.offset, 2U);
    EXPECT_EQ(status.expected_sets, 100U);
    expect_accounting_identity(status);
}

TEST(SyncMonitor, BoundsOffsetStorageAndKeepsViolationsAfterPromotion) {
    SV_SPEC("REQ-3.2", "INV-3,INV-4", "장시간 관측 시 오프셋 통계",
            "4096개까지 정확한 오프셋을 저장",
            "위반을 포함해 100000개를 관측",
            "저장 공간은 고정되고 p99 오차는 0.002ms 이내이며 최댓값은 정확함");
    sv::SyncMonitor monitor;
    for (std::uint64_t i = 0; i < 4096; ++i)
        monitor.observe(record(i, sv::DropReason::Offset, 7'123'456), at_tick(i));
    EXPECT_DOUBLE_EQ(monitor.sync_status(at_tick(4095)).p99_offset_ms, 7.123456);
    EXPECT_EQ(monitor.offset_storage_bytes(), 4096U * sizeof(std::int64_t));

    monitor.observe(record(4096, sv::DropReason::Offset, 1'234'567'891), at_tick(4096));
    const auto bytes = monitor.offset_storage_bytes();
    EXPECT_EQ(bytes, 19'901U * sizeof(std::uint64_t));
    for (std::uint64_t i = 4097; i < 100'000; ++i)
        monitor.observe(record(i, sv::DropReason::None, 123), at_tick(i));
    const auto status = monitor.sync_status(at_tick(100'000));
    EXPECT_EQ(monitor.offset_storage_bytes(), bytes);
    EXPECT_NEAR(status.p99_offset_ms, 7.123456, 0.002);
    EXPECT_DOUBLE_EQ(status.max_offset_ms, 1234.567891);
    EXPECT_EQ(status.dropped.offset, 4097U);
}

TEST(SyncMonitor, HistogramUsesNearestRankAcrossCoarseAndOverflowBuckets) {
    SV_SPEC("REQ-3.2", "INV-3,INV-4", "히스토그램의 p99 순위 경계",
            "4950개는 10.19ms, 50개는 1초 초과",
            "1초를 초과한 관측값을 하나 추가",
            "p99가 10.1ms에서 1000ms로 변경됨");
    sv::SyncMonitor monitor;
    for (std::uint64_t i = 0; i < 4950; ++i)
        monitor.observe(record(i, sv::DropReason::Offset, 10'190'000), at_tick(i));
    for (std::uint64_t i = 4950; i < 5000; ++i)
        monitor.observe(record(i, sv::DropReason::Offset, 1'100'000'000), at_tick(i));
    EXPECT_DOUBLE_EQ(monitor.sync_status(at_tick(4999)).p99_offset_ms, 10.1);
    monitor.observe(record(5000, sv::DropReason::Offset, 1'100'000'000), at_tick(5000));
    EXPECT_DOUBLE_EQ(monitor.sync_status(at_tick(5000)).p99_offset_ms, 1000.0);
}

TEST(SyncMonitor, ReportsSourceTraits) {
    SV_SPEC("REQ-3.2", "", "소스 traits 보고",
            "host_observation traits로 생성한 모니터",
            "관측 1회 후 조회",
            "sync_basis host_observation, exposure_verified=false");
    sv::SourceTraits live;
    live.sync_basis = sv::SyncBasis::HostObservation;
    live.exposure_verified = false;
    sv::SyncMonitor monitor(std::chrono::seconds(1), live);
    monitor.observe(record(0, sv::DropReason::None), at_tick(0));
    const auto status = monitor.sync_status(at_tick(0));
    EXPECT_EQ(status.sync_basis, sv::SyncBasis::HostObservation);
    EXPECT_FALSE(status.exposure_verified);
}

TEST(SyncMonitor, EmptyMonitorIsUnlockedAndConsistent) {
    SV_SPEC("REQ-3.2", "INV-3", "빈 모니터는 unlocked·일관",
            "관측 없는 모니터",
            "sync_status 조회",
            "unlocked, expected 0, 회계 항등식 성립");
    const sv::SyncMonitor monitor;
    const auto status = monitor.sync_status(at_tick(0));
    EXPECT_FALSE(status.locked);
    EXPECT_EQ(status.expected_sets, 0U);
    expect_accounting_identity(status);
}

// ---------------------------------------------------------------------------------------
// End-to-end accounting with the real priority order:
// assembler (timeout > missing > offset) then fanout admission (overload).
// ---------------------------------------------------------------------------------------

TEST(Accounting, IdentityHoldsAcrossEveryVerdict) {
    SV_SPEC("REQ-3.2,REQ-3.3", "INV-3", "모든 판정에 걸친 손실 회계 항등식",
            "12틱 스크립트(timeout·missing·offset 각 2, 채널 1 정체 fanout)",
            "조립기→fanout 승인→SyncMonitor 관측",
            "accepted 2, overload 4이며 expected = missing+timeout+offset+sync_passed 등 항등식 성립");
    enum class Fault { None, Timeout, Missing, Offset };
    // Channel 1 is never drained, so with capacity 2 only the first two accepted sets
    // fit and every later complete set becomes overload.
    sv::BufferPool pool(64, 8);
    const sv::FrameSetAssembler assembler(kChannels);
    sv::EncodeFanout fanout(kChannels, 2);
    sv::SyncMonitor monitor;

    const std::vector<Fault> script = {
        Fault::None,    Fault::Timeout, Fault::None,   Fault::Missing, Fault::Offset,
        Fault::None,    Fault::None,    Fault::Offset, Fault::Timeout, Fault::None,
        Fault::Missing, Fault::None,
    };
    std::uint64_t accepted = 0, overload = 0, timeouts = 0, missings = 0, offsets = 0;
    for (std::uint64_t tick = 0; tick < script.size(); ++tick) {
        Inputs inputs;
        switch (script[tick]) {
        case Fault::None: inputs = spread_inputs(pool, tick, 1'000); break;
        case Fault::Offset: inputs = spread_inputs(pool, tick, 5'000'000); break;
        case Fault::Timeout:
            inputs.emplace_back(frame(pool, 0, tick, kTarget));
            inputs.emplace_back(std::nullopt);
            inputs.emplace_back(missing(2, tick));
            break;
        case Fault::Missing:
            inputs.emplace_back(frame(pool, 0, tick, kTarget));
            inputs.emplace_back(frame(pool, 1, tick, kTarget + 9'000'000));
            inputs.emplace_back(missing(2, tick));
            break;
        }
        auto set = assembler.assemble(tick, 0, kTarget, kDeadline, std::move(inputs));
        if (set.record.accepted()) {
            if (fanout.try_push(std::move(set.jobs))) {
                ++accepted;
                for (std::size_t ch : {std::size_t{0}, std::size_t{2}}) {
                    auto job = fanout.pop(ch);
                    EXPECT_TRUE(job.has_value());
                }
            } else {
                set.record.drop_reason = sv::DropReason::Overload;
                ++overload;
            }
        } else if (set.record.drop_reason == sv::DropReason::Timeout) {
            ++timeouts;
        } else if (set.record.drop_reason == sv::DropReason::Missing) {
            ++missings;
        } else if (set.record.drop_reason == sv::DropReason::Offset) {
            ++offsets;
        }
        monitor.observe(set.record, at_tick(tick));
    }
    EXPECT_EQ(timeouts, 2U);
    EXPECT_EQ(missings, 2U);
    EXPECT_EQ(offsets, 2U);
    EXPECT_EQ(accepted, 2U);
    EXPECT_EQ(overload, 4U);

    const auto status = monitor.sync_status(at_tick(script.size() - 1));
    EXPECT_EQ(status.expected_sets, script.size());
    EXPECT_EQ(status.dropped.timeout, timeouts);
    EXPECT_EQ(status.dropped.missing, missings);
    EXPECT_EQ(status.dropped.offset, offsets);
    EXPECT_EQ(status.dropped.overload, overload);
    EXPECT_EQ(status.accepted_sets, accepted);
    EXPECT_EQ(status.sync_passed, accepted + overload);
    EXPECT_EQ(status.dropped_sets, timeouts + missings + offsets + overload);
    expect_accounting_identity(status);
    fanout.abort();
}
