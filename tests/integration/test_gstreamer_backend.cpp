#include "int_helpers.hpp"
#include "int_spec_doc.hpp"
#include "int_video_fixture.hpp"

#include "sv/media_adapters.hpp"
#include "sv/segment_writer.hpp"
#include "sv/sensor_sources.hpp"
#include "sv/session.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <vector>

namespace {
using namespace std::chrono_literals;

#ifdef SV_HAS_GSTREAMER
TEST(GStreamerBackend, Available) {
    SV_SPEC("REQ-3.1", "", "GStreamer availability", "GStreamer build", "Query backend", "Available");
    EXPECT_TRUE(sv::has_gstreamer_backend());
}

class GStreamerFile : public ::testing::Test {
protected:
    static constexpr int kFrames = 10;
    sv_it::TempDir tmp{"gst"};
    sv::FileSourceConfig file{tmp.path() / "clip 'one' \"two\".avi", false, false, sv::FileBackend::GStreamer};
    sv::VideoConfig video{322, 240};
    sv::BufferPool pool{1, video.i420_bytes()};
    sv::SystemClock clock;
    sv::StopState stop;
    sv::TimePoint t0{clock.now()};

    void SetUp() override {
        ASSERT_TRUE(sv_it::write_barcode_video(file.path, video.width, video.height, kFrames, 25.0, 2));
    }

    sv::ReadVideo read(sv::IVideoSource& source, std::uint64_t tick) {
        return source.read({2, tick, t0, t0 + 40ms * static_cast<std::int64_t>(tick), 40ms, pool, clock, stop});
    }

    void check_frame(const sv::ReadVideo& result, std::uint64_t tick) {
        if (const auto* error = std::get_if<sv::SourceError>(&result)) FAIL() << error->message;
        const auto* frame = std::get_if<sv::PreparedFrame>(&result);
        ASSERT_NE(frame, nullptr);
        EXPECT_EQ(frame->info.channel, 2U);
        EXPECT_EQ(frame->info.set_id, tick);
        EXPECT_EQ(frame->info.source_epoch, tick / kFrames);
        EXPECT_EQ(frame->info.source_seq, tick % kFrames);
        ASSERT_TRUE(frame->info.ready_ns);
        EXPECT_GE(*frame->info.ready_ns, 0);
        EXPECT_FALSE(frame->info.publish_ns);
        ASSERT_TRUE(frame->lease);
        const auto decoded = sv_it::decode_barcode(frame->lease->data(), static_cast<std::size_t>(video.width),
                                                   video.width, video.height);
        ASSERT_EQ(decoded.status, sv_it::BarcodeStatus::Ok);
        EXPECT_EQ(decoded.payload, (sv_it::BarcodePayload{2, static_cast<std::uint32_t>(tick % kFrames), 0}));
    }
};

TEST_F(GStreamerFile, SimulationContract) {
    SV_SPEC("REQ-3.1", "", "File source contract", "One pool slot", "Hold a frame, release and stop",
            "The missing frame advances the stream and stop yields EOF");
    auto source = sv::make_gstreamer_source(video, file);
    const auto traits = source->traits();
    EXPECT_EQ(traits.sync_basis, sv::SyncBasis::Simulation);
    EXPECT_FALSE(traits.live);
    EXPECT_FALSE(traits.exposure_verified);
    EXPECT_EQ(traits.width, video.width);
    EXPECT_EQ(traits.height, video.height);
    EXPECT_DOUBLE_EQ(traits.fps, 25.0);
    {
        const auto first = read(*source, 0);
        ASSERT_NO_FATAL_FAILURE(check_frame(first, 0));
        const auto second = read(*source, 1);
        const auto* missing = std::get_if<sv::Missing>(&second);
        ASSERT_NE(missing, nullptr);
        EXPECT_EQ(missing->reason, "pool_exhausted");
        EXPECT_EQ(missing->info.source_seq, 1U);
        EXPECT_EQ(missing->info.set_id, 1U);
    }
    check_frame(read(*source, 2), 2);
    source->request_stop();
    EXPECT_TRUE(std::holds_alternative<sv::Eof>(read(*source, 3)));
}

TEST_F(GStreamerFile, FiniteStream) {
    SV_SPEC("REQ-3.1", "", "Finite playback", "Ten frames", "Drain without looping", "EOF after ten frames");
    auto source = sv::make_gstreamer_source(video, file);
    for (std::uint64_t i = 0; i < kFrames; ++i) {
        ASSERT_NO_FATAL_FAILURE(check_frame(read(*source, i), i));
    }
    EXPECT_TRUE(std::holds_alternative<sv::Eof>(read(*source, kFrames)));
}

TEST_F(GStreamerFile, RejectsDimensionMismatch) {
    SV_SPEC("REQ-3.1", "", "Dimension validation", "Wrong width", "Read a frame", "Source error");
    video.width -= 2;
    auto source = sv::make_gstreamer_source(video, file);
    EXPECT_TRUE(std::holds_alternative<sv::SourceError>(read(*source, 0)));
    EXPECT_EQ(pool.available(), 1U);
}

TEST_F(GStreamerFile, ReportsDecodeFailure) {
    SV_SPEC("REQ-3.1", "", "Decoder errors", "Invalid media", "Read a looping file", "Source error");
    sv_it::write_text(file.path, "invalid media");
    file.loop = true;
    auto source = sv::make_gstreamer_source(video, file);
    const auto result = read(*source, 0);
    ASSERT_TRUE(std::holds_alternative<sv::SourceError>(result));
    EXPECT_FALSE(std::get<sv::SourceError>(result).message.empty());
}

TEST_F(GStreamerFile, RequestCancellation) {
    SV_SPEC("REQ-3.1", "", "Read cancellation", "Active playback", "Cancel the request", "EOF");
    auto source = sv::make_gstreamer_source(video, file);
    ASSERT_NO_FATAL_FAILURE(check_frame(read(*source, 0), 0));
    stop.request_stop();
    EXPECT_TRUE(std::holds_alternative<sv::Eof>(read(*source, 1)));
    EXPECT_EQ(pool.available(), pool.capacity());
}

TEST_F(GStreamerFile, RewindPreservesPixels) {
    SV_SPEC("REQ-3.1", "INV-6", "Looping playback", "Ten barcoded frames", "Read five epochs",
            "Frame zero repeats byte for byte and the barcode matches each sequence");
    file.loop = true;
    auto source = sv::make_gstreamer_source(video, file);
    std::vector<std::uint8_t> reference;
    double max_wrap_ms = 0;
    for (std::uint64_t i = 0; i < 5 * kFrames; ++i) {
        SCOPED_TRACE(i);
        const auto start = clock.now();
        const auto result = read(*source, i);
        const std::chrono::duration<double, std::milli> elapsed = clock.now() - start;
        ASSERT_NO_FATAL_FAILURE(check_frame(result, i));
        if (i % kFrames != 0) continue;
        const auto& bytes = std::get<sv::PreparedFrame>(result).lease->bytes;
        if (i == 0) {
            reference = bytes;
        } else {
            EXPECT_EQ(bytes, reference);
            max_wrap_ms = std::max(max_wrap_ms, elapsed.count());
        }
    }
    EXPECT_EQ(pool.available(), pool.capacity());
    SV_METRIC("max_wrap_ms", max_wrap_ms);
}

TEST(GStreamerBackend, ThreeChannelSession) {
    SV_SPEC("REQ-3.1,REQ-3.3,REQ-3.7", "INV-1,INV-2", "GStreamer to x264 session",
            "Three channels at 25 fps", "Record 30 frames to EOF", "Two aligned segments with SPS/PPS and IDR");
    sv_it::TempDir tmp{"gst_session"};
    sv::Config config;
    config.video = sv::VideoConfig{320, 240};
    config.out = tmp.path() / "out";
    config.network.enabled = false;
    config.segment_ns = 1'000'000'000;
    config.codec = sv::Codec::X264;
    sv::FileSourceConfig file{tmp.path() / "input.avi", false, false, sv::FileBackend::GStreamer};
    ASSERT_TRUE(sv_it::write_barcode_video(file.path, 320, 240, 30, 25.0));
    config.sources.assign(3, file);
    sv::validate_config(config);
    sv::SessionResources resources;
    for (int i = 0; i < 3; ++i) {
        resources.sources.push_back(sv::make_gstreamer_source(config.video, file));
        resources.encoders.push_back(sv::make_x264_encoder(config.video));
    }
    resources.sensor = std::make_unique<sv::SimulatedSensorSource>();
    sv::SystemClock clock;
    sv::StatusBoard board;
    {
        sv::Session session(config, "gst", std::move(resources), clock, board);
        ASSERT_TRUE(sv_it::run_until_finished(session, 60s));
    }
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(config.out), 0U);
    sv_it::InspectOptions options;
    options.channels = 3;
    options.segment_ns = config.segment_ns;
    sv_it::RunReport run;
    ASSERT_NO_FATAL_FAILURE(sv_it::inspect_run(config.out / "run_gst", options, run));
    ASSERT_EQ(run.segments.size(), 2U);
    for (const auto& segment : run.segments) {
        for (const auto& channel : segment.frames) {
            ASSERT_FALSE(channel.empty());
            for (const auto& row : channel) {
                EXPECT_EQ(row.source_epoch, 0U);
                EXPECT_EQ(row.source_seq, row.set_id);
            }
        }
    }
    sv_it::expect_board_matches_run(board.snapshot(), run, config.out, "gst");
    SV_METRIC("accepted_sets", run.accepted_ids().size());
}
#else
TEST(GStreamerBackend, Unavailable) {
    EXPECT_FALSE(sv::has_gstreamer_backend());
    EXPECT_THROW((void)sv::make_gstreamer_source({}, {}), std::runtime_error);
}
#endif
} // namespace
