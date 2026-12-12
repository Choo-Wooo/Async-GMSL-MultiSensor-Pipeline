// Behavioural (interaction) contracts verified with GoogleMock.
//
// State-based tests elsewhere check what a run produced. These tests check how the core
// talks to its collaborators: call order, call counts and calls that must never happen.
// StrictMock turns every unplanned call into a failure.

#include "sv/controller.hpp"
#include "sv/interfaces.hpp"
#include "sv/session.hpp"
#include "sv/status.hpp"
#include "sv/status_reporter.hpp"

#include "fake_clock.hpp"
#include "fake_sources.hpp"
#include "spec_doc.hpp"
#include "test_support.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace std::chrono_literals;
using ::testing::_;
using ::testing::AnyNumber;
using ::testing::AtLeast;
using ::testing::DoAll;
using ::testing::Invoke;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::Sequence;
using ::testing::StrictMock;

namespace {

// ---------------------------------------------------------------------------------------
// Mocks of the sv_core collaborator interfaces
// ---------------------------------------------------------------------------------------

class MockEncoder : public sv::IEncoder {
public:
    MOCK_METHOD(std::vector<sv::AccessUnit>, encode, (sv::EncodeJob job), (override));
    MOCK_METHOD(std::vector<sv::AccessUnit>, flush, (), (override));
};

class MockSegmentSink : public sv::ISegmentSink {
public:
    MOCK_METHOD(void, write, (sv::WriteEvent event), (override));
    MOCK_METHOD(void, finish, (), (override));
    MOCK_METHOD(void, abort, (), (noexcept, override));
};

class MockHttpClient : public sv::IHttpClient {
public:
    MOCK_METHOD(bool, post, (const sv::StatusSnapshot& status), (override));
};

class MockMqttClient : public sv::IMqttClient {
public:
    MOCK_METHOD(void, start, (sv::CommandHandler handler), (override));
    MOCK_METHOD(bool, publish, (const sv::StatusSnapshot& status), (override));
    MOCK_METHOD(void, stop, (), (noexcept, override));
};

// Session owns its sink. The mock stays with the test so expectations can be set before
// start() and verified after the session is gone.
class ForwardingSink final : public sv::ISegmentSink {
public:
    explicit ForwardingSink(sv::ISegmentSink& target) : target_(target) {}
    void write(sv::WriteEvent event) override { target_.write(std::move(event)); }
    void finish() override { target_.finish(); }
    void abort() noexcept override { target_.abort(); }

private:
    sv::ISegmentSink& target_;
};

[[nodiscard]] sv::SinkFactory forward_to(sv::ISegmentSink& sink) {
    return [&sink](const sv::Config&, sv::RunInfo, sv::CommitHandler) -> std::unique_ptr<sv::ISegmentSink> {
        return std::make_unique<ForwardingSink>(sink);
    };
}

// One access unit per job, like an encoder without lookahead.
[[nodiscard]] std::vector<sv::AccessUnit> encode_one(const sv::EncodeJob& job) {
    sv::AccessUnit unit;
    unit.info = job.frame.info;
    unit.segment_id = job.segment_id;
    unit.output_pts = static_cast<std::int64_t>(job.frame.info.set_id);
    unit.keyframe = true;
    unit.bytes = {0, 0, 0, 1, 0x65, 0x88};
    return {std::move(unit)};
}

[[nodiscard]] auto encoder_end_of_stream(std::size_t channel) {
    return ::testing::Truly([channel](const sv::WriteEvent& event) {
        const auto* done = std::get_if<sv::SegmentDone>(&event);
        return done && done->producer == sv::Producer::Encoder && done->channel == channel &&
               done->segment_id == std::numeric_limits<std::uint64_t>::max();
    });
}

[[nodiscard]] sv::StatusSnapshot initial_status() {
    sv::StatusSnapshot status;
    status.collector_id = "sv-gmock";
    status.boot_seq = 7;
    return status;
}

[[nodiscard]] sv::test::FakeVideoScript simulation_script() {
    sv::test::FakeVideoScript script;
    script.traits.width = 64;
    script.traits.height = 48;
    script.traits.fps = 25.0;
    return script;
}

// Tallies sink traffic from the writer thread; read after join().
struct SinkTally {
    std::atomic<std::uint64_t> sets{0}, accepted{0}, units{0}, samples{0}, watermarks{0};
    void operator()(const sv::WriteEvent& event) {
        if (const auto* set = std::get_if<sv::SetRecord>(&event)) {
            sets.fetch_add(1);
            if (set->accepted()) accepted.fetch_add(1);
        } else if (std::holds_alternative<sv::AccessUnit>(event)) {
            units.fetch_add(1);
        } else if (std::holds_alternative<sv::SensorSample>(event)) {
            samples.fetch_add(1);
        } else {
            watermarks.fetch_add(1);
        }
    }
};

// A one-channel session whose only encoder and sink are strict mocks.
class MockedSessionRig {
public:
    [[nodiscard]] sv::Config config(std::optional<std::uint64_t> max_sets) const {
        sv::Config result = sv::test::make_test_config(tmp.path() / "out", 1);
        result.max_sets = max_sets;
        return result;
    }
    [[nodiscard]] sv::SessionResources resources(std::unique_ptr<sv::IEncoder> encoder,
                                                 sv::test::FakeVideoScript video) {
        sv::SessionResources result;
        result.sources.push_back(std::make_unique<sv::test::FakeVideoSource>(std::move(video)));
        result.encoders.push_back(std::move(encoder));
        result.sensor = std::make_unique<sv::test::FakeSensorSource>();
        result.sink_factory = forward_to(sink);
        return result;
    }

    sv::test::TempDir tmp{"gmock_session"};
    sv::test::FakeClock clock{sv::test::WaitMode::Quiescent};
    sv::StatusBoard board{initial_status()};
    StrictMock<MockSegmentSink> sink;
};

} // namespace

// ---------------------------------------------------------------------------------------
// Scenario 1: clean shutdown order encode -> flush -> encoder EOS watermark -> finish
// ---------------------------------------------------------------------------------------

TEST(GMockSessionInteraction, CleanShutdownOrdersEncodeFlushEndOfStreamThenFinish) {
    SV_SPEC("REQ-3.2,REQ-3.3", "INV-5,INV-6", "정상 종료 시 encode→flush→EOS 표지→finish 순서",
            "1채널 Session(max_sets=25), StrictMock 인코더와 StrictMock 세그먼트 싱크",
            "틱 한도까지 실행해 정상 drain 후 join",
            "encode 1회 이상 → flush 1회 → 인코더 EOS SegmentDone 1회 → finish 1회 순서가 "
            "지켜지고 abort는 0회, 기록된 AccessUnit 수는 승인 세트 수와 같음");
    constexpr std::uint64_t kSets = 25;
    MockedSessionRig rig;
    auto encoder = std::make_unique<StrictMock<MockEncoder>>();
    StrictMock<MockEncoder>& enc = *encoder;
    SinkTally tally;

    // Catch-all first: gmock prefers the most recently declared matching expectation.
    EXPECT_CALL(rig.sink, write(_)).Times(AnyNumber()).WillRepeatedly(Invoke(std::ref(tally)));
    EXPECT_CALL(rig.sink, abort()).Times(0);
    Sequence shutdown;
    EXPECT_CALL(enc, encode(_)).Times(AtLeast(1)).InSequence(shutdown).WillRepeatedly(Invoke(encode_one));
    EXPECT_CALL(enc, flush()).InSequence(shutdown).WillOnce(Return(std::vector<sv::AccessUnit>{}));
    EXPECT_CALL(rig.sink, write(encoder_end_of_stream(0))).InSequence(shutdown);
    EXPECT_CALL(rig.sink, finish()).InSequence(shutdown);

    {
        sv::Session session(rig.config(kSets), "gm-clean",
                            rig.resources(std::move(encoder), simulation_script()), rig.clock,
                            rig.board);
        session.start();
        ASSERT_TRUE(sv::test::eventually([&] { return session.finished(); })) << "session hung";
        EXPECT_NO_THROW(session.join());
    } // the session destroys the encoder mock, which verifies its expectations
    EXPECT_TRUE(::testing::Mock::VerifyAndClearExpectations(&rig.sink));

    EXPECT_EQ(tally.sets.load(), kSets) << "every planned tick yields one SetRecord";
    EXPECT_EQ(tally.units.load(), tally.accepted.load()) << "each accepted set yields one unit";
    SV_METRIC("planned_sets", kSets);
    SV_METRIC("accepted_sets", tally.accepted.load());
}

// ---------------------------------------------------------------------------------------
// Scenario 2: a stage failure aborts the sink and never finishes it
// ---------------------------------------------------------------------------------------

namespace {

enum class StageFault { EncoderThrows, SourceThrows };

[[nodiscard]] const char* to_string(StageFault fault) {
    return fault == StageFault::EncoderThrows ? "EncoderThrows" : "SourceThrows";
}

} // namespace

class GMockSessionFailure : public ::testing::TestWithParam<StageFault> {};

TEST_P(GMockSessionFailure, FailureAbortsSinkAndNeverFinishes) {
    SV_SPEC("REQ-3.2,REQ-3.3", "INV-5", "장애 시 finish() 금지·abort() 호출",
            "1채널 Session과 StrictMock 싱크, 인코더 또는 영상 소스에 예외 주입",
            "세션 실행 중 주입된 예외 발생 후 join",
            "finish()는 0회, abort()는 정확히 1회이며 abort 이후 write 없음, "
            "join()은 주입된 예외를 재전파");
    const StageFault fault = GetParam();
    MockedSessionRig rig;
    auto encoder = std::make_unique<StrictMock<MockEncoder>>();
    StrictMock<MockEncoder>& enc = *encoder;
    sv::test::FakeVideoScript video = simulation_script();
    std::string expected_message;

    if (fault == StageFault::EncoderThrows) {
        expected_message = "injected encoder failure";
        EXPECT_CALL(enc, encode(_))
            .WillOnce(::testing::Throw(std::runtime_error(expected_message)));
    } else {
        expected_message = "injected capture failure";
        video.throw_at_tick = 3;
        EXPECT_CALL(enc, encode(_)).Times(AnyNumber()).WillRepeatedly(Invoke(encode_one));
    }
    EXPECT_CALL(enc, flush()).Times(AnyNumber()).WillRepeatedly(Return(std::vector<sv::AccessUnit>{}));

    Sequence teardown;
    EXPECT_CALL(rig.sink, write(_)).Times(AnyNumber()).InSequence(teardown);
    EXPECT_CALL(rig.sink, abort()).Times(1).InSequence(teardown);
    EXPECT_CALL(rig.sink, finish()).Times(0);

    {
        // The tick limit only bounds a broken implementation; the fault ends the run first.
        sv::Session session(rig.config(200), "gm-fail",
                            rig.resources(std::move(encoder), std::move(video)), rig.clock,
                            rig.board);
        session.start();
        ASSERT_TRUE(sv::test::eventually([&] { return session.finished(); })) << "failure hung";
        bool rethrown = false;
        try {
            session.join();
        } catch (const std::exception& error) {
            rethrown = true;
            EXPECT_NE(std::string(error.what()).find(expected_message), std::string::npos)
                << error.what();
        }
        EXPECT_TRUE(rethrown) << "join() must rethrow the stage failure";
    }
    EXPECT_TRUE(::testing::Mock::VerifyAndClearExpectations(&rig.sink));
}

INSTANTIATE_TEST_SUITE_P(Stages, GMockSessionFailure,
                         ::testing::Values(StageFault::EncoderThrows, StageFault::SourceThrows),
                         [](const ::testing::TestParamInfo<StageFault>& param_info) {
                             return std::string(to_string(param_info.param));
                         });

// ---------------------------------------------------------------------------------------
// Scenario 3: StatusReporter H0 + absolute 25 s grid + 20 s floor, failures isolated
// ---------------------------------------------------------------------------------------

namespace {

struct Post {
    sv::TimePoint at{};
    std::uint64_t status_seq{}, http_failures{};
};

class PostLog {
public:
    explicit PostLog(const sv::IClock& clock) : clock_(clock) {}
    void operator()(const sv::StatusSnapshot& status) {
        std::lock_guard<std::mutex> lock(mutex_);
        posts_.push_back(Post{clock_.now(), status.status_seq, status.http_failures});
    }
    [[nodiscard]] bool await(std::size_t count) {
        return sv::test::eventually([&] { return size() >= count; });
    }
    [[nodiscard]] std::size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return posts_.size();
    }
    [[nodiscard]] std::vector<Post> posts() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return posts_;
    }

private:
    const sv::IClock& clock_;
    mutable std::mutex mutex_;
    std::vector<Post> posts_{};
};

} // namespace

TEST(GMockStatusReporterInteraction, BootReportAbsoluteGridAndFloorSurviveFailures) {
    SV_SPEC("REQ-3.4,REQ-3.6", "", "StatusReporter H0 + 25s 절대 격자 + 20s 하한",
            "수동 FakeClock과 StrictMock HTTP 클라이언트(false 반환, 예외, 성공 순서)",
            "부팅 후 25s·25s·35s·40s씩 시간을 전진",
            "post가 t0, t0+25s, t0+50s, t0+85s, t0+125s에 정확히 5회 호출되고 status_seq가 "
            "단조 증가하며 실패 2회가 http_failures에 누적되어도 다음 격자에서 계속 호출");
    sv::test::FakeClock clock(sv::test::WaitMode::Manual);
    sv::StatusBoard board(initial_status());
    StrictMock<MockHttpClient> http;
    PostLog log(clock);
    auto record = Invoke(std::ref(log));

    EXPECT_CALL(http, post(_))
        .Times(5)
        .WillOnce(DoAll(record, Return(false)))
        .WillOnce(DoAll(record, ::testing::Throw(std::runtime_error("injected http failure"))))
        .WillOnce(DoAll(record, Return(true)))
        .WillOnce(DoAll(record, Return(true)))
        .WillOnce(DoAll(record, Return(true)));

    const sv::TimePoint t0 = clock.start();
    sv::StatusReporter reporter(board, http, clock);
    reporter.start();
    ASSERT_TRUE(log.await(1)) << "no H0 at boot";
    ASSERT_TRUE(clock.await_blocked_on(t0 + 25s)) << "first periodic deadline is not boot + 25 s";

    clock.advance(25s);
    ASSERT_TRUE(log.await(2)) << "a false return stopped the cadence";
    ASSERT_TRUE(clock.await_blocked_on(t0 + 50s));

    clock.advance(25s);
    ASSERT_TRUE(log.await(3)) << "an exception stopped the cadence";
    ASSERT_TRUE(clock.await_blocked_on(t0 + 75s));

    // Late wake at 85 s: the next grid slot (100 s) is only 15 s away, below the 20 s floor.
    clock.advance(35s);
    ASSERT_TRUE(log.await(4));
    ASSERT_TRUE(clock.await_blocked_on(t0 + 125s)) << "20 s floor not enforced";

    clock.advance(40s);
    ASSERT_TRUE(log.await(5));
    ASSERT_TRUE(clock.await_blocked_on(t0 + 150s));
    reporter.stop();

    const std::vector<Post> posts = log.posts();
    ASSERT_EQ(posts.size(), 5U);
    const std::vector<sv::TimePoint> expected_at{t0, t0 + 25s, t0 + 50s, t0 + 85s, t0 + 125s};
    std::int64_t min_gap_ns = std::numeric_limits<std::int64_t>::max();
    for (std::size_t i = 0; i < posts.size(); ++i) {
        EXPECT_EQ(posts[i].at, expected_at[i]) << "post " << i;
        if (i == 0) continue;
        EXPECT_LT(posts[i - 1].status_seq, posts[i].status_seq) << "status_seq must increase";
        const std::int64_t gap = sv::relative_ns(posts[i].at, posts[i - 1].at);
        EXPECT_GE(gap, 20'000'000'000) << "post " << i << " violates the 20 s floor";
        if (gap < min_gap_ns) min_gap_ns = gap;
    }
    EXPECT_EQ(posts[0].http_failures, 0U);
    EXPECT_EQ(posts[1].http_failures, 1U) << "a false return counts as a failure";
    EXPECT_EQ(posts[2].http_failures, 2U) << "an exception counts as a failure";
    EXPECT_EQ(board.snapshot().http_failures, 2U) << "successes must not count as failures";
    EXPECT_EQ(board.snapshot().state, sv::CollectorState::Idle) << "HTTP must not touch the pipeline";
    SV_METRIC("posts", posts.size());
    SV_METRIC("min_interval_ns", min_gap_ns);
}

// ---------------------------------------------------------------------------------------
// Scenario 4: Controller command deduplication, wired through an MQTT client mock
// ---------------------------------------------------------------------------------------

namespace {

[[nodiscard]] sv::SessionResources healthy_resources(std::size_t channels,
                                                     const std::shared_ptr<sv::test::SinkLog>& log) {
    sv::SessionResources resources;
    for (std::size_t ch = 0; ch < channels; ++ch) {
        resources.sources.push_back(std::make_unique<sv::test::FakeVideoSource>(simulation_script()));
        resources.encoders.push_back(std::make_unique<sv::test::FakeEncoder>());
    }
    resources.sensor = std::make_unique<sv::test::FakeSensorSource>();
    resources.sink_factory = sv::test::make_recording_sink_factory(log);
    return resources;
}

[[nodiscard]] bool settle_to(sv::Controller& controller, sv::CollectorState target) {
    return sv::test::eventually([&] {
        controller.poll();
        return controller.state() == target;
    });
}

} // namespace

TEST(GMockControllerInteraction, RedeliveredStartIsDeduplicatedAndFactoryRunsOnce) {
    SV_SPEC("REQ-3.5", "INV-7", "Controller 명령 중복 제거(start(A)→stop(B)→start(A))",
            "MockFunction 리소스 팩토리와 StrictMock MQTT 클라이언트로 배선한 Controller",
            "MQTT 핸들러로 start(A), stop(B), 재전달 start(A)를 차례로 전달",
            "리소스 팩토리는 정확히 1회 호출되고 재전달된 start(A)는 무시되어 idle 유지, "
            "상태 발행은 starting→running→stopping→idle 4회뿐");
    constexpr std::size_t kChannels = 2;
    sv::test::TempDir tmp("gmock_controller");
    sv::test::FakeClock clock(sv::test::WaitMode::Quiescent);
    sv::StatusBoard board(initial_status());
    auto sink_log = std::make_shared<sv::test::SinkLog>();
    sv::Config config = sv::test::make_test_config(tmp.path() / "out", kChannels);

    ::testing::MockFunction<sv::SessionResources(const sv::Config&)> factory;
    EXPECT_CALL(factory, Call(_)).Times(1).WillOnce(Invoke([&](const sv::Config& requested) {
        EXPECT_EQ(requested.sources.size(), kChannels);
        return healthy_resources(kChannels, sink_log);
    }));

    StrictMock<MockMqttClient> mqtt;
    sv::CommandHandler deliver;
    std::vector<sv::CollectorState> published;
    EXPECT_CALL(mqtt, start(_)).WillOnce(SaveArg<0>(&deliver));
    EXPECT_CALL(mqtt, publish(_))
        .Times(4)
        .WillRepeatedly(DoAll(Invoke([&published](const sv::StatusSnapshot& status) {
                                  published.push_back(status.state);
                              }),
                              Return(true)));
    EXPECT_CALL(mqtt, stop()).Times(1);

    sv::Controller controller(config, factory.AsStdFunction(), clock, board);
    // Composition-root wiring: broker commands go through submit(); transitions publish.
    controller.on_transition(
        [&] { static_cast<void>(mqtt.publish(board.next_report(clock.utc_now()))); });
    mqtt.start([&controller](sv::Command command) {
        static_cast<void>(controller.submit(std::move(command)));
    });
    ASSERT_TRUE(deliver) << "MQTT client never received the command handler";

    deliver(sv::Command{"A", sv::Action::Start, std::nullopt});
    ASSERT_TRUE(settle_to(controller, sv::CollectorState::Running));
    deliver(sv::Command{"B", sv::Action::Stop, std::nullopt});
    ASSERT_TRUE(settle_to(controller, sv::CollectorState::Idle));
    deliver(sv::Command{"A", sv::Action::Start, std::nullopt}); // broker redelivery
    for (int i = 0; i < 20; ++i) controller.poll();

    EXPECT_EQ(controller.state(), sv::CollectorState::Idle) << "redelivered start(A) restarted";
    const sv::StatusSnapshot status = board.snapshot();
    EXPECT_EQ(status.last_command_id, std::optional<std::string>("A"));
    ASSERT_TRUE(status.last_command_result.has_value());
    EXPECT_NE(*status.last_command_result, "ok") << "a duplicate must not report a fresh start";
    {
        std::lock_guard<std::mutex> lock(sink_log->mutex);
        EXPECT_EQ(sink_log->sinks_created, 1U);
        EXPECT_EQ(sink_log->finishes, 1U);
    }
    mqtt.stop();

    EXPECT_TRUE(::testing::Mock::VerifyAndClearExpectations(&factory));
    EXPECT_TRUE(::testing::Mock::VerifyAndClearExpectations(&mqtt));
    EXPECT_EQ(published, (std::vector<sv::CollectorState>{
                             sv::CollectorState::Starting, sv::CollectorState::Running,
                             sv::CollectorState::Stopping, sv::CollectorState::Idle}));
    SV_METRIC("factory_calls", 1);
    SV_METRIC("published_transitions", published.size());
}
