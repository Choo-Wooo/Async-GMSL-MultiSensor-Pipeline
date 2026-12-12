#include "sv/buffer_pool.hpp"

#include "spec_doc.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

static_assert(!std::is_copy_constructible_v<sv::BufferLease>);
static_assert(!std::is_copy_assignable_v<sv::BufferLease>);
static_assert(std::is_nothrow_move_constructible_v<sv::BufferLease>);
static_assert(std::is_nothrow_move_assignable_v<sv::BufferLease>);
static_assert(!std::is_copy_constructible_v<sv::BufferPool>);
static_assert(!std::is_copy_assignable_v<sv::BufferPool>);

TEST(BufferPool, CapacityAndSlotSize) {
    SV_SPEC("REQ-3.1,REQ-3.6", "", "BufferPool 용량과 슬롯 크기",
            "슬롯 3개×128B BufferPool",
            "try_acquire() 1회",
            "용량 3, 슬롯 128B, 가용 3→2");
    sv::BufferPool pool(3, 128);
    EXPECT_EQ(pool.capacity(), 3U);
    EXPECT_EQ(pool.available(), 3U);
    sv::BufferLease lease = pool.try_acquire();
    ASSERT_TRUE(lease);
    EXPECT_EQ(lease->size(), 128U);
    EXPECT_NE(lease->data(), nullptr);
    EXPECT_EQ(pool.available(), 2U);
}

TEST(BufferPool, TryAcquireFailsImmediatelyWhenExhausted) {
    SV_SPEC("REQ-3.6", "INV-6", "풀 고갈 시 try_acquire 즉시 실패",
            "슬롯 2개를 모두 점유한 BufferPool",
            "try_acquire() 5회 후 슬롯 1개 반환·재획득",
            "고갈 중에는 블로킹 없이 null, 반환 후 다시 획득 가능");
    sv::BufferPool pool(2, 16);
    sv::BufferLease a = pool.try_acquire();
    sv::BufferLease b = pool.try_acquire();
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    EXPECT_NE(a->data(), b->data());
    EXPECT_EQ(pool.available(), 0U);
    for (int i = 0; i < 5; ++i) {
        sv::BufferLease none = pool.try_acquire();
        EXPECT_FALSE(none);
    }
    EXPECT_EQ(pool.available(), 0U);
    a.reset();
    EXPECT_EQ(pool.available(), 1U);
    sv::BufferLease again = pool.try_acquire();
    EXPECT_TRUE(again);
    EXPECT_EQ(pool.available(), 0U);
}

TEST(BufferPool, MoveTransfersOwnershipWithoutReturning) {
    SV_SPEC("REQ-3.6", "", "이동은 소유권만 이전",
            "슬롯 2개 BufferPool의 lease 1개",
            "이동 생성·이동 대입·moved-from reset",
            "이동 중에는 슬롯이 반환되지 않고 최종 reset에서만 반환");
    sv::BufferPool pool(2, 8);
    sv::BufferLease first = pool.try_acquire();
    ASSERT_TRUE(first);
    std::uint8_t* const data = first->data();
    sv::BufferLease moved = std::move(first);
    EXPECT_FALSE(first); // NOLINT(bugprone-use-after-move): verifying moved-from state
    ASSERT_TRUE(moved);
    EXPECT_EQ(moved->data(), data);
    EXPECT_EQ(pool.available(), 1U);

    sv::BufferLease assigned;
    assigned = std::move(moved);
    EXPECT_EQ(pool.available(), 1U);
    first.reset(); // resetting a moved-from lease returns nothing
    EXPECT_EQ(pool.available(), 1U);
    assigned.reset();
    EXPECT_EQ(pool.available(), 2U);
}

TEST(BufferPool, MoveAssignOverHeldLeaseReturnsTheOldSlot) {
    SV_SPEC("REQ-3.6", "", "보유 lease 위 이동 대입은 기존 슬롯 반환",
            "두 슬롯을 모두 보유",
            "a = std::move(b)",
            "a의 이전 슬롯이 즉시 풀로 반환");
    sv::BufferPool pool(2, 8);
    sv::BufferLease a = pool.try_acquire();
    sv::BufferLease b = pool.try_acquire();
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    EXPECT_EQ(pool.available(), 0U);
    a = std::move(b);
    EXPECT_EQ(pool.available(), 1U);
    a.reset();
    EXPECT_EQ(pool.available(), 2U);
}

TEST(BufferPool, LeasesOutliveThePoolWithoutUseAfterFree) {
    SV_SPEC("REQ-3.6", "INV-7", "풀보다 오래 사는 lease의 UAF 없음",
            "lease 2개를 쥔 채 BufferPool 객체 파괴",
            "lease 읽기·쓰기·이동·반환",
            "ASan 오류 없이 데이터가 보존되고 반환도 안전");
    auto pool = std::make_unique<sv::BufferPool>(3, 64);
    sv::BufferLease a = pool->try_acquire();
    sv::BufferLease b = pool->try_acquire();
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    std::fill_n(a->data(), a->size(), std::uint8_t{0xA5});
    std::fill_n(b->data(), b->size(), std::uint8_t{0x5A});

    pool.reset(); // the outer BufferPool object is destroyed first

    // Reading, writing, moving and returning must all stay valid (ASan verifies).
    EXPECT_EQ(a->size(), 64U);
    EXPECT_TRUE(std::all_of(a->data(), a->data() + a->size(),
                            [](std::uint8_t v) { return v == 0xA5; }));
    a->data()[0] = 1;
    sv::BufferLease moved = std::move(b);
    EXPECT_TRUE(std::all_of(moved->data(), moved->data() + moved->size(),
                            [](std::uint8_t v) { return v == 0x5A; }));
    a.reset();
    moved.reset();
    SUCCEED();
}

TEST(BufferPool, AllSlotsReturnAndAreReusable) {
    SV_SPEC("REQ-3.6", "INV-7", "모든 슬롯 반환 및 재사용",
            "슬롯 8개 BufferPool",
            "3라운드 동안 전 슬롯 획득 후 일괄 해제",
            "매 라운드 서로 다른 8개 슬롯을 얻고 해제 후 가용 수가 용량으로 복구");
    sv::BufferPool pool(8, 32);
    for (int round = 0; round < 3; ++round) {
        std::vector<sv::BufferLease> leases;
        std::set<const std::uint8_t*> distinct;
        for (;;) {
            sv::BufferLease lease = pool.try_acquire();
            if (!lease) break;
            distinct.insert(lease->data());
            leases.push_back(std::move(lease));
        }
        EXPECT_EQ(leases.size(), pool.capacity());
        EXPECT_EQ(distinct.size(), pool.capacity());
        EXPECT_EQ(pool.available(), 0U);
        leases.clear();
        EXPECT_EQ(pool.available(), pool.capacity());
    }
}

TEST(BufferPool, ConcurrentAcquireReleaseKeepsCount) {
    SV_SPEC("REQ-3.6", "", "동시 획득·반환 후 계수 보존",
            "슬롯 4개 BufferPool과 6개 스레드",
            "스레드당 2,000회 try_acquire·해제",
            "종료 후 가용 수가 용량과 같고 TSan 경고 없음");
    sv::BufferPool pool(4, 16);
    constexpr int kThreads = 6;
    constexpr int kIterations = 2'000;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&pool, t] {
            for (int i = 0; i < kIterations; ++i) {
                sv::BufferLease lease = pool.try_acquire();
                if (lease) lease->data()[0] = static_cast<std::uint8_t>(t);
            }
        });
    }
    for (auto& thread : threads) thread.join();
    EXPECT_EQ(pool.available(), pool.capacity());
}

TEST(BufferPool, LeaseReleasedOnAnotherThreadAfterPoolDestroyed) {
    SV_SPEC("REQ-3.6", "INV-7", "풀 파괴 후 다른 스레드의 lease 반환",
            "lease를 소비자 스레드로 이동",
            "풀 파괴 후 소비자가 쓰기·반환",
            "UAF·데이터 경합 없이 종료");
    auto pool = std::make_unique<sv::BufferPool>(2, 16);
    sv::BufferLease lease = pool->try_acquire();
    ASSERT_TRUE(lease);
    std::thread consumer([held = std::move(lease)]() mutable {
        held->data()[1] = 7;
        held.reset();
    });
    pool.reset();
    consumer.join();
    SUCCEED();
}
