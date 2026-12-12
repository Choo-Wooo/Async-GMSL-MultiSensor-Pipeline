#include "spec_doc.hpp"
#include "sv/bounded_queue.hpp"
#include "sv/config.hpp"
#include "sv/encode_fanout.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <stdexcept>
#include <sys/resource.h>
#include <unistd.h>

namespace {
using namespace sv;

HwFrameHandle tracked(int& releases) {
    HwFrameHandle hw;
    hw.kind = FrameMemoryKind::CudaHwFrame;
    hw.owner = std::shared_ptr<void>(new int{}, [&releases](int* p) {
        delete p;
        ++releases;
    });
    return hw;
}

TEST(FramePayload, LeaseOrLastHardwareOwner) {
    SV_SPEC("REQ-3.1", "", "Payload ownership", "An empty frame", "Attach a lease then a shared handle",
            "Only live payloads count and the last owner releases once");
    int releases = 0;
    {
        PreparedFrame frame;
        EXPECT_FALSE(frame.has_payload());
        BufferPool pool(1, 16);
        frame.lease = pool.try_acquire();
        EXPECT_TRUE(frame.has_payload());
        frame.lease.reset();
        EXPECT_FALSE(frame.has_payload());
        {
            auto handle = tracked(releases);
            frame.hw = handle;
        }
        EXPECT_TRUE(frame.has_payload());
        EXPECT_EQ(releases, 0);
    }
    EXPECT_EQ(releases, 1);
}

TEST(FramePayload, QueueDrainAndAbort) {
    SV_SPEC("REQ-3.1", "", "Queue lifetime", "Two owned frames", "Pop one and abort",
            "Only the queued frame is released before the consumer finishes");
    int popped = 0, discarded = 0;
    {
        BoundedQueue<PreparedFrame> queue(2);
        PreparedFrame frame;
        frame.hw = tracked(popped);
        ASSERT_TRUE(queue.try_push(std::move(frame)));
        EXPECT_FALSE(frame.has_payload());
        frame.hw = tracked(discarded);
        ASSERT_TRUE(queue.try_push(std::move(frame)));
        auto item = queue.try_pop();
        ASSERT_TRUE(item && item->has_payload());
        queue.abort();
        EXPECT_EQ(discarded, 1);
        EXPECT_EQ(popped, 0);
    }
    EXPECT_EQ(popped, 1);
    EXPECT_EQ(discarded, 1);
}

TEST(FramePayload, FanoutDrainAndAbort) {
    SV_SPEC("REQ-3.1", "", "Fanout lifetime", "Two channel jobs", "Consume channel zero and abort",
            "Each channel releases its own hardware frame exactly once");
    int popped = 0, discarded = 0;
    {
        EncodeFanout fanout(2, 1);
        std::vector<EncodeJob> jobs(2);
        jobs[0].frame.hw = tracked(popped);
        jobs[1].frame.info.channel = 1;
        jobs[1].frame.hw = tracked(discarded);
        ASSERT_TRUE(fanout.try_push(std::move(jobs)));
        auto job = fanout.pop(0);
        ASSERT_TRUE(job && job->frame.has_payload());
        fanout.abort();
        EXPECT_EQ(discarded, 1);
        EXPECT_EQ(popped, 0);
    }
    EXPECT_EQ(popped, 1);
    EXPECT_EQ(discarded, 1);
}

TEST(FramePayload, DmaBufDescriptorLifetime) {
    SV_SPEC("REQ-3.1", "", "Descriptor ownership", "A stand-in file descriptor", "Move the DMA handle",
            "The descriptor remains valid until the last owner closes it");
    const int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    ASSERT_GE(fd, 0);
    int releases = 0;
    {
        HwFrameHandle hw;
        hw.kind = FrameMemoryKind::DmaBuf;
        hw.dmabuf_fd = fd;
        hw.owner = std::shared_ptr<void>(new int(fd), [&](int* p) {
            EXPECT_EQ(close(*p), 0);
            delete p;
            ++releases;
        });
        PreparedFrame frame;
        frame.hw = std::move(hw);
        EXPECT_TRUE(frame.has_payload());
        EXPECT_EQ(frame.hw.kind, FrameMemoryKind::DmaBuf);
        EXPECT_EQ(frame.hw.dmabuf_fd, fd);
        EXPECT_GE(fcntl(frame.hw.dmabuf_fd, F_GETFD), 0);
    }
    EXPECT_EQ(releases, 1);
    EXPECT_EQ(fcntl(fd, F_GETFD), -1);
    EXPECT_EQ(errno, EBADF);
}

TEST(FramePayload, ChannelBounds) {
    SV_SPEC("REQ-3.1", "", "Channel bounds", "Default configuration", "Validate zero through 17 channels",
            "Only one through sixteen are accepted");
    Config c;
    EXPECT_EQ(c.sources.size(), 3U);
    c.sources.clear();
    EXPECT_THROW(validate_config(c), std::invalid_argument);
    for (std::size_t n = 1; n <= 16; ++n) {
        c.sources.emplace_back(SyntheticSourceConfig{});
        EXPECT_NO_THROW(validate_config(c)) << n;
    }
    c.sources.emplace_back(SyntheticSourceConfig{});
    EXPECT_THROW(validate_config(c), std::invalid_argument);
}

struct Measurement {
    double ms, p99_us;
    long faults;
};

long minor_faults() {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) throw std::runtime_error("getrusage failed");
    return usage.ru_minflt;
}

template<class Cycle>
Measurement measure(Cycle cycle) {
    using Clock = std::chrono::steady_clock;
    std::array<double, 120> latency{};
    const auto before = minor_faults();
    const auto start = Clock::now();
    for (auto& us : latency) {
        const auto t = Clock::now();
        cycle();
        us = std::chrono::duration<double, std::micro>(Clock::now() - t).count();
    }
    const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    const auto faults = minor_faults() - before;
    std::sort(latency.begin(), latency.end());
    return {ms, latency[(99 * latency.size() - 1) / 100], faults};
}

TEST(BufferPoolBench, FixedPoolVsPerFrameDynamicAlloc1080pI420) {
    SV_SPEC("REQ-3.1", "", "1080p I420 allocation cost", "120 frames at four channels and 30 fps",
            "Write one byte per page with reuse and fresh vectors", "Reuse incurs fewer minor faults");
    constexpr std::size_t bytes = 3'110'400;
    const long page = sysconf(_SC_PAGESIZE);
    ASSERT_GT(page, 0);
    const auto touch = [page](volatile std::uint8_t* data) {
        for (std::size_t i = 0; i < bytes; i += static_cast<std::size_t>(page)) data[i] = 1;
        data[bytes - 1] = 1;
    };
    BufferPool pool(1, bytes);
    const auto reuse = [&] {
        auto lease = pool.try_acquire();
        if (!lease) throw std::runtime_error("pool exhausted");
        touch(lease->data());
    };
    (void)measure(reuse); // Warm the slot, clock and measurement path.
    const auto fixed = measure(reuse);
    const auto dynamic = measure([&] {
        std::vector<std::uint8_t> frame(bytes);
        touch(frame.data());
    });
    SV_METRIC("pool_total_ms", fixed.ms);
    SV_METRIC("dyn_total_ms", dynamic.ms);
    SV_METRIC("pool_p99_us", fixed.p99_us);
    SV_METRIC("dyn_p99_us", dynamic.p99_us);
    SV_METRIC("pool_minflt", fixed.faults);
    SV_METRIC("dyn_minflt", dynamic.faults);
    SV_METRIC("speedup_x", dynamic.ms / fixed.ms);
    EXPECT_LT(fixed.faults, dynamic.faults);
}
} // namespace
