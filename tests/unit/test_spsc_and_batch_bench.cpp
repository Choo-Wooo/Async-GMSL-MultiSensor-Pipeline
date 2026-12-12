#include "spec_doc.hpp"
#include "sv/config.hpp"
#include "sv/encode_fanout.hpp"
#include "sv/spsc_ring_buffer.hpp"
#include "sv/status.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
using sv::EncodeFanout;
using sv::EncodeJob;
using sv::QueueMode;
using sv::SpscRingBuffer;

TEST(SpscRing, CapacityAndWraparound) {
    SV_SPEC("REQ-3.3", "INV-3", "Bounded FIFO", "Zero, small and non-power-of-two capacities",
            "Fill each ring and cycle its head and tail", "All rounded slots are usable in FIFO order");
    EXPECT_THROW(SpscRingBuffer<int>(0), std::invalid_argument);
    EXPECT_THROW(SpscRingBuffer<int>{std::numeric_limits<std::size_t>::max()}, std::length_error);
    EXPECT_EQ(SpscRingBuffer<int>(1).capacity(), 2U);
    EXPECT_EQ(SpscRingBuffer<int>(2).capacity(), 2U);
    EXPECT_EQ(SpscRingBuffer<int>(9).capacity(), 16U);
    SpscRingBuffer<int> ring(3);
    ASSERT_EQ(ring.capacity(), 4U);
    EXPECT_TRUE(ring.empty());
    EXPECT_FALSE(ring.try_pop());
    for (int i = 0; i < 4; ++i) ASSERT_TRUE(ring.try_push(int{i}));
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(ring.size_approx(), 4U);
        EXPECT_FALSE(ring.try_push(-1));
        EXPECT_EQ(ring.try_pop(), i);
        EXPECT_EQ(ring.size_approx(), 3U);
        ASSERT_TRUE(ring.try_push(i + 4));
    }
    for (int i = 64; i < 68; ++i) EXPECT_EQ(ring.try_pop(), i);
    EXPECT_TRUE(ring.empty());
    EXPECT_EQ(ring.size_approx(), 0U);
    EXPECT_FALSE(ring.try_pop());
}

TEST(SpscRing, TransfersOnlyOnSuccess) {
    SV_SPEC("REQ-3.1,REQ-3.3", "INV-3", "Move-only frame lifetime", "A full ring of leased frames",
            "Reject a hardware frame, pop and retry", "The caller retains rejected ownership and teardown releases pending frames");
    sv::BufferPool pool(2, 8);
    std::weak_ptr<void> owner;
    {
        SpscRingBuffer<sv::PreparedFrame> ring(2);
        for (int i = 0; i < 2; ++i) {
            sv::PreparedFrame frame;
            frame.lease = pool.try_acquire();
            ASSERT_TRUE(frame.lease);
            ASSERT_TRUE(ring.try_push(std::move(frame)));
            EXPECT_FALSE(frame.lease);
        }
        sv::PreparedFrame pending;
        pending.hw.kind = sv::FrameMemoryKind::CudaHwFrame;
        pending.hw.owner = std::make_shared<int>(7);
        owner = pending.hw.owner;
        EXPECT_FALSE(ring.try_push(std::move(pending)));
        ASSERT_TRUE(pending.hw);
        auto first = ring.try_pop();
        ASSERT_TRUE(first && first->lease);
        EXPECT_EQ(pool.available(), 0U);
        first.reset();
        EXPECT_EQ(pool.available(), 1U);
        ASSERT_TRUE(ring.try_push(std::move(pending)));
        EXPECT_FALSE(pending.hw);
        EXPECT_FALSE(owner.expired());
    }
    EXPECT_TRUE(owner.expired());
    EXPECT_EQ(pool.available(), 2U);
}

TEST(SpscRing, ThreadedFifo) {
    SV_SPEC("REQ-3.3", "INV-1", "Concurrent FIFO", "One producer and one consumer",
            "Transfer 120000 sequence numbers through 64 slots", "No gaps, duplicates or residual items");
    constexpr std::size_t count = 120000;
    SpscRingBuffer<std::size_t> ring(64);
    std::thread producer([&] {
        for (std::size_t i = 0; i < count; ++i) {
            while (!ring.try_push(std::size_t{i})) std::this_thread::yield();
        }
    });
    std::size_t errors = 0;
    for (std::size_t i = 0; i < count;) {
        if (auto value = ring.try_pop()) {
            if (*value != i) ++errors;
            ++i;
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();
    EXPECT_EQ(errors, 0U);
    EXPECT_TRUE(ring.empty());
    SV_METRIC("items", count);
}

std::vector<EncodeJob> jobs(std::size_t channels, std::size_t id) {
    std::vector<EncodeJob> batch(channels);
    for (std::size_t ch = 0; ch < channels; ++ch) {
        batch[ch].frame.info.channel = ch;
        batch[ch].frame.info.set_id = id;
    }
    return batch;
}

TEST(SpscFanout, LogicalDepthAndAtomicAdmission) {
    SV_SPEC("REQ-3.3", "INV-1,INV-3,INV-6", "Exact logical depth", "Depth one or three with the last encoder stalled",
            "Reject incomplete and overflowing sets, resume and close", "Every channel drains exactly the admitted IDs");
    constexpr auto mode = QueueMode::LockFreeSpsc;
    EXPECT_THROW(EncodeFanout(0, 1, mode), std::invalid_argument);
    EXPECT_THROW(EncodeFanout(1, 0, mode), std::invalid_argument);
    for (std::size_t depth : {1U, 3U}) {
        SCOPED_TRACE(depth);
        EncodeFanout queue(2, depth, mode);
        EXPECT_FALSE(queue.try_push(jobs(1, 0)));
        EXPECT_FALSE(queue.try_push(jobs(3, 0)));
        for (std::size_t i = 0; i < depth; ++i) ASSERT_TRUE(queue.try_push(jobs(2, i)));
        auto fast = queue.pop(0);
        ASSERT_TRUE(fast);
        EXPECT_EQ(fast->frame.info.set_id, 0U);
        sv::BufferPool pool(1, 8);
        auto rejected = jobs(2, depth);
        rejected[0].frame.lease = pool.try_acquire();
        EXPECT_FALSE(queue.try_push(std::move(rejected)));
        EXPECT_EQ(pool.available(), 1U);
        EXPECT_EQ(queue.queue_length(0), depth - 1);
        EXPECT_EQ(queue.queue_length(1), depth);
        auto slow = queue.pop(1);
        ASSERT_TRUE(slow);
        EXPECT_EQ(slow->frame.info.set_id, 0U);
        ASSERT_TRUE(queue.try_push(jobs(2, depth + 1)));
        queue.close();
        queue.close();
        EXPECT_FALSE(queue.try_push(jobs(2, depth + 2)));
        for (std::size_t ch = 0; ch < 2; ++ch) {
            for (std::size_t i = 1; i <= depth; ++i) {
                auto item = queue.pop(ch);
                ASSERT_TRUE(item);
                EXPECT_EQ(item->frame.info.channel, ch);
                EXPECT_EQ(item->frame.info.set_id, i == depth ? depth + 1 : i);
            }
            EXPECT_FALSE(queue.pop(ch));
            EXPECT_EQ(queue.queue_length(ch), 0U);
        }
    }
}

TEST(SpscFanout, AbortReleasesQueuedPayloads) {
    SV_SPEC("REQ-3.3", "INV-6,INV-7", "Abort discards pending jobs", "One acquired and two pending payloads",
            "Abort twice and close", "Only the consumer retains ownership");
    sv::BufferPool pool(2, 8);
    EncodeFanout queue(3, 1, QueueMode::LockFreeSpsc);
    auto batch = jobs(3, 0);
    batch[0].frame.lease = pool.try_acquire();
    batch[1].frame.lease = pool.try_acquire();
    batch[2].frame.hw.owner = std::make_shared<int>(1);
    std::weak_ptr<void> owner = batch[2].frame.hw.owner;
    ASSERT_TRUE(queue.try_push(std::move(batch)));
    auto held = queue.pop(0);
    ASSERT_TRUE(held && held->frame.lease);
    queue.abort();
    EXPECT_TRUE(owner.expired());
    EXPECT_EQ(pool.available(), 1U);
    queue.abort();
    queue.close();
    EXPECT_FALSE(queue.try_push(jobs(3, 1)));
    for (std::size_t ch = 0; ch < 3; ++ch) {
        EXPECT_EQ(queue.queue_length(ch), 0U);
        EXPECT_FALSE(queue.pop(ch));
    }
    held.reset();
    EXPECT_EQ(pool.available(), 2U);
}

TEST(SpscFanout, ShutdownWakesConsumers) {
    SV_SPEC("REQ-3.3,REQ-3.6", "INV-6", "Shutdown wakes idle channels", "Two empty rings",
            "Close or abort while consumers wait", "Both consumers receive end of stream");
    for (bool discard : {false, true}) {
        EncodeFanout queue(2, 1, QueueMode::LockFreeSpsc);
        auto pop = [&](std::size_t ch) { return queue.pop(ch).has_value(); };
        auto a = std::async(std::launch::async, pop, 0U);
        auto b = std::async(std::launch::async, pop, 1U);
        EXPECT_EQ(a.wait_for(std::chrono::milliseconds(10)), std::future_status::timeout);
        EXPECT_EQ(b.wait_for(std::chrono::milliseconds(10)), std::future_status::timeout);
        if (discard) queue.abort();
        else queue.close();
        EXPECT_FALSE(a.get());
        EXPECT_FALSE(b.get());
    }
}

TEST(SpscFanout, ConcurrentShutdown) {
    SV_SPEC("REQ-3.3,REQ-3.6", "INV-1,INV-6", "Shutdown during transfer", "A producer and two active consumers",
            "Close or abort after the first delivery", "Close drains every set and abort leaves only FIFO prefixes");
    for (bool discard : {false, true}) {
        EncodeFanout queue(2, 3, QueueMode::LockFreeSpsc);
        std::promise<void> first;
        auto drain = [&](std::size_t ch) {
            std::size_t count = 0;
            while (auto job = queue.pop(ch)) {
                if (count == 0 && ch == 0) first.set_value();
                EXPECT_EQ(job->frame.info.set_id, count);
                ++count;
            }
            return count;
        };
        auto a = std::async(std::launch::async, drain, 0U);
        auto b = std::async(std::launch::async, drain, 1U);
        std::atomic<bool> stopped{false};
        std::size_t accepted = 0;
        std::thread producer([&] {
            while (!stopped.load()) {
                if (queue.try_push(jobs(2, accepted))) ++accepted;
                else std::this_thread::yield();
            }
        });
        first.get_future().wait();
        if (discard) queue.abort();
        else queue.close();
        stopped.store(true);
        producer.join();
        for (auto count : {a.get(), b.get()}) {
            EXPECT_LE(count, accepted);
            if (!discard) {
                EXPECT_EQ(count, accepted);
            }
        }
        EXPECT_EQ(queue.queue_length(0), 0U);
        EXPECT_EQ(queue.queue_length(1), 0U);
    }
}

using Clock = std::chrono::steady_clock;
using Micros = std::chrono::duration<double, std::micro>;
constexpr std::size_t kChannels = 16;
constexpr std::size_t kSets = 2000;

void measure_fanout(QueueMode mode, const std::string& prefix) {
    EncodeFanout queue(kChannels, 32, mode);
    std::vector<Clock::time_point> starts(kSets);
    std::array<std::vector<Clock::time_point>, kChannels> arrivals;
    std::atomic<std::size_t> ready{0};
    std::vector<std::thread> workers;
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        arrivals[ch].reserve(kSets);
        workers.emplace_back([&, ch] {
            auto& times = arrivals[ch];
            ++ready;
            while (auto item = queue.pop(ch)) {
                const auto now = Clock::now();
                const auto& info = item->frame.info;
                if (info.channel != ch || info.set_id != times.size()) ADD_FAILURE() << "FIFO error";
                times.push_back(now);
            }
        });
    }
    while (ready.load() != kChannels) std::this_thread::yield();
    for (std::size_t i = 0; i < kSets; ++i) {
        starts[i] = Clock::now();
        while (!queue.try_push(jobs(kChannels, i))) std::this_thread::yield();
    }
    queue.close();
    for (auto& worker : workers) worker.join();
    for (const auto& times : arrivals) ASSERT_EQ(times.size(), kSets);

    // One observation per set, including construction and backpressure, excluding thread teardown.
    std::vector<double> latency(kSets);
    Clock::time_point last{};
    for (std::size_t i = 0; i < kSets; ++i) {
        last = arrivals.front()[i];
        for (const auto& times : arrivals) last = std::max(last, times[i]);
        latency[i] = Micros(last - starts[i]).count();
    }
    std::sort(latency.begin(), latency.end());
    const auto percentile = [&](std::size_t per_mille) {
        return latency[(per_mille * kSets + 999) / 1000 - 1];
    };
    SV_METRIC(prefix + "p50_us", percentile(500));
    SV_METRIC(prefix + "p99_us", percentile(990));
    SV_METRIC(prefix + "p999_us", percentile(999));
    SV_METRIC(prefix + "max_us", latency.back());
    const auto elapsed = std::chrono::duration<double>(last - starts.front());
    SV_METRIC(prefix + "throughput_sets_per_s", kSets / elapsed.count());
}

TEST(FanoutBench, MutexAndSpsc) {
    SV_SPEC("REQ-3.3", "INV-1", "Set completion latency", "16 independent encoder consumers",
            "Send 2000 sets through each queue mode", "All channels receive every set in order");
    measure_fanout(QueueMode::Mutex, "mutex_");
    measure_fanout(QueueMode::LockFreeSpsc, "spsc_");
}

struct alignas(64) Counter {
    std::atomic<std::uint64_t> frames{0};
};

// Start all encoder threads together. Include wakeup and drain in both timings.
template<class F>
Clock::time_point run_channels(F work) {
    std::promise<void> start;
    auto signal = start.get_future().share();
    std::atomic<std::size_t> ready{0};
    std::vector<std::thread> workers;
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        workers.emplace_back([&, ch, signal] {
            ++ready;
            signal.wait();
            work(ch);
        });
    }
    while (ready.load() != kChannels) std::this_thread::yield();
    const auto begin = Clock::now();
    start.set_value();
    for (auto& worker : workers) worker.join();
    return begin;
}

TEST(StatusBench, PerFrameAndBatched) {
    SV_SPEC("REQ-3.4", "", "Status publication cost", "16 encoder threads at a simulated 60 fps",
            "Update every frame or publish counters every 50 ms", "The final partial batch preserves all channel rates");
    constexpr std::size_t frames_per_batch = 3;
    sv::StatusSnapshot initial;
    initial.channel_status.resize(kChannels);
    sv::StatusBoard direct(initial), batched(initial);
    std::array<Counter, kChannels> counters{};
    std::size_t before = 0, after = 0;
    const auto direct_start = run_channels([&](std::size_t ch) {
        for (std::size_t frame = 1; frame <= kSets; ++frame) {
            const double seconds = static_cast<double>(frame) / 60.0;
            direct.update([&](sv::StatusSnapshot& status) {
                ++before;
                status.channel_status[ch].encoded_fps = static_cast<double>(frame) / seconds;
            });
        }
    });
    const double direct_us = Micros(Clock::now() - direct_start).count();
    const auto publish = [&](std::size_t frame) {
        const double seconds = static_cast<double>(frame) / 60.0;
        batched.update([&](sv::StatusSnapshot& status) {
            ++after;
            for (std::size_t ch = 0; ch < kChannels; ++ch) {
                const auto count = counters[ch].frames.load(std::memory_order_relaxed);
                status.channel_status[ch].encoded_fps = static_cast<double>(count) / seconds;
            }
        });
    };
    // Use channel zero as the simulated clock. Other channels can lag or
    // lead at intermediate snapshots, as they can in the recorder.
    const auto batched_start = run_channels([&](std::size_t ch) {
        for (std::size_t frame = 1; frame <= kSets; ++frame) {
            counters[ch].frames.fetch_add(1, std::memory_order_relaxed);
            if (!ch && frame % frames_per_batch == 0 && frame < kSets) publish(frame);
        }
    });
    publish(kSets);
    const double batched_us = Micros(Clock::now() - batched_start).count();
    const auto a = direct.snapshot();
    const auto b = batched.snapshot();
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        EXPECT_EQ(counters[ch].frames.load(), kSets);
        EXPECT_DOUBLE_EQ(a.channel_status[ch].encoded_fps, 60.0);
        EXPECT_DOUBLE_EQ(b.channel_status[ch].encoded_fps, a.channel_status[ch].encoded_fps);
    }
    EXPECT_EQ(before, kSets * kChannels);
    EXPECT_EQ(after, (kSets + frames_per_batch - 1) / frames_per_batch);
    SV_METRIC("per_frame_lock_us", direct_us);
    SV_METRIC("batched_atomic_us", batched_us);
    SV_METRIC("board_lock_count_before", before);
    SV_METRIC("board_lock_count_after", after);
    SV_METRIC("speedup_x", direct_us / batched_us);
}

} // namespace
