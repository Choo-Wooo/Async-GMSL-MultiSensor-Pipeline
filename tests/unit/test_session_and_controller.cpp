#include "sv/controller.hpp"
#include "sv/session.hpp"
#include "sv/status.hpp"
#include "sv/status_reporter.hpp"

#include "fake_clock.hpp"
#include "fake_sources.hpp"
#include "fault_decorators.hpp"
#include "spec_doc.hpp"
#include "test_support.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace sv {
// Readable gtest output for state comparisons.
inline void PrintTo(CollectorState state, std::ostream* os) { *os << to_string(state); }
} // namespace sv

using namespace std::chrono_literals;

namespace {

using sv::CollectorState;

constexpr std::size_t kChannels = 2;
constexpr int kComponentsPerRun = static_cast<int>(2 * kChannels) + 2; // sources, encoders, sensor, sink

// What the next ResourceFactory call builds. Copied under a lock per call.
struct Plan {
    std::vector<sv::test::FakeVideoScript> video = std::vector<sv::test::FakeVideoScript>(kChannels);
    std::vector<sv::test::FakeEncoderScript> encoders =
        std::vector<sv::test::FakeEncoderScript>(kChannels);
    sv::test::FakeSensorScript sensor{};
    bool throw_in_factory{false};
    bool sink_factory_throws{false};
    std::optional<sv::test::FailingSinkSpec> sink_failure{};
    bool keep_events{false};
    std::shared_ptr<sv::test::Gate> factory_gate{};
};

sv::SessionResources build(const Plan& plan, const std::shared_ptr<sv::test::InstanceCounter>& counter,
                           const std::shared_ptr<sv::test::SinkLog>& log) {
    if (plan.factory_gate) plan.factory_gate->pass();
    if (plan.throw_in_factory) throw std::runtime_error("injected factory failure");
    sv::SessionResources resources;
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        resources.sources.push_back(std::make_unique<sv::test::FakeVideoSource>(plan.video[ch], counter));
    }
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        resources.encoders.push_back(std::make_unique<sv::test::FakeEncoder>(plan.encoders[ch], counter));
    }
    resources.sensor = std::make_unique<sv::test::FakeSensorSource>(plan.sensor, counter);
    sv::SinkFactory recording = sv::test::make_recording_sink_factory(log, plan.keep_events, counter);
    if (plan.sink_factory_throws) {
        resources.sink_factory = [](const sv::Config&, const sv::RunInfo&,
                                    const sv::CommitHandler&) -> std::unique_ptr<sv::ISegmentSink> {
            throw std::runtime_error("injected sink init failure");
        };
    } else if (plan.sink_failure) {
        resources.sink_factory = [recording, spec = *plan.sink_failure](
                                     const sv::Config& config, sv::RunInfo run,
                                     sv::CommitHandler on_commit) -> std::unique_ptr<sv::ISegmentSink> {
            return std::make_unique<sv::test::FailingSegmentSink>(
                recording(config, std::move(run), std::move(on_commit)), spec);
        };
    } else {
        resources.sink_factory = recording;
    }
    return resources;
}

sv::StatusSnapshot initial_status() {
    sv::StatusSnapshot status;
    status.collector_id = "sv-test";
    status.boot_seq = 7;
    status.http_failures = 5;
    return status;
}

class Rig {
public:
    explicit Rig(sv::test::WaitMode mode = sv::test::WaitMode::Quiescent)
        : clock(mode), board(initial_status()) {}

    [[nodiscard]] sv::Config config(std::optional<std::uint64_t> max_sets = std::nullopt) const {
        sv::Config result = sv::test::make_test_config(tmp.path() / "out", kChannels);
        result.max_sets = max_sets;
        return result;
    }
    void set_plan(Plan next) {
        std::lock_guard<std::mutex> lock(plan_mutex);
        plan = std::move(next);
    }
    [[nodiscard]] sv::ResourceFactory factory() {
        return [this](const sv::Config&) {
            Plan copy;
            {
                std::lock_guard<std::mutex> lock(plan_mutex);
                copy = plan;
            }
            factory_calls.fetch_add(1);
            return build(copy, counter, log);
        };
    }
    [[nodiscard]] sv::SessionResources resources(const Plan& next) { return build(next, counter, log); }
    [[nodiscard]] std::uint64_t sink_count(std::uint64_t sv::test::SinkLog::*field) const {
        std::lock_guard<std::mutex> lock(log->mutex);
        return (*log).*field;
    }

    sv::test::TempDir tmp{"session"};
    sv::test::FakeClock clock;
    sv::StatusBoard board;
    std::shared_ptr<sv::test::InstanceCounter> counter = std::make_shared<sv::test::InstanceCounter>();
    std::shared_ptr<sv::test::SinkLog> log = std::make_shared<sv::test::SinkLog>();
    std::mutex plan_mutex;
    Plan plan{};
    std::atomic<int> factory_calls{0};
};

template<class Pred>
[[nodiscard]] bool poll_until(sv::Controller& controller, Pred pred) {
    return sv::test::eventually([&] {
        controller.poll();
        return pred(controller.state());
    });
}

[[nodiscard]] bool settle_to(sv::Controller& controller, CollectorState target) {
    return poll_until(controller, [target](CollectorState state) { return state == target; });
}

[[nodiscard]] bool settled(CollectorState state) {
    return state == CollectorState::Idle || state == CollectorState::Failed;
}

void start_quietly(sv::Controller& controller) {
    try {
        controller.start();
    } catch (const std::exception&) {
        // A controller may surface init failures here; the state check below decides.
    }
}

void stop_quietly(sv::Controller& controller) {
    try {
        controller.stop();
    } catch (const std::exception&) {
    }
}

void poll_n(sv::Controller& controller, int count) {
    for (int i = 0; i < count; ++i) controller.poll();
}

bool contains(const std::optional<std::string>& text, const std::string& needle) {
    return text && text->find(needle) != std::string::npos;
}

} // namespace

// ---------------------------------------------------------------------------------------
// StatusBoard
// ---------------------------------------------------------------------------------------

TEST(StatusBoard, NextReportAssignsMonotoneSequence) {
    SV_SPEC("REQ-3.4", "", "next_report의 단조 status_seq",
            "boot_seq 7 StatusBoard",
            "next_report 2회",
            "status_seq 증가, generated_at 채움, boot_seq 유지");
    sv::StatusBoard board(initial_status());
    const sv::UtcTime now{std::chrono::seconds{sv::test::kFakeUtcEpochSeconds}};
    const auto first = board.next_report(now);
    const auto second = board.next_report(now);
    EXPECT_LT(first.status_seq, second.status_seq);
    EXPECT_FALSE(first.generated_at.empty());
    EXPECT_EQ(first.boot_seq, 7U);
    EXPECT_EQ(board.snapshot().status_seq, second.status_seq);
}

TEST(StatusBoard, SnapshotIsACopy) {
    SV_SPEC("REQ-3.4,REQ-3.6", "", "snapshot은 복사본",
            "StatusBoard",
            "snapshot 수정 후 update",
            "보드 원본은 snapshot 수정에 영향받지 않음");
    sv::StatusBoard board(initial_status());
    auto copy = board.snapshot();
    copy.collector_id = "mutated";
    EXPECT_EQ(board.snapshot().collector_id, "sv-test");
    board.update([](sv::StatusSnapshot& status) { status.run_id = "r9"; });
    EXPECT_EQ(board.snapshot().run_id, "r9");
}

TEST(StatusBoard, RecordSegmentRetainsLatestFifty) {
    SV_SPEC("REQ-3.4", "INV-5", "saved_files 최근 50건 유지",
            "확정 manifest 60개",
            "record_segment 60회",
            "saved_files 50건(최신 포함·오래된 것 제외), total_files 60, .part 경로 없음");
    sv::StatusBoard board(initial_status());
    for (std::uint64_t id = 0; id < 60; ++id) {
        sv::SegmentManifest manifest;
        manifest.run_id = "t1";
        manifest.segment_id = id;
        manifest.complete = true;
        manifest.files.push_back(sv::FileInfo{"channel_0.h264", 100 + id, 10, std::size_t{0}});
        board.record_segment(manifest);
    }
    const auto status = board.snapshot();
    EXPECT_EQ(status.saved_files.size(), 50U);
    EXPECT_EQ(status.total_files, 60U);
    std::set<std::uint64_t> segments;
    for (const auto& file : status.saved_files) {
        segments.insert(file.segment_id);
        EXPECT_EQ(file.path.find(".part"), std::string::npos) << file.path;
        EXPECT_EQ(file.run_id, "t1");
    }
    EXPECT_EQ(segments.count(59), 1U);
    EXPECT_EQ(segments.count(9), 0U);
}

// ---------------------------------------------------------------------------------------
// Session
// ---------------------------------------------------------------------------------------

TEST(Session, RunsToTickLimitAndDrains) {
    SV_SPEC("REQ-3.2,REQ-3.3", "INV-1,INV-3,INV-6", "틱 한도까지 실행 후 drain",
            "2채널 Session(max_sets=10)",
            "start 후 종료·join",
            "SetRecord 10개, 채널별 AccessUnit id가 승인 세트와 동일, finish 1회, 자원 누수 없음");
    Rig rig;
    Plan plan;
    plan.keep_events = true;
    {
        sv::Session session(rig.config(10), "s1", rig.resources(plan), rig.clock, rig.board);
        session.start();
        ASSERT_TRUE(sv::test::eventually([&] { return session.finished(); }));
        EXPECT_NO_THROW(session.join());
    }
    EXPECT_EQ(rig.counter->live.load(), 0) << "session leaked a resource";

    std::lock_guard<std::mutex> lock(rig.log->mutex);
    EXPECT_EQ(rig.log->finishes, 1U);
    EXPECT_EQ(rig.log->aborts, 0U);
    ASSERT_EQ(rig.log->sets.size(), 10U) << "every planned tick yields exactly one SetRecord";
    std::vector<std::uint64_t> accepted_ids;
    for (std::size_t i = 0; i < rig.log->sets.size(); ++i) {
        EXPECT_EQ(rig.log->sets[i].set_id, i);
        if (rig.log->sets[i].accepted()) accepted_ids.push_back(rig.log->sets[i].set_id);
    }
    ASSERT_EQ(rig.log->unit_ids.size(), kChannels);
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        EXPECT_EQ(rig.log->unit_ids[ch], accepted_ids) << "channel " << ch;
    }
    const auto sync = rig.board.snapshot().sync_status;
    EXPECT_EQ(sync.expected_sets, sync.dropped.missing + sync.dropped.timeout + sync.dropped.offset +
                                      sync.sync_passed);
    EXPECT_EQ(sync.sync_passed, sync.accepted_sets + sync.dropped.overload);
}

TEST(Session, DelayedEncoderOutputIsFlushedOnDrain) {
    SV_SPEC("REQ-3.3", "INV-1", "지연 인코더 출력도 drain에서 flush",
            "3프레임 지연 인코더 2채널",
            "12틱 실행 후 join",
            "채널별 AccessUnit 수 = 승인 세트 수");
    Rig rig;
    Plan plan;
    plan.keep_events = true;
    for (auto& encoder : plan.encoders) encoder.delay_frames = 3;
    {
        sv::Session session(rig.config(12), "s2", rig.resources(plan), rig.clock, rig.board);
        session.start();
        ASSERT_TRUE(sv::test::eventually([&] { return session.finished(); }));
        EXPECT_NO_THROW(session.join());
    }
    std::lock_guard<std::mutex> lock(rig.log->mutex);
    std::uint64_t accepted = 0;
    for (const auto& set : rig.log->sets) accepted += set.accepted() ? 1U : 0U;
    ASSERT_EQ(rig.log->unit_ids.size(), kChannels);
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        EXPECT_EQ(rig.log->unit_ids[ch].size(), accepted) << "channel " << ch << " lost delayed units";
    }
}

TEST(Session, RequestStopDrainsAndFinalizes) {
    SV_SPEC("REQ-3.2,REQ-3.3", "INV-5,INV-6", "request_stop은 drain 후 확정",
            "실행 중 Session",
            "request_stop 2회 후 join",
            "finish 1회, abort 0회, 자원 누수 없음");
    Rig rig;
    {
        sv::Session session(rig.config(), "s3", rig.resources(Plan{}), rig.clock, rig.board);
        session.start();
        ASSERT_TRUE(sv::test::eventually([&] { return rig.sink_count(&sv::test::SinkLog::set_records) >= 3; }));
        session.request_stop();
        session.request_stop();
        ASSERT_TRUE(sv::test::eventually([&] { return session.finished(); }));
        EXPECT_NO_THROW(session.join());
    }
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::finishes), 1U);
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::aborts), 0U);
    EXPECT_EQ(rig.counter->live.load(), 0);
}

TEST(Session, AbortAllNeverFinalizes) {
    SV_SPEC("REQ-3.3,REQ-3.6", "INV-5,INV-6", "abort_all은 확정하지 않음",
            "실행 중 Session",
            "abort_all_noexcept 후 join",
            "finish 0회, 자원 누수 없음");
    Rig rig;
    {
        sv::Session session(rig.config(), "s4", rig.resources(Plan{}), rig.clock, rig.board);
        session.start();
        ASSERT_TRUE(sv::test::eventually([&] { return rig.sink_count(&sv::test::SinkLog::set_records) >= 2; }));
        session.abort_all_noexcept();
        ASSERT_TRUE(sv::test::eventually([&] { return session.finished(); }));
        try {
            session.join();
        } catch (const std::exception&) {
        }
    }
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::finishes), 0U);
    EXPECT_EQ(rig.counter->live.load(), 0);
}

struct SessionFault {
    const char* name;
    Plan (*make)();
    const char* message;
};

class SessionFailure : public ::testing::TestWithParam<SessionFault> {};

TEST_P(SessionFailure, JoinRethrowsStageFailureWithoutFinalizing) {
    SV_SPEC("REQ-3.6", "INV-5,INV-6", "단계 장애는 join에서 재전파되고 확정 안 됨",
            "capture·encoder·sensor·storage 중 한 단계 예외",
            "start 후 종료·join",
            "주입 메시지가 재전파되고 finish 0회, 자원 누수 없음");
    Rig rig;
    const SessionFault& fault = GetParam();
    {
        sv::Session session(rig.config(), "sf", rig.resources(fault.make()), rig.clock, rig.board);
        session.start();
        ASSERT_TRUE(sv::test::eventually([&] { return session.finished(); })) << "stage failure hung";
        bool rethrown = false;
        try {
            session.join();
        } catch (const std::exception& error) {
            rethrown = true;
            EXPECT_NE(std::string(error.what()).find(fault.message), std::string::npos) << error.what();
        }
        EXPECT_TRUE(rethrown);
    }
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::finishes), 0U) << "failed run was finalized";
    EXPECT_EQ(rig.counter->live.load(), 0);
}

INSTANTIATE_TEST_SUITE_P(
    Stages, SessionFailure,
    ::testing::Values(
        SessionFault{"Capture",
                     [] {
                         Plan p;
                         p.video[1].throw_at_tick = 3;
                         return p;
                     },
                     "injected capture failure"},
        SessionFault{"Encoder",
                     [] {
                         Plan p;
                         p.encoders[0].throw_at_job = 0;
                         return p;
                     },
                     "injected encoder failure"},
        SessionFault{"Sensor",
                     [] {
                         Plan p;
                         p.sensor.throw_at_sample = 2;
                         return p;
                     },
                     "injected sensor failure"},
        SessionFault{"Storage",
                     [] {
                         Plan p;
                         p.sink_failure = sv::test::FailingSinkSpec{sv::test::SinkFailPoint::Write, 1, {}};
                         return p;
                     },
                     "injected sink failure"}),
    [](const ::testing::TestParamInfo<SessionFault>& param_info) {
        return std::string(param_info.param.name);
    });

// ---------------------------------------------------------------------------------------
// Controller: transition table
// ---------------------------------------------------------------------------------------

TEST(Controller, StartsIdle) {
    SV_SPEC("REQ-3.5", "", "Controller 초기 상태 idle",
            "새 Controller",
            "poll",
            "idle 유지, 팩토리 호출 없음");
    Rig rig;
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    EXPECT_EQ(controller.state(), CollectorState::Idle);
    controller.poll();
    EXPECT_EQ(controller.state(), CollectorState::Idle);
    EXPECT_EQ(rig.factory_calls.load(), 0);
}

TEST(Controller, IdleStartRunningStopIdle) {
    SV_SPEC("REQ-3.5", "INV-7", "idle→running→idle 전이",
            "새 Controller",
            "start, 중복 start, stop, 중복 stop",
            "running 중 start·idle 중 stop은 무시, 팩토리 1회, finish 1회, 자원 누수 없음");
    Rig rig;
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    controller.start();
    ASSERT_TRUE(settle_to(controller, CollectorState::Running));
    EXPECT_EQ(rig.board.snapshot().state, CollectorState::Running);
    const std::string run_id = rig.board.snapshot().run_id;
    EXPECT_FALSE(run_id.empty());

    controller.start(); // Running + start is a no-op
    poll_n(controller, 5);
    EXPECT_EQ(controller.state(), CollectorState::Running);
    EXPECT_EQ(rig.factory_calls.load(), 1);
    EXPECT_EQ(rig.board.snapshot().run_id, run_id);

    controller.stop();
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
    EXPECT_EQ(rig.board.snapshot().state, CollectorState::Idle);
    EXPECT_EQ(rig.counter->live.load(), 0);
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::finishes), 1U);

    controller.stop(); // Idle + stop is a no-op
    poll_n(controller, 5);
    EXPECT_EQ(controller.state(), CollectorState::Idle);
    EXPECT_EQ(rig.factory_calls.load(), 1);
}

TEST(Controller, NormalEofReturnsToIdleWithoutError) {
    SV_SPEC("REQ-3.5", "", "정상 EOF는 오류 없이 idle",
            "5틱에서 EOF인 소스",
            "start 후 poll",
            "idle, last_error 없음, finish 1회");
    Rig rig;
    Plan plan;
    for (auto& video : plan.video) video.eof_at_tick = 5;
    rig.set_plan(plan);
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    controller.start();
    ASSERT_TRUE(poll_until(controller, [](CollectorState s) { return s == CollectorState::Idle; }));
    EXPECT_FALSE(rig.board.snapshot().last_error.has_value());
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::finishes), 1U);
    EXPECT_EQ(rig.counter->live.load(), 0);
}

TEST(Controller, TickLimitReturnsToIdle) {
    SV_SPEC("REQ-3.5", "", "틱 한도 도달 시 idle",
            "max_sets=8",
            "start 후 poll",
            "idle, SetRecord 8개");
    Rig rig;
    sv::Controller controller(rig.config(8), rig.factory(), rig.clock, rig.board);
    controller.start();
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::set_records), 8U);
}

TEST(Controller, RunningFailureThenRestartThenStop) {
    SV_SPEC("REQ-3.5,REQ-3.6", "INV-7", "실행 중 장애 후 재시작",
            "tick 3에 capture 예외",
            "start→failed, 정상 계획으로 start→stop",
            "failed와 last_error 보고, 재시작마다 팩토리 새 호출, 최종 idle·누수 없음");
    Rig rig;
    Plan failing;
    failing.video[0].throw_at_tick = 3;
    rig.set_plan(failing);
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    start_quietly(controller);
    ASSERT_TRUE(settle_to(controller, CollectorState::Failed));
    EXPECT_EQ(rig.board.snapshot().state, CollectorState::Failed);
    EXPECT_TRUE(contains(rig.board.snapshot().last_error, "injected capture failure"))
        << rig.board.snapshot().last_error.value_or("<none>");

    rig.set_plan(Plan{}); // failed --start--> starting --> running with a new session
    controller.start();
    ASSERT_TRUE(settle_to(controller, CollectorState::Running));
    EXPECT_EQ(rig.factory_calls.load(), 2) << "each start must call the factory anew";
    controller.stop();
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
    EXPECT_EQ(rig.counter->live.load(), 0);
}

TEST(Controller, FailedStopGoesIdle) {
    SV_SPEC("REQ-3.5", "", "failed 상태에서 stop은 idle",
            "팩토리 예외",
            "start 후 stop",
            "failed(last_error 포함) 후 idle");
    Rig rig;
    Plan failing;
    failing.throw_in_factory = true;
    rig.set_plan(failing);
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    start_quietly(controller);
    ASSERT_TRUE(settle_to(controller, CollectorState::Failed));
    EXPECT_TRUE(contains(rig.board.snapshot().last_error, "injected factory failure"));
    stop_quietly(controller);
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
}

TEST(Controller, StopWhileStartingCancels) {
    SV_SPEC("REQ-3.5,REQ-3.6", "INV-6,INV-7", "starting 중 stop은 취소",
            "팩토리가 게이트에서 대기",
            "다른 스레드가 stop 명령 제출 후 게이트 개방",
            "idle로 정착, 자원 누수 없음");
    Rig rig;
    auto gate = std::make_shared<sv::test::Gate>();
    Plan plan;
    plan.factory_gate = gate;
    rig.set_plan(plan);
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    std::thread other([&] {
        if (gate->await_entered(1)) {
            EXPECT_TRUE(controller.submit(sv::Command{"stop-early", sv::Action::Stop, std::nullopt}));
        }
        gate->open();
    });
    start_quietly(controller);
    other.join();
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
    poll_n(controller, 5);
    EXPECT_EQ(controller.state(), CollectorState::Idle);
    EXPECT_EQ(rig.counter->live.load(), 0);
}

// ---------------------------------------------------------------------------------------
// Controller: commands
// ---------------------------------------------------------------------------------------

TEST(ControllerCommands, DuplicateStartAfterStopIsIgnored) {
    SV_SPEC("REQ-3.5", "INV-7", "start(A)→stop(B)→start(A) 재전달 무시",
            "명령 A·B 제출",
            "재전달 start(A) 후 poll",
            "idle 유지, 팩토리 1회");
    Rig rig;
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    EXPECT_TRUE(controller.submit(sv::Command{"A", sv::Action::Start, std::nullopt}));
    ASSERT_TRUE(settle_to(controller, CollectorState::Running));
    EXPECT_EQ(rig.board.snapshot().last_command_id, std::optional<std::string>("A"));
    EXPECT_TRUE(rig.board.snapshot().last_command_result.has_value());

    EXPECT_TRUE(controller.submit(sv::Command{"B", sv::Action::Stop, std::nullopt}));
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
    EXPECT_EQ(rig.board.snapshot().last_command_id, std::optional<std::string>("B"));

    static_cast<void>(controller.submit(sv::Command{"A", sv::Action::Start, std::nullopt}));
    poll_n(controller, 20);
    EXPECT_EQ(controller.state(), CollectorState::Idle) << "redelivered start(A) restarted the run";
    EXPECT_EQ(rig.factory_calls.load(), 1);
}

TEST(ControllerCommands, OnlyTargetCollectorStartsAndRequiresTargetForStop) {
    SV_SPEC("REQ-3.5", "", "Collector routing", "Two collectors", "Submit start and stop", "Only target acts");
    Rig east;
    Rig west;
    auto cfg = east.config();
    east.board.update([](sv::StatusSnapshot& status) { status.collector_id = "east"; });
    cfg.network.require_target_collector_id = true;
    sv::Controller first(cfg, east.factory(), east.clock, east.board);
    west.board.update([](sv::StatusSnapshot& status) { status.collector_id = "west"; });
    sv::Controller second(cfg, west.factory(), west.clock, west.board);

    const sv::Command start{"A", sv::Action::Start, 7, "east"};
    ASSERT_TRUE(first.submit(start));
    ASSERT_TRUE(second.submit(start));
    first.poll();
    second.poll();
    ASSERT_EQ(first.state(), CollectorState::Running);
    EXPECT_EQ(second.state(), CollectorState::Idle);
    EXPECT_EQ(west.factory_calls.load(), 0);
    EXPECT_EQ(west.board.snapshot().last_command_result, "ignored_target_collector");

    ASSERT_TRUE(first.submit({"B", sv::Action::Stop, 7}));
    first.poll();
    EXPECT_EQ(first.state(), CollectorState::Running);
    EXPECT_EQ(east.board.snapshot().last_command_result, "rejected_missing_target_collector");
    ASSERT_TRUE(first.submit({"B", sv::Action::Stop, 7, "east"}));
    first.poll();
    EXPECT_EQ(first.state(), CollectorState::Idle);
}

TEST(ControllerCommands, DisabledRemoteControlAllowsLocalRecording) {
    SV_SPEC("REQ-3.5", "", "Local control", "Remote disabled", "Submit stop", "Local session continues");
    Rig rig;
    auto cfg = rig.config();
    cfg.network.remote_control_enabled = false;
    sv::Controller controller(cfg, rig.factory(), rig.clock, rig.board);
    controller.start();
    EXPECT_FALSE(controller.submit({"A", sv::Action::Stop, 7, cfg.collector_id}));
    controller.poll();
    EXPECT_EQ(controller.state(), CollectorState::Running);
    controller.stop();
    EXPECT_EQ(controller.state(), CollectorState::Idle);
}

TEST(ControllerCommands, TargetBootSequenceAbsentMatchingMismatching) {
    SV_SPEC("REQ-3.5", "", "target_boot_seq 없음·일치·불일치 구분",
            "boot_seq 7 보드",
            "boot 8 start, boot 7 start, boot 6 stop, 무지정 stop·start",
            "불일치는 거부 결과만 기록, 일치·무지정은 적용, 팩토리 2회");
    Rig rig; // board boot_seq is 7
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);

    EXPECT_TRUE(controller.submit(sv::Command{"C", sv::Action::Start, std::uint64_t{8}}));
    poll_n(controller, 20);
    EXPECT_EQ(controller.state(), CollectorState::Idle) << "start for another boot was applied";
    EXPECT_EQ(rig.factory_calls.load(), 0);
    const auto rejected = rig.board.snapshot();
    EXPECT_EQ(rejected.last_command_id, std::optional<std::string>("C"));
    ASSERT_TRUE(rejected.last_command_result.has_value());

    EXPECT_TRUE(controller.submit(sv::Command{"D", sv::Action::Start, std::uint64_t{7}}));
    ASSERT_TRUE(settle_to(controller, CollectorState::Running));
    const auto accepted = rig.board.snapshot();
    EXPECT_EQ(accepted.last_command_id, std::optional<std::string>("D"));
    ASSERT_TRUE(accepted.last_command_result.has_value());
    EXPECT_NE(*accepted.last_command_result, *rejected.last_command_result);

    EXPECT_TRUE(controller.submit(sv::Command{"E", sv::Action::Stop, std::uint64_t{6}}));
    poll_n(controller, 20);
    EXPECT_EQ(controller.state(), CollectorState::Running) << "stop for another boot was applied";

    EXPECT_TRUE(controller.submit(sv::Command{"F", sv::Action::Stop, std::nullopt}));
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));

    EXPECT_TRUE(controller.submit(sv::Command{"G", sv::Action::Start, std::nullopt}));
    ASSERT_TRUE(settle_to(controller, CollectorState::Running));
    controller.stop();
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
    EXPECT_EQ(rig.factory_calls.load(), 2);
}

TEST(ControllerCommands, SubmitFromManyThreadsIsSafe) {
    SV_SPEC("REQ-3.5,REQ-3.6", "", "다중 스레드 submit 안전",
            "4개 스레드가 start/stop 10회씩 제출",
            "poll 200회 후 stop",
            "idle, 누수·TSan 경고 없음");
    Rig rig;
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    std::vector<std::thread> senders;
    senders.reserve(4);
    for (int t = 0; t < 4; ++t) {
        senders.emplace_back([&controller, t] {
            for (int i = 0; i < 10; ++i) {
                const auto action = (i % 2 == 0) ? sv::Action::Start : sv::Action::Stop;
                static_cast<void>(controller.submit(
                    sv::Command{"t" + std::to_string(t) + "-" + std::to_string(i), action, std::nullopt}));
            }
        });
    }
    for (auto& sender : senders) sender.join();
    poll_n(controller, 200);
    controller.stop();
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
    EXPECT_EQ(rig.counter->live.load(), 0);
}

// ---------------------------------------------------------------------------------------
// Controller: 100 restarts leave no state behind
// ---------------------------------------------------------------------------------------

TEST(ControllerRestart, HundredStartStopCyclesAreClean) {
    SV_SPEC("REQ-3.5,REQ-3.6", "INV-7", "start/stop 100회 무오염 재시작",
            "Controller와 계수형 가짜 자원",
            "start→running→stop→idle 100회",
            "run_id 100개 고유, 팩토리 100회, 생성 자원 수 정확, 누수 0, 프로세스 식별·카운터 보존");
    Rig rig;
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);
    std::set<std::string> run_ids;
    constexpr int kCycles = 100;
    for (int cycle = 0; cycle < kCycles; ++cycle) {
        controller.start();
        ASSERT_TRUE(settle_to(controller, CollectorState::Running)) << "cycle " << cycle;
        run_ids.insert(rig.board.snapshot().run_id);
        controller.stop();
        ASSERT_TRUE(settle_to(controller, CollectorState::Idle)) << "cycle " << cycle;
        ASSERT_EQ(rig.counter->live.load(), 0) << "resources leaked in cycle " << cycle;
        rig.clock.advance(1s);
    }
    EXPECT_EQ(run_ids.size(), static_cast<std::size_t>(kCycles)) << "run ids must be unique";
    EXPECT_EQ(rig.factory_calls.load(), kCycles);
    EXPECT_EQ(rig.counter->created.load(), kCycles * kComponentsPerRun);
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::finishes), static_cast<std::uint64_t>(kCycles));
    EXPECT_EQ(rig.sink_count(&sv::test::SinkLog::aborts), 0U);
    const auto status = rig.board.snapshot();
    EXPECT_EQ(status.boot_seq, 7U) << "process identity must survive restarts";
    EXPECT_EQ(status.collector_id, "sv-test");
    EXPECT_EQ(status.http_failures, 5U) << "process counters must survive restarts";
    EXPECT_EQ(status.state, CollectorState::Idle);
}

// ---------------------------------------------------------------------------------------
// Controller: exception injection matrix
// (capture, encoder, sensor, storage) x (init, run, shutdown) + concurrent + recovery
// ---------------------------------------------------------------------------------------

namespace {

enum class Component { Capture, Encoder, Sensor, Storage, CaptureAndEncoder };
enum class Phase { Init, Run, Shutdown };
// What the phase must produce. Settle: no hang, ends Idle or Failed, never stuck.
enum class Expect { FailedAfterStart, FailedAfterStop, NotFailedThenIdle, Settle };

struct FaultCase {
    const char* name;
    Component component;
    Phase phase;
    Expect expect;
    const char* message;
};

Plan plan_for(const FaultCase& fault) {
    Plan plan;
    switch (fault.component) {
    case Component::Capture:
        if (fault.phase == Phase::Init) plan.video[0].throw_on_construct = true;
        if (fault.phase == Phase::Run) plan.video[0].throw_at_tick = 3;
        if (fault.phase == Phase::Shutdown) plan.video[0].error_after_stop = true;
        break;
    case Component::Encoder:
        if (fault.phase == Phase::Init) plan.encoders[1].throw_on_construct = true;
        if (fault.phase == Phase::Run) plan.encoders[1].throw_at_job = 2;
        if (fault.phase == Phase::Shutdown) plan.encoders[1].throw_on_flush = true;
        break;
    case Component::Sensor:
        if (fault.phase == Phase::Init) plan.sensor.throw_on_construct = true;
        if (fault.phase == Phase::Run) plan.sensor.throw_at_sample = 2;
        if (fault.phase == Phase::Shutdown) plan.sensor.eof_at_sample = 1; // sensor stream ends
        break;
    case Component::Storage:
        if (fault.phase == Phase::Init) plan.sink_factory_throws = true;
        if (fault.phase == Phase::Run) {
            plan.sink_failure = sv::test::FailingSinkSpec{sv::test::SinkFailPoint::Write, 1, {}};
        }
        if (fault.phase == Phase::Shutdown) {
            plan.sink_failure = sv::test::FailingSinkSpec{sv::test::SinkFailPoint::Close, 1, {}};
        }
        break;
    case Component::CaptureAndEncoder:
        plan.video[0].throw_at_tick = 3;
        plan.encoders[1].throw_at_job = 2;
        break;
    }
    return plan;
}

} // namespace

class ControllerFaultMatrix : public ::testing::TestWithParam<FaultCase> {};

TEST_P(ControllerFaultMatrix, FailsCleanlyAndRecovers) {
    SV_SPEC("REQ-3.5,REQ-3.6", "INV-5,INV-7", "장애 주입 매트릭스 후 정상 복구",
            "(capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애",
            "start/stop 후 정상 계획으로 재시작",
            "기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음");
    const FaultCase& fault = GetParam();
    Rig rig;
    rig.set_plan(plan_for(fault));
    sv::Controller controller(rig.config(), rig.factory(), rig.clock, rig.board);

    start_quietly(controller);
    switch (fault.expect) {
    case Expect::FailedAfterStart:
        ASSERT_TRUE(settle_to(controller, CollectorState::Failed)) << fault.name;
        EXPECT_TRUE(contains(rig.board.snapshot().last_error, fault.message))
            << rig.board.snapshot().last_error.value_or("<none>");
        break;
    case Expect::FailedAfterStop:
        ASSERT_TRUE(settle_to(controller, CollectorState::Running)) << fault.name;
        stop_quietly(controller);
        ASSERT_TRUE(settle_to(controller, CollectorState::Failed)) << fault.name;
        EXPECT_TRUE(contains(rig.board.snapshot().last_error, fault.message))
            << rig.board.snapshot().last_error.value_or("<none>");
        break;
    case Expect::NotFailedThenIdle:
        poll_n(controller, 50);
        EXPECT_NE(controller.state(), CollectorState::Failed) << "sensor EOF is not a failure";
        stop_quietly(controller);
        ASSERT_TRUE(settle_to(controller, CollectorState::Idle)) << fault.name;
        break;
    case Expect::Settle:
        ASSERT_TRUE(poll_until(controller, [](CollectorState s) {
            return s == CollectorState::Running || settled(s);
        }));
        stop_quietly(controller);
        ASSERT_TRUE(poll_until(controller, settled)) << fault.name;
        if (controller.state() == CollectorState::Failed) {
            EXPECT_TRUE(rig.board.snapshot().last_error.has_value());
        }
        break;
    }
    EXPECT_EQ(rig.board.snapshot().state, controller.state());

    // Recovery: a healthy factory brings the same controller back to Running and Idle.
    rig.set_plan(Plan{});
    controller.start();
    ASSERT_TRUE(settle_to(controller, CollectorState::Running)) << "no recovery after " << fault.name;
    controller.stop();
    ASSERT_TRUE(settle_to(controller, CollectorState::Idle));
    EXPECT_EQ(rig.counter->live.load(), 0) << "resources leaked after " << fault.name;
}

INSTANTIATE_TEST_SUITE_P(
    Matrix, ControllerFaultMatrix,
    ::testing::Values(
        FaultCase{"CaptureInit", Component::Capture, Phase::Init, Expect::FailedAfterStart,
                  "injected capture failure"},
        FaultCase{"CaptureRun", Component::Capture, Phase::Run, Expect::FailedAfterStart,
                  "injected capture failure"},
        FaultCase{"CaptureShutdown", Component::Capture, Phase::Shutdown, Expect::Settle,
                  "injected capture failure"},
        FaultCase{"EncoderInit", Component::Encoder, Phase::Init, Expect::FailedAfterStart,
                  "injected encoder failure"},
        FaultCase{"EncoderRun", Component::Encoder, Phase::Run, Expect::FailedAfterStart,
                  "injected encoder failure"},
        FaultCase{"EncoderShutdown", Component::Encoder, Phase::Shutdown, Expect::FailedAfterStop,
                  "injected encoder failure"},
        FaultCase{"SensorInit", Component::Sensor, Phase::Init, Expect::FailedAfterStart,
                  "injected sensor failure"},
        FaultCase{"SensorRun", Component::Sensor, Phase::Run, Expect::FailedAfterStart,
                  "injected sensor failure"},
        FaultCase{"SensorShutdown", Component::Sensor, Phase::Shutdown, Expect::NotFailedThenIdle,
                  "injected sensor failure"},
        FaultCase{"StorageInit", Component::Storage, Phase::Init, Expect::FailedAfterStart,
                  "injected sink init failure"},
        FaultCase{"StorageRun", Component::Storage, Phase::Run, Expect::FailedAfterStart,
                  "injected sink failure"},
        FaultCase{"StorageShutdown", Component::Storage, Phase::Shutdown, Expect::FailedAfterStop,
                  "injected sink failure"},
        FaultCase{"ConcurrentCaptureAndEncoder", Component::CaptureAndEncoder, Phase::Run,
                  Expect::FailedAfterStart, "injected"}),
    [](const ::testing::TestParamInfo<FaultCase>& param_info) {
        return std::string(param_info.param.name);
    });

// ---------------------------------------------------------------------------------------
// StatusReporter with a fake clock: boot H0, absolute 25 s grid, skipped deadlines
// ---------------------------------------------------------------------------------------

TEST(StatusReporter, BootReportThenAbsoluteGrid) {
    SV_SPEC("REQ-3.4", "", "부팅 H0 후 25s 절대 격자",
            "수동 FakeClock과 가짜 HTTP",
            "24s·1s·60s 전진",
            "t0, t0+25s, t0+85s에 보고, 다음 마감은 20s 하한으로 t0+125s, status_seq 증가");
    sv::test::FakeClock clock(sv::test::WaitMode::Manual);
    sv::StatusBoard board(initial_status());
    sv::test::FakeHttpClient http(&clock);
    sv::StatusReporter reporter(board, http, clock);
    const sv::TimePoint t0 = clock.start();

    reporter.start();
    ASSERT_TRUE(http.wait_for_calls(1)) << "no H0 at boot";
    EXPECT_EQ(http.calls()[0].at, t0);
    ASSERT_TRUE(clock.await_blocked_on(t0 + 25s)) << "first periodic deadline is not boot + 25 s";

    clock.advance(24s);
    EXPECT_EQ(http.call_count(), 1U);
    clock.advance(1s);
    ASSERT_TRUE(http.wait_for_calls(2));
    EXPECT_EQ(http.calls()[1].at, t0 + 25s);
    ASSERT_TRUE(clock.await_blocked_on(t0 + 50s));

    // Jump past two deadlines (50 s, 75 s) to t0 + 85 s: one report fires at 85 s.
    // The next grid slot (100 s) is only 15 s after actual start (< 20 s minimum interval),
    // so StatusReporter enforces the 20 s floor and schedules t0 + 125 s instead.
    clock.advance(60s);
    ASSERT_TRUE(http.wait_for_calls(3));
    EXPECT_EQ(http.calls()[2].at, t0 + 85s);
    ASSERT_TRUE(clock.await_blocked_on(t0 + 125s))
        << "missed deadlines must be skipped and minimum 20 s spacing enforced";
    EXPECT_EQ(http.call_count(), 3U);

    const auto calls = http.calls();
    for (std::size_t i = 1; i < calls.size(); ++i) {
        EXPECT_LT(calls[i - 1].status_seq, calls[i].status_seq);
    }
    reporter.stop();
}

TEST(StatusReporter, FailuresAreCountedAndScheduleStaysOnGrid) {
    SV_SPEC("REQ-3.4,REQ-3.6", "", "HTTP 실패 계수와 격자 유지",
            "timeout·5xx·성공 순 응답, timeout은 4s 소모",
            "21s·25s 전진",
            "실패 2회 누적, 격자 이동 없음, 파이프라인 상태 불변");
    sv::test::FakeClock clock(sv::test::WaitMode::Manual);
    sv::StatusSnapshot initial = initial_status();
    initial.http_failures = 0;
    sv::StatusBoard board(initial);
    sv::test::FakeHttpClient http(&clock);
    http.enqueue({sv::test::HttpOutcome::Timeout, sv::test::HttpOutcome::ServerError,
                  sv::test::HttpOutcome::Success});
    // A timeout consumes the 4 s total budget of fake time inside post().
    http.set_on_call([&clock](const sv::test::HttpCall& call) {
        if (call.outcome == sv::test::HttpOutcome::Timeout) clock.advance(4s);
    });
    sv::StatusReporter reporter(board, http, clock);
    const sv::TimePoint t0 = clock.start();

    reporter.start();
    ASSERT_TRUE(http.wait_for_calls(1));
    ASSERT_TRUE(sv::test::eventually([&] { return board.snapshot().http_failures == 1; }));
    ASSERT_TRUE(clock.await_blocked_on(t0 + 25s)) << "a slow request must not shift the grid";

    clock.advance(21s);
    ASSERT_TRUE(http.wait_for_calls(2));
    ASSERT_TRUE(sv::test::eventually([&] { return board.snapshot().http_failures == 2; }));
    ASSERT_TRUE(clock.await_blocked_on(t0 + 50s));

    clock.advance(25s);
    ASSERT_TRUE(http.wait_for_calls(3));
    ASSERT_TRUE(clock.await_blocked_on(t0 + 75s));
    EXPECT_EQ(board.snapshot().http_failures, 2U) << "a success must not count as a failure";
    EXPECT_EQ(http.calls()[2].http_failures, 2U) << "the failure counter is reported upstream";
    EXPECT_EQ(board.snapshot().state, CollectorState::Idle) << "HTTP failures must not touch the pipeline";
    reporter.stop();
}

TEST(StatusReporter, ThrowingClientDoesNotStopReporting) {
    SV_SPEC("REQ-3.4,REQ-3.6", "", "예외 클라이언트도 보고 지속",
            "첫 post에서 예외",
            "25s 전진",
            "다음 격자에서 두 번째 post 호출");
    sv::test::FakeClock clock(sv::test::WaitMode::Manual);
    sv::StatusBoard board(initial_status());
    sv::test::FakeHttpClient http(&clock);
    http.enqueue({sv::test::HttpOutcome::Throw});
    sv::StatusReporter reporter(board, http, clock);
    const sv::TimePoint t0 = clock.start();
    reporter.start();
    ASSERT_TRUE(http.wait_for_calls(1));
    ASSERT_TRUE(clock.await_blocked_on(t0 + 25s));
    clock.advance(25s);
    ASSERT_TRUE(http.wait_for_calls(2));
    reporter.stop();
}

TEST(StatusReporter, BootReportIsSentOnceAcrossSessions) {
    SV_SPEC("REQ-3.4", "", "부팅 보고는 세션과 무관하게 1회",
            "세션 3회 시작·종료 상태 변경",
            "10s·15s 전진",
            "추가 부팅 보고 없이 25s에 최신 run_id 보고");
    sv::test::FakeClock clock(sv::test::WaitMode::Manual);
    sv::StatusBoard board(initial_status());
    sv::test::FakeHttpClient http(&clock);
    sv::StatusReporter reporter(board, http, clock);
    const sv::TimePoint t0 = clock.start();
    reporter.start();
    ASSERT_TRUE(http.wait_for_calls(1));
    ASSERT_TRUE(clock.await_blocked_on(t0 + 25s));

    // Sessions come and go on the board; none of them triggers another boot report.
    for (int i = 0; i < 3; ++i) {
        board.update([i](sv::StatusSnapshot& s) {
            s.state = CollectorState::Running;
            s.run_id = "r" + std::to_string(i);
        });
        board.update([](sv::StatusSnapshot& s) { s.state = CollectorState::Idle; });
    }
    clock.advance(10s);
    ASSERT_TRUE(clock.await_blocked_on(t0 + 25s));
    EXPECT_EQ(http.call_count(), 1U);

    clock.advance(15s);
    ASSERT_TRUE(http.wait_for_calls(2));
    EXPECT_EQ(http.calls()[1].run_id, "r2") << "periodic report must carry the latest snapshot";
    reporter.stop();
}

TEST(StatusReporter, StopInterruptsWaitAndEndsReporting) {
    SV_SPEC("REQ-3.4,REQ-3.6", "INV-6", "stop이 대기를 깨우고 보고 종료",
            "H0 후 대기 중인 reporter",
            "stop 2회 후 100s 전진",
            "추가 보고 없음");
    sv::test::FakeClock clock(sv::test::WaitMode::Manual);
    sv::StatusBoard board(initial_status());
    sv::test::FakeHttpClient http(&clock);
    {
        sv::StatusReporter reporter(board, http, clock);
        reporter.start();
        ASSERT_TRUE(http.wait_for_calls(1));
        ASSERT_TRUE(clock.await_blocked(1));
        reporter.stop();
        reporter.stop();
    }
    clock.advance(100s);
    EXPECT_EQ(http.call_count(), 1U);
}
