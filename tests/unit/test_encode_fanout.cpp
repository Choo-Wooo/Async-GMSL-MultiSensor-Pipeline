#include "sv/buffer_pool.hpp"
#include "sv/encode_fanout.hpp"

#include "fake_sources.hpp"
#include "fault_decorators.hpp"
#include "spec_doc.hpp"
#include "test_support.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr std::chrono::seconds kHangGuard{10};
constexpr std::chrono::milliseconds kParkProbe{20};

sv::EncodeJob job(sv::BufferPool& pool, std::size_t channel, std::uint64_t set_id,
                  std::uint64_t segment_id = 0) {
    sv::EncodeJob result;
    result.frame.info.channel = channel;
    result.frame.info.set_id = set_id;
    result.frame.lease = pool.try_acquire();
    EXPECT_TRUE(result.frame.lease) << "test pool too small";
    result.segment_id = segment_id;
    return result;
}

std::vector<sv::EncodeJob> set_of(sv::BufferPool& pool, std::size_t channels, std::uint64_t set_id) {
    std::vector<sv::EncodeJob> jobs;
    for (std::size_t ch = 0; ch < channels; ++ch) jobs.push_back(job(pool, ch, set_id));
    return jobs;
}

std::vector<std::size_t> lengths(const sv::EncodeFanout& fanout, std::size_t channels) {
    std::vector<std::size_t> result;
    for (std::size_t ch = 0; ch < channels; ++ch) result.push_back(fanout.queue_length(ch));
    return result;
}

} // namespace

TEST(EncodeFanout, AdmitsWholeSetAndKeepsPerChannelFifo) {
    SV_SPEC("REQ-3.3", "INV-1", "세트 전체 승인과 채널별 FIFO",
            "3채널×용량 4 fanout",
            "세트 3개 try_push 후 채널별 pop",
            "각 채널이 set 0,1,2 순으로 받고 lease 전부 반환");
    sv::BufferPool pool(16, 8);
    sv::EncodeFanout fanout(3, 4);
    for (std::uint64_t id = 0; id < 3; ++id) ASSERT_TRUE(fanout.try_push(set_of(pool, 3, id)));
    EXPECT_EQ(lengths(fanout, 3), (std::vector<std::size_t>{3, 3, 3}));
    for (std::size_t ch = 0; ch < 3; ++ch) {
        for (std::uint64_t id = 0; id < 3; ++id) {
            auto popped = fanout.pop(ch);
            ASSERT_TRUE(popped.has_value());
            EXPECT_EQ(popped->frame.info.channel, ch);
            EXPECT_EQ(popped->frame.info.set_id, id);
        }
    }
    EXPECT_EQ(lengths(fanout, 3), (std::vector<std::size_t>{0, 0, 0}));
    EXPECT_EQ(pool.available(), 16U);
}

TEST(EncodeFanout, OneSaturatedChannelRejectsWholeSetWithoutTouchingOthers) {
    SV_SPEC("REQ-3.3", "INV-1,INV-3", "한 채널 포화 시 세트 전체 거부(All-or-Nothing)",
            "채널 1만 가득 찬 fanout",
            "새 세트 try_push",
            "거부되고 어떤 링도 변하지 않으며 거부된 lease는 풀로 반환");
    sv::BufferPool pool(16, 8);
    sv::EncodeFanout fanout(3, 2);
    ASSERT_TRUE(fanout.try_push(set_of(pool, 3, 0)));
    ASSERT_TRUE(fanout.try_push(set_of(pool, 3, 1)));
    // Drain channels 0 and 2 only. Channel 1 stays saturated.
    for (std::size_t ch : {std::size_t{0}, std::size_t{2}}) {
        auto first = fanout.pop(ch);
        ASSERT_TRUE(first.has_value());
    }
    EXPECT_EQ(lengths(fanout, 3), (std::vector<std::size_t>{1, 2, 1}));
    const std::size_t available_before = pool.available();

    EXPECT_FALSE(fanout.try_push(set_of(pool, 3, 2)));
    EXPECT_EQ(lengths(fanout, 3), (std::vector<std::size_t>{1, 2, 1})) << "failed admission changed a ring";
    EXPECT_EQ(pool.available(), available_before) << "rejected leases must return to the pool";

    // The remaining items are still the old sets, in order.
    auto ch0 = fanout.pop(0);
    ASSERT_TRUE(ch0.has_value());
    EXPECT_EQ(ch0->frame.info.set_id, 1U);
    auto ch1 = fanout.pop(1);
    ASSERT_TRUE(ch1.has_value());
    EXPECT_EQ(ch1->frame.info.set_id, 0U);

    ASSERT_TRUE(fanout.try_push(set_of(pool, 3, 3)));
    EXPECT_EQ(lengths(fanout, 3), (std::vector<std::size_t>{1, 2, 2}));
}

TEST(EncodeFanout, CloseDrainsThenEnds) {
    SV_SPEC("REQ-3.3", "INV-6", "close는 소진 후 종료",
            "세트 1개가 든 fanout",
            "close() 후 push·pop",
            "push 거부, 남은 작업 반환 후 nullopt");
    sv::BufferPool pool(8, 8);
    sv::EncodeFanout fanout(2, 2);
    ASSERT_TRUE(fanout.try_push(set_of(pool, 2, 7)));
    fanout.close();
    EXPECT_FALSE(fanout.try_push(set_of(pool, 2, 8)));
    for (std::size_t ch = 0; ch < 2; ++ch) {
        auto item = fanout.pop(ch);
        ASSERT_TRUE(item.has_value());
        EXPECT_EQ(item->frame.info.set_id, 7U);
        EXPECT_EQ(fanout.pop(ch), std::nullopt);
    }
    EXPECT_EQ(pool.available(), 8U);
}

TEST(EncodeFanout, AbortDiscardsQueuedJobs) {
    SV_SPEC("REQ-3.3", "INV-6,INV-7", "abort는 대기 작업 폐기",
            "세트 2개가 든 fanout",
            "abort() 후 push·pop",
            "push 거부, 큐 비고 lease 전부 반환");
    sv::BufferPool pool(8, 8);
    sv::EncodeFanout fanout(2, 2);
    ASSERT_TRUE(fanout.try_push(set_of(pool, 2, 1)));
    ASSERT_TRUE(fanout.try_push(set_of(pool, 2, 2)));
    fanout.abort();
    EXPECT_FALSE(fanout.try_push(set_of(pool, 2, 3)));
    for (std::size_t ch = 0; ch < 2; ++ch) {
        EXPECT_EQ(fanout.pop(ch), std::nullopt);
        EXPECT_EQ(fanout.queue_length(ch), 0U);
    }
    EXPECT_EQ(pool.available(), 8U);
}

class FanoutShutdown : public ::testing::TestWithParam<bool> {};

TEST_P(FanoutShutdown, WakesEveryBlockedConsumer) {
    SV_SPEC("REQ-3.3,REQ-3.6", "INV-6", "close/abort가 막힌 인코더 소비자를 깨움",
            "빈 링에서 pop 중인 4채널 스레드",
            "close 또는 abort",
            "10초 가드 내 모두 빈 결과로 반환");
    const bool use_abort = GetParam();
    sv::EncodeFanout fanout(4, 2);
    std::vector<std::future<bool>> consumers;
    for (std::size_t ch = 0; ch < 4; ++ch) {
        consumers.push_back(std::async(std::launch::async, [&fanout, ch] {
            return fanout.pop(ch).has_value();
        }));
    }
    for (auto& consumer : consumers) {
        EXPECT_EQ(consumer.wait_for(kParkProbe), std::future_status::timeout)
            << "pop on an empty ring must block";
    }
    if (use_abort) {
        fanout.abort();
    } else {
        fanout.close();
    }
    for (auto& consumer : consumers) {
        ASSERT_EQ(consumer.wait_for(kHangGuard), std::future_status::ready) << "consumer deadlocked";
        EXPECT_FALSE(consumer.get());
    }
}

TEST_P(FanoutShutdown, ShutdownIsIdempotent) {
    SV_SPEC("REQ-3.3", "INV-6", "fanout 종료 멱등성",
            "2채널 fanout",
            "close/abort 반복 호출",
            "pop은 nullopt");
    sv::EncodeFanout fanout(2, 1);
    if (GetParam()) {
        fanout.abort();
        fanout.abort();
        fanout.close();
    } else {
        fanout.close();
        fanout.close();
        fanout.abort();
    }
    EXPECT_EQ(fanout.pop(0), std::nullopt);
}

INSTANTIATE_TEST_SUITE_P(CloseAndAbort, FanoutShutdown, ::testing::Values(false, true),
                         [](const ::testing::TestParamInfo<bool>& param_info) {
                             return param_info.param ? std::string("Abort") : std::string("Close");
                         });

// Single-threaded, fully deterministic overload derivation: channels 0 and 2 are drained
// after every admitted set, channel 1 is stalled. Exactly `depth` sets fit, the rest overload.
class FanoutDepth : public ::testing::TestWithParam<std::size_t> {};

TEST_P(FanoutDepth, StalledEncoderYieldsDeterministicOverload) {
    SV_SPEC("REQ-3.3", "INV-1,INV-3", "정체 인코더의 결정적 overload",
            "채널 1 정체, 깊이 1·3·8 fanout",
            "20틱 try_push(채널 0·2만 소진)",
            "정확히 depth개 승인, 나머지 overload, 해제 후 연속 id");
    const std::size_t depth = GetParam();
    constexpr std::size_t kChannels = 3;
    constexpr std::uint64_t kTicks = 20;
    sv::BufferPool pool(64, 8);
    sv::EncodeFanout fanout(kChannels, depth);

    std::uint64_t accepted = 0, overload = 0;
    for (std::uint64_t tick = 0; tick < kTicks; ++tick) {
        if (fanout.try_push(set_of(pool, kChannels, tick))) {
            ++accepted;
            for (std::size_t ch : {std::size_t{0}, std::size_t{2}}) {
                auto popped = fanout.pop(ch);
                ASSERT_TRUE(popped.has_value());
                EXPECT_EQ(popped->frame.info.set_id, tick);
            }
        } else {
            ++overload;
        }
    }
    EXPECT_EQ(accepted, depth);
    EXPECT_EQ(overload, kTicks - depth);
    EXPECT_EQ(fanout.queue_length(1), depth);
    EXPECT_EQ(fanout.queue_length(0), 0U);
    EXPECT_EQ(fanout.queue_length(2), 0U);

    // Releasing the stalled encoder restores admission and the ids it sees are contiguous.
    for (std::uint64_t id = 0; id < depth; ++id) {
        auto popped = fanout.pop(1);
        ASSERT_TRUE(popped.has_value());
        EXPECT_EQ(popped->frame.info.set_id, id);
    }
    EXPECT_TRUE(fanout.try_push(set_of(pool, kChannels, kTicks)));
    fanout.abort();
}

// Threaded variant: a SlowEncoder whose stall is a gate (not a sleep) blocks channel 1.
TEST_P(FanoutDepth, GateStalledSlowEncoderKeepsChannelsAligned) {
    SV_SPEC("REQ-3.3,REQ-3.6", "INV-1", "게이트로 멈춘 SlowEncoder에서도 채널 정렬 유지",
            "채널 1 SlowEncoder가 게이트에서 정지",
            "depth+1개 승인·5개 overload 후 게이트 개방",
            "모든 채널 인코더가 동일한 set_id 열을 받음");
    const std::size_t depth = GetParam();
    constexpr std::size_t kChannels = 3;
    sv::BufferPool pool(64, 8);
    sv::EncodeFanout fanout(kChannels, depth);
    auto gate = std::make_shared<sv::test::Gate>();

    std::vector<std::shared_ptr<sv::test::FakeEncoder>> fakes;
    std::vector<std::unique_ptr<sv::IEncoder>> encoders;
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        auto fake = std::make_shared<sv::test::FakeEncoder>();
        fakes.push_back(fake);
        struct Forward final : sv::IEncoder {
            explicit Forward(std::shared_ptr<sv::test::FakeEncoder> target) : inner(std::move(target)) {}
            std::vector<sv::AccessUnit> encode(sv::EncodeJob j) override { return inner->encode(std::move(j)); }
            std::vector<sv::AccessUnit> flush() override { return inner->flush(); }
            std::shared_ptr<sv::test::FakeEncoder> inner;
        };
        std::unique_ptr<sv::IEncoder> forward = std::make_unique<Forward>(fake);
        if (ch == 1) {
            // Stall on the first frame only: K = 1 stalls every call, but the gate stays open
            // after it is released, so later calls pass straight through.
            forward = std::make_unique<sv::test::SlowEncoder>(std::move(forward), 1,
                                                              sv::test::gate_stall(gate));
        }
        encoders.push_back(std::move(forward));
    }

    std::vector<std::thread> workers;
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        workers.emplace_back([&fanout, &encoders, ch] {
            while (auto next = fanout.pop(ch)) {
                auto units = encoders[ch]->encode(std::move(*next));
                static_cast<void>(units);
            }
            auto tail = encoders[ch]->flush();
            static_cast<void>(tail);
        });
    }

    std::uint64_t accepted = 0, overload = 0, tick = 0;
    ASSERT_TRUE(fanout.try_push(set_of(pool, kChannels, tick++)));
    ++accepted;
    ASSERT_TRUE(gate->await_entered(1)) << "channel 1 never reached its stall";
    ASSERT_TRUE(sv::test::eventually([&] {
        return fanout.queue_length(0) == 0 && fanout.queue_length(2) == 0;
    })) << "healthy encoders never drained set 0";
    // Channel 1 holds set 0 inside encode(); its ring is empty and now fills to `depth`.
    // The healthy rings were empty too, so the next `depth` sets fit everywhere.
    for (std::size_t i = 0; i < depth; ++i) {
        ASSERT_TRUE(fanout.try_push(set_of(pool, kChannels, tick++)));
        ++accepted;
    }
    for (int i = 0; i < 5; ++i) {
        EXPECT_FALSE(fanout.try_push(set_of(pool, kChannels, tick++)));
        ++overload;
    }
    EXPECT_EQ(fanout.queue_length(1), depth);
    EXPECT_EQ(accepted, depth + 1);
    EXPECT_EQ(overload, 5U);

    gate->open();
    fanout.close();
    for (auto& worker : workers) worker.join();

    const auto reference = fakes[0]->encoded_ids();
    ASSERT_EQ(reference.size(), accepted);
    for (std::size_t ch = 1; ch < kChannels; ++ch) {
        EXPECT_EQ(fakes[ch]->encoded_ids(), reference) << "channel " << ch << " diverged";
    }
    EXPECT_EQ(pool.available(), 64U);
}

INSTANTIATE_TEST_SUITE_P(QueueDepths, FanoutDepth, ::testing::Values(std::size_t{1}, std::size_t{3}, std::size_t{8}),
                         [](const ::testing::TestParamInfo<std::size_t>& param_info) {
                             return "Depth" + std::to_string(param_info.param);
                         });
