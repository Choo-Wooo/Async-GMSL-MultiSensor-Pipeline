#include "sv/encode_fanout.hpp"
#include "sv/frame_set_assembler.hpp"

#include "fake_clock.hpp"
#include "fake_sources.hpp"
#include "spec_doc.hpp"

#include <gtest/gtest.h>

namespace {
using namespace sv;
using Batch = std::vector<std::optional<ReadVideo>>;

PreparedFrame frame(std::int64_t pub, std::optional<std::int64_t> hw = {}) {
    PreparedFrame value;
    value.info.publish_ns = pub;
    value.info.hardware_time = hw;
    return value;
}

TEST(RecordingPolicy, CudaRequiresDirectDecodeAndNvenc) {
    SV_SPEC("REQ-3.1", "INV-7", "Reject incompatible CUDA frames",
            "A CUDA file source", "Validate codec and preload combinations",
            "Only direct decoding into an NVENC encoder is supported");
    Config config;
    config.sources.emplace_back(FileSourceConfig{"video.mp4", false, false, FileBackend::FfmpegCuda});
    for (const auto codec : {Codec::X264, Codec::Raw, Codec::Null}) {
        config.codec = codec;
        EXPECT_THROW(validate_config(config), std::invalid_argument);
    }
    for (const auto codec : {Codec::H264Nvenc, Codec::HevcNvenc}) {
        config.codec = codec;
        EXPECT_NO_THROW(validate_config(config));
    }
    std::get<FileSourceConfig>(config.sources.back()).preloaded = true;
    EXPECT_THROW(validate_config(config), std::invalid_argument);
}

TEST(RecordingPolicy, SessionUsesHardwareClockAndOnlyAllocatesNeededPools) {
    SV_SPEC("REQ-3.1,REQ-3.2", "INV-4,INV-7", "Source traits drive the recording session",
            "Two synchronized host publications with hardware timestamps 3 ms apart",
            "Start one tick with a source-owned pool and a normal source",
            "Hardware offset rejects the tick and only the normal channel gets a full pool");
    auto config = test::make_test_config("unused");
    config.max_sets = 1;
    test::FakeClock clock(test::WaitMode::AutoAdvance);
    StatusBoard board;
    SessionResources resources;
    for (std::size_t i = 0; i < 2; ++i) {
        test::FakeVideoScript script;
        script.traits.sync_basis = SyncBasis::Hardware;
        script.traits.clock_domain = "ptp0";
        script.traits.reference_event = "exposure";
        script.traits.owns_pool = i == 0;
        script.hardware_offset_ns = i == 0 ? 0 : 3'000'000;
        script.stamp = [&config](FrameInfo&, const VideoRequest& request) {
            EXPECT_EQ(request.pool.capacity(), request.channel == 0 ? 1U : config.pool_slots);
            auto lease = request.pool.try_acquire();
            ASSERT_TRUE(lease);
            EXPECT_EQ(lease->size(), request.channel == 0 ? 64U : config.video.i420_bytes());
        };
        resources.sources.push_back(std::make_unique<test::FakeVideoSource>(script));
        resources.encoders.push_back(std::make_unique<test::FakeEncoder>());
    }
    resources.sensor = std::make_unique<test::FakeSensorSource>();
    resources.sink_factory = test::make_recording_sink_factory(std::make_shared<test::SinkLog>());
    Session session(config, "hardware", std::move(resources), clock, board);
    session.start();
    session.join();
    const auto sync = board.snapshot().sync_status;
    EXPECT_EQ(sync.sync_basis, SyncBasis::Hardware);
    EXPECT_EQ(sync.dropped.offset, 1U);
    EXPECT_DOUBLE_EQ(sync.max_offset_ms, 3.0);
}

TEST(FrameSetAssembler, HardwareUsesCommonTimestampsOrFallsBackForWholeSet) {
    SV_SPEC("REQ-3.2", "INV-4", "Hardware offset and fallback",
            "Two frames with independent publication and hardware times",
            "Vary basis, hardware spread and presence", "Only a complete hardware clock overrides host spread");
    const auto assemble = [](SyncBasis basis, std::int64_t pub, std::optional<std::int64_t> hw) {
        Batch batch(2);
        batch[0] = frame(0, 1'000'000'000);
        batch[1] = frame(pub, hw);
        return FrameSetAssembler(2, 2'000'000, basis).assemble(0, 0, 0, 20'000'000, std::move(batch));
    };
    auto close = assemble(SyncBasis::Hardware, 8'000'000, 1'002'000'000);
    EXPECT_TRUE(close.record.accepted());
    EXPECT_EQ(close.record.offset_ns, 2'000'000);
    EXPECT_EQ(close.record.lateness_ns, 8'000'000);
    EXPECT_EQ(assemble(SyncBasis::Hardware, 0, 1'002'000'001).record.drop_reason, DropReason::Offset);
    EXPECT_EQ(assemble(SyncBasis::Hardware, 8'000'000, {}).record.offset_ns, 8'000'000);
    for (const auto basis : {SyncBasis::Simulation, SyncBasis::HostObservation, SyncBasis::SourceClock})
        EXPECT_EQ(assemble(basis, 8'000'000, 1'000'000'000).record.drop_reason, DropReason::Offset);
}

TEST(FrameSetAssembler, PreserveExcludesLateAndMissingChannelsAndChecksSurvivors) {
    SV_SPEC("REQ-3.2", "INV-3,INV-4", "Partial sets use only timely frames",
            "A late frame, a timeout and two hardware timestamps",
            "Compare strict and preserve decisions", "Only valid channels reach encoding within the offset bound");
    const auto assemble = [](DropPolicy policy, std::int64_t spread) {
        Batch batch(4);
        batch[0] = frame(0, 0);
        batch[1] = frame(20'000'001);
        batch[3] = frame(10'000'000, spread);
        return FrameSetAssembler(4, 2'000'000, SyncBasis::Hardware, policy)
            .assemble(1, 0, 0, 20'000'000, std::move(batch));
    };
    auto partial = assemble(DropPolicy::PreserveAvailable, 10);
    EXPECT_TRUE(partial.record.accepted());
    EXPECT_EQ(partial.record.missing_mask, 6U);
    EXPECT_EQ(partial.record.offset_ns, 10);
    ASSERT_EQ(partial.jobs.size(), 2U);
    EXPECT_EQ(partial.jobs[0].frame.info.channel, 0U);
    EXPECT_EQ(partial.jobs[1].frame.info.channel, 3U);
    EXPECT_EQ(assemble(DropPolicy::StrictAllChannels, 10).record.drop_reason, DropReason::Timeout);
    EXPECT_EQ(assemble(DropPolicy::PreserveAvailable, 2'000'001).record.drop_reason, DropReason::Offset);
    FrameSetAssembler preserve(4, 2'000'000, SyncBasis::Simulation, DropPolicy::PreserveAvailable);
    EXPECT_EQ(preserve.assemble(2, 0, 0, 10, Batch(4)).record.drop_reason, DropReason::Timeout);
}

TEST(EncodeFanout, PartialAdmissionIsAtomicAcrossSelectedChannels) {
    SV_SPEC("REQ-3.3", "INV-1,INV-3", "Sparse channel admission",
            "Three encoder queues with one full", "Admit a subset in both queue modes",
            "Full selected channels reject the whole batch and skipped channels are untouched");
    for (auto mode : {QueueMode::Mutex, QueueMode::LockFreeSpsc}) {
        EncodeFanout fanout(3, 1, mode, DropPolicy::PreserveAvailable);
        const auto jobs = [](std::initializer_list<std::size_t> indices) {
            std::vector<EncodeJob> result;
            for (auto i : indices) result.emplace_back().frame.info.channel = i;
            return result;
        };
        ASSERT_TRUE(fanout.try_push(jobs({1})));
        EXPECT_FALSE(fanout.try_push(jobs({0, 1, 2})));
        EXPECT_FALSE(fanout.try_push(jobs({0, 0})));
        EXPECT_FALSE(fanout.try_push(jobs({3})));
        ASSERT_TRUE(fanout.try_push(jobs({0, 2})));
        fanout.close();
        for (std::size_t i = 0; i < 3; ++i) {
            auto value = fanout.pop(i);
            ASSERT_TRUE(value);
            EXPECT_EQ(value->frame.info.channel, i);
            EXPECT_FALSE(fanout.pop(i));
        }
    }
}

} // namespace
