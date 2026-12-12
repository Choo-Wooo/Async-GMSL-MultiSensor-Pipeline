#include "sv/bounded_queue.hpp"

#include "spec_doc.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <future>
#include <memory>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

// Upper bound used only to detect a deadlock. Passing runs never wait this long.
constexpr std::chrono::seconds kHangGuard{10};
// Probe that a thread is parked. A slow scheduler can only make the probe weaker
// (the close then hits the non-blocking path), never make the test fail spuriously.
constexpr std::chrono::milliseconds kParkProbe{20};

enum class Shutdown { Close, Abort };

void shut(sv::BoundedQueue<int>& queue, Shutdown how) {
    if (how == Shutdown::Close) {
        queue.close();
    } else {
        queue.abort();
    }
}

} // namespace

TEST(BoundedQueue, ZeroCapacityIsRejected) {
    SV_SPEC("REQ-3.6", "", "용량 0 큐 거부",
            "용량 0",
            "BoundedQueue 생성",
            "std::invalid_argument 발생");
    EXPECT_THROW(sv::BoundedQueue<int>(0), std::invalid_argument);
}

TEST(BoundedQueue, FifoOrderAndCapacityBoundary) {
    SV_SPEC("REQ-3.6", "", "FIFO 순서와 용량 경계",
            "용량 3 큐",
            "3개 push 후 초과 try_push, 이후 pop",
            "초과 push는 false, 꺼낸 순서는 1,2,3,4");
    sv::BoundedQueue<int> queue(3);
    EXPECT_EQ(queue.capacity(), 3U);
    EXPECT_TRUE(queue.try_push(1));
    EXPECT_TRUE(queue.try_push(2));
    EXPECT_TRUE(queue.push(3));
    EXPECT_EQ(queue.size(), 3U);
    EXPECT_FALSE(queue.try_push(4));
    EXPECT_EQ(queue.size(), 3U);

    EXPECT_EQ(queue.try_pop(), std::optional<int>(1));
    EXPECT_TRUE(queue.try_push(4));
    EXPECT_EQ(queue.pop(), std::optional<int>(2));
    EXPECT_EQ(queue.pop(), std::optional<int>(3));
    EXPECT_EQ(queue.pop(), std::optional<int>(4));
    EXPECT_EQ(queue.try_pop(), std::nullopt);
    EXPECT_EQ(queue.size(), 0U);
}

TEST(BoundedQueue, MoveOnlyPayload) {
    SV_SPEC("REQ-3.6", "", "이동 전용 페이로드 지원",
            "unique_ptr<int> 큐",
            "push 후 pop",
            "값 7이 손실 없이 전달");
    sv::BoundedQueue<std::unique_ptr<int>> queue(2);
    EXPECT_TRUE(queue.push(std::make_unique<int>(7)));
    auto item = queue.pop();
    ASSERT_TRUE(item.has_value());
    ASSERT_TRUE(*item);
    EXPECT_EQ(**item, 7);
}

TEST(BoundedQueue, PopUntilReturnsImmediatelyForPastDeadline) {
    SV_SPEC("REQ-3.6", "INV-6", "지난 마감 pop_until 즉시 반환",
            "빈 큐와 1초 전 마감",
            "pop_until 두 번(빈 큐, 원소 1개)",
            "빈 큐는 즉시 nullopt, 원소가 있으면 즉시 반환");
    sv::BoundedQueue<int> queue(1);
    EXPECT_EQ(queue.pop_until(sv::Clock::now() - std::chrono::seconds(1)), std::nullopt);
    EXPECT_TRUE(queue.push(5));
    EXPECT_EQ(queue.pop_until(sv::Clock::now() - std::chrono::seconds(1)), std::optional<int>(5));
}

TEST(BoundedQueue, CloseDrainsThenReportsEnd) {
    SV_SPEC("REQ-3.6", "INV-6", "close는 잔여 원소 소진 후 종료",
            "원소 2개가 든 큐",
            "close() 후 push·pop·pop_until",
            "push 거부, 기존 원소 2개 반환 후 nullopt, 1시간 pop_until도 즉시 반환");
    sv::BoundedQueue<int> queue(4);
    EXPECT_TRUE(queue.push(1));
    EXPECT_TRUE(queue.push(2));
    queue.close();
    EXPECT_TRUE(queue.closed());
    EXPECT_FALSE(queue.aborted());
    EXPECT_FALSE(queue.push(3));
    EXPECT_FALSE(queue.try_push(3));
    EXPECT_EQ(queue.pop(), std::optional<int>(1));
    EXPECT_EQ(queue.pop(), std::optional<int>(2));
    EXPECT_EQ(queue.pop(), std::nullopt);
    EXPECT_EQ(queue.pop(), std::nullopt);
    EXPECT_EQ(queue.pop_until(sv::Clock::now() + std::chrono::hours(1)), std::nullopt);
}

TEST(BoundedQueue, AbortDiscardsQueuedItems) {
    SV_SPEC("REQ-3.6", "INV-6", "abort는 대기 원소 폐기",
            "원소 2개가 든 큐",
            "abort() 후 pop·push",
            "크기 0, pop은 nullopt, push 거부");
    sv::BoundedQueue<int> queue(4);
    EXPECT_TRUE(queue.push(1));
    EXPECT_TRUE(queue.push(2));
    queue.abort();
    EXPECT_TRUE(queue.closed());
    EXPECT_TRUE(queue.aborted());
    EXPECT_EQ(queue.size(), 0U);
    EXPECT_EQ(queue.pop(), std::nullopt);
    EXPECT_FALSE(queue.push(3));
}

TEST(BoundedQueue, ShutdownIsIdempotent) {
    SV_SPEC("REQ-3.6", "INV-6", "종료 연산 멱등성",
            "용량 1 큐",
            "close·close·abort·abort 연속 호출",
            "aborted 상태이며 pop은 nullopt");
    sv::BoundedQueue<int> queue(1);
    queue.close();
    queue.close();
    queue.abort();
    queue.abort();
    EXPECT_TRUE(queue.aborted());
    EXPECT_EQ(queue.pop(), std::nullopt);
}

TEST(BoundedQueue, MultiProducerMultiConsumerPreservesEveryItem) {
    SV_SPEC("REQ-3.6", "", "다중 생산자·소비자 원소 보존",
            "용량 8 큐, 생산자 4×2,500개, 소비자 4",
            "전부 push 후 close",
            "0~9,999 모든 원소가 정확히 한 번씩 수신");
    constexpr int kProducers = 4;
    constexpr int kConsumers = 4;
    constexpr int kPerProducer = 2'500;
    sv::BoundedQueue<int> queue(8);
    std::vector<std::vector<int>> received(kConsumers);
    std::vector<std::thread> consumers;
    for (int c = 0; c < kConsumers; ++c) {
        consumers.emplace_back([&queue, &received, c] {
            while (auto item = queue.pop()) received[static_cast<std::size_t>(c)].push_back(*item);
        });
    }
    std::vector<std::thread> producers;
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&queue, p] {
            for (int i = 0; i < kPerProducer; ++i) {
                ASSERT_TRUE(queue.push(p * kPerProducer + i));
            }
        });
    }
    for (auto& producer : producers) producer.join();
    queue.close();
    for (auto& consumer : consumers) consumer.join();

    std::vector<int> all;
    for (const auto& part : received) {
        // Per-consumer order follows the queue order of each producer.
        all.insert(all.end(), part.begin(), part.end());
    }
    ASSERT_EQ(all.size(), static_cast<std::size_t>(kProducers * kPerProducer));
    std::sort(all.begin(), all.end());
    std::vector<int> expected(all.size());
    std::iota(expected.begin(), expected.end(), 0);
    EXPECT_EQ(all, expected);
}

class BoundedQueueShutdown : public ::testing::TestWithParam<Shutdown> {};

TEST_P(BoundedQueueShutdown, WakesEveryBlockedProducer) {
    SV_SPEC("REQ-3.6", "INV-6", "close/abort가 막힌 생산자를 모두 깨움",
            "가득 찬 용량 1 큐에 push 중인 4개 스레드",
            "close 또는 abort",
            "10초 가드 내 모든 push가 false로 반환");
    sv::BoundedQueue<int> queue(1);
    ASSERT_TRUE(queue.push(0));
    constexpr int kProducers = 4;
    std::vector<std::future<bool>> results;
    for (int i = 0; i < kProducers; ++i) {
        results.push_back(std::async(std::launch::async, [&queue, i] { return queue.push(i + 1); }));
    }
    for (auto& result : results) {
        EXPECT_EQ(result.wait_for(kParkProbe), std::future_status::timeout)
            << "push on a full queue must block";
    }
    shut(queue, GetParam());
    for (auto& result : results) {
        ASSERT_EQ(result.wait_for(kHangGuard), std::future_status::ready) << "producer deadlocked";
        EXPECT_FALSE(result.get());
    }
    if (GetParam() == Shutdown::Close) {
        EXPECT_EQ(queue.pop(), std::optional<int>(0));
    }
    EXPECT_EQ(queue.pop(), std::nullopt);
}

TEST_P(BoundedQueueShutdown, WakesEveryBlockedConsumer) {
    SV_SPEC("REQ-3.6", "INV-6", "close/abort가 막힌 소비자를 모두 깨움",
            "빈 큐에서 pop 중인 4개 스레드",
            "close 또는 abort",
            "10초 가드 내 모든 pop이 nullopt로 반환");
    sv::BoundedQueue<int> queue(2);
    constexpr int kConsumers = 4;
    std::vector<std::future<std::optional<int>>> results;
    for (int i = 0; i < kConsumers; ++i) {
        results.push_back(std::async(std::launch::async, [&queue] { return queue.pop(); }));
    }
    for (auto& result : results) {
        EXPECT_EQ(result.wait_for(kParkProbe), std::future_status::timeout)
            << "pop on an empty queue must block";
    }
    shut(queue, GetParam());
    for (auto& result : results) {
        ASSERT_EQ(result.wait_for(kHangGuard), std::future_status::ready) << "consumer deadlocked";
        EXPECT_EQ(result.get(), std::nullopt);
    }
}

TEST_P(BoundedQueueShutdown, WakesTimedConsumer) {
    SV_SPEC("REQ-3.6", "INV-6", "close/abort가 시한부 소비자를 깨움",
            "1시간 pop_until 대기 스레드",
            "close 또는 abort",
            "10초 가드 내 nullopt 반환");
    sv::BoundedQueue<int> queue(1);
    auto result = std::async(std::launch::async, [&queue] {
        return queue.pop_until(sv::Clock::now() + std::chrono::hours(1));
    });
    EXPECT_EQ(result.wait_for(kParkProbe), std::future_status::timeout);
    shut(queue, GetParam());
    ASSERT_EQ(result.wait_for(kHangGuard), std::future_status::ready);
    EXPECT_EQ(result.get(), std::nullopt);
}

TEST_P(BoundedQueueShutdown, BlockedProducerUnblockedByConsumerThenShutdown) {
    SV_SPEC("REQ-3.6", "INV-6", "소비로 풀린 생산자 후 종료",
            "가득 찬 큐에 막힌 생산자",
            "pop으로 공간 확보 후 close 또는 abort",
            "생산자 push 성공, close는 남은 원소 반환·abort는 폐기");
    sv::BoundedQueue<int> queue(1);
    ASSERT_TRUE(queue.push(10));
    auto producer = std::async(std::launch::async, [&queue] { return queue.push(11); });
    EXPECT_EQ(producer.wait_for(kParkProbe), std::future_status::timeout);
    EXPECT_EQ(queue.pop(), std::optional<int>(10));
    ASSERT_EQ(producer.wait_for(kHangGuard), std::future_status::ready);
    EXPECT_TRUE(producer.get());
    shut(queue, GetParam());
    if (GetParam() == Shutdown::Close) {
        EXPECT_EQ(queue.pop(), std::optional<int>(11));
    }
    EXPECT_EQ(queue.pop(), std::nullopt);
}

INSTANTIATE_TEST_SUITE_P(CloseAndAbort, BoundedQueueShutdown,
                         ::testing::Values(Shutdown::Close, Shutdown::Abort),
                         [](const ::testing::TestParamInfo<Shutdown>& param_info) {
                             return param_info.param == Shutdown::Close ? std::string("Close")
                                                                  : std::string("Abort");
                         });
