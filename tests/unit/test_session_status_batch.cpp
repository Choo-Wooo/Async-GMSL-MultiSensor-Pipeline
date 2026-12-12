#include "sv/session.hpp"

#include "fake_clock.hpp"
#include "fake_sources.hpp"
#include "spec_doc.hpp"
#include "test_support.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>

namespace {

TEST(SessionStatusBatch, ValidatesModeAndInterval) {
    SV_SPEC("REQ-3.4", "INV-3", "Status batch configuration",
            "Default queue and status settings", "Select zero, negative and overflowing intervals",
            "Zero is allowed and invalid settings are rejected before starting");
    sv::Config config;
    EXPECT_EQ(config.queue_mode, sv::QueueMode::Mutex);
    EXPECT_EQ(config.status_batch_ms, 50);
    config.status_batch_ms = -1;
    EXPECT_THROW(sv::validate_config(config), std::invalid_argument);
    config.status_batch_ms = std::numeric_limits<std::int64_t>::max();
    EXPECT_THROW(sv::validate_config(config), std::invalid_argument);
    config.status_batch_ms = 0;
    EXPECT_NO_THROW(sv::validate_config(config));
    config.queue_mode = static_cast<sv::QueueMode>(99);
    EXPECT_THROW(sv::validate_config(config), std::invalid_argument);
}

TEST(SessionStatusBatch, PublishesOnDeadlineCommitStopAndDrain) {
    SV_SPEC("REQ-3.4,REQ-3.6", "INV-1,INV-6", "Status cadence and final counters",
            "Manual 25 fps clock and two encoders retaining all outputs until flush",
            "Advance four ticks, commit, stop and join with 0 and 50 ms batches",
            "Pending ticks publish on commit and stop, and join includes delayed output");
    using namespace std::chrono_literals;
    for (const auto interval : {0, 50}) {
        SCOPED_TRACE(interval);
        sv::test::FakeClock clock;
        sv::StatusBoard board;
        auto config = sv::test::make_test_config("unused");
        config.prefetch_ms = 0;
        config.queue_depth = 4;
        config.queue_mode = sv::QueueMode::LockFreeSpsc;
        config.status_batch_ms = interval;
        sv::SessionResources resources;
        for (std::size_t i = 0; i < config.sources.size(); ++i) {
            sv::test::FakeVideoScript video;
            video.epoch_change_ticks = {1};
            resources.sources.push_back(std::make_unique<sv::test::FakeVideoSource>(video));
            sv::test::FakeEncoderScript encoder;
            encoder.delay_frames = 4;
            resources.encoders.push_back(std::make_unique<sv::test::FakeEncoder>(encoder));
        }
        resources.sensor = std::make_unique<sv::test::FakeSensorSource>();
        auto log = std::make_shared<sv::test::SinkLog>();
        sv::CommitHandler commit;
        resources.sink_factory = [&](const sv::Config&, sv::RunInfo, sv::CommitHandler handler) {
            commit = std::move(handler);
            return std::make_unique<sv::test::RecordingSegmentSink>(log, false);
        };
        sv::Session session(config, "batch", std::move(resources), clock, board);
        session.start();
        // At 0, 40, 80 and 120 ms. The first tick is committed separately.
        constexpr std::array<std::uint64_t, 4> batched{0, 1, 3, 3};
        for (std::size_t count = 1; count <= batched.size(); ++count) {
            if (count > 1) clock.advance(40ms);
            ASSERT_TRUE(sv::test::eventually([&] {
                std::lock_guard<std::mutex> lock(log->mutex);
                return log->set_records == count;
            }));
            const auto snapshot = board.snapshot();
            const auto published = interval == 0 ? count : batched[count - 1];
            EXPECT_EQ(snapshot.sync_status.expected_sets, published);
            if (count == 1) {
                sv::SegmentManifest manifest;
                manifest.complete = true;
                manifest.run_id = "batch";
                commit(manifest);
                EXPECT_EQ(board.snapshot().sync_status.expected_sets, 1U);
            }
        }
        session.request_stop();
        const auto stopped = board.snapshot();
        EXPECT_EQ(stopped.sync_status.expected_sets, 4U);
        EXPECT_FALSE(stopped.sync_status.locked);
        session.join();
        const auto final = board.snapshot();
        EXPECT_EQ(final.sync_status.accepted_sets, 4U);
        EXPECT_TRUE(final.sync_status.last_valid_time);
        ASSERT_EQ(final.channel_status.size(), 2U);
        for (const auto& channel : final.channel_status) {
            EXPECT_EQ(channel.queue_length, 0U);
            EXPECT_EQ(channel.source_epoch, 1U);
            EXPECT_DOUBLE_EQ(channel.fps, 25.0);
            EXPECT_DOUBLE_EQ(channel.encoded_fps, 25.0);
        }
    }
}

} // namespace
