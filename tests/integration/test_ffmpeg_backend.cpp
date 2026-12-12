#include "int_helpers.hpp"
#include "int_spec_doc.hpp"
#include "int_video_fixture.hpp"

#include "sv/media_adapters.hpp"
#include "sv/segment_writer.hpp"
#include "sv/sensor_sources.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <vector>

namespace {

#ifdef SV_HAS_FFMPEG
namespace fs = std::filesystem;
using namespace std::chrono_literals;

std::string quoted_path(const fs::path& path) {
    std::string result = "'";
    for (char c : path.string()) result += c == '\'' ? "'\\''" : std::string(1, c);
    return result + "'";
}

bool transcode(const fs::path& input, const fs::path& output, const std::string& options) {
    const auto command = "ffmpeg -nostdin -v error -i " + quoted_path(input) +
                         " -c:v libx264 -threads 1 -bf 2 -x264-params b-adapt=0 " +
                         options + " " + quoted_path(output);
    return std::system(command.c_str()) == 0;
}

class FfmpegBackend : public testing::Test {
protected:
    sv_it::TempDir tmp{"ffmpeg"};
    const fs::path avi = tmp.path() / "input.avi";
    const fs::path mp4 = tmp.path() / "input.mp4";
    const sv::VideoConfig video{322, 240};
    sv::SystemClock clock;
    sv::StopState stop;
    sv::BufferPool pool{1, video.i420_bytes()};
    const sv::TimePoint t0 = clock.now();
    sv::VideoRequest request{2, 0, t0, t0, 40ms, pool, clock, stop};

    void SetUp() override {
        ASSERT_TRUE(sv_it::write_barcode_video(avi, video.width, video.height, 9, 25, 2));
    }
};

TEST(FfmpegAvailability, Linked) {
    SV_SPEC("REQ-3.1", "INV-1", "Native decoder", "FFmpeg linked", "Query backend", "Available");
    EXPECT_TRUE(sv::has_ffmpeg_backend());
}

TEST_F(FfmpegBackend, MjpegMetadataPoolPressureAndStop) {
    SV_SPEC("REQ-3.1", "INV-1", "File source contract", "One buffer and MJPEG input",
            "Hold the first lease and request another frame", "Missing advances the sequence and stop ends reads");
    auto source = sv::make_ffmpeg_source(video, {avi});
    const auto traits = source->traits();
    EXPECT_EQ(traits.sync_basis, sv::SyncBasis::Simulation);
    EXPECT_FALSE(traits.live);
    EXPECT_FALSE(traits.exposure_verified);
    EXPECT_EQ(traits.width, video.width);
    EXPECT_EQ(traits.height, video.height);
    EXPECT_DOUBLE_EQ(traits.fps, 25);
    {
        auto first = source->read(request);
        auto* frame = std::get_if<sv::PreparedFrame>(&first);
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->lease);
        EXPECT_EQ(frame->info.channel, 2U);
        ASSERT_TRUE(frame->info.ready_ns);
        EXPECT_LE(*frame->info.ready_ns, sv::relative_ns(clock.now(), t0));
        EXPECT_FALSE(frame->info.publish_ns);
        request.tick = 1;
        const auto start = clock.now();
        auto result = source->read(request);
        EXPECT_LT(clock.now() - start, 1s);
        const auto* missing = std::get_if<sv::Missing>(&result);
        ASSERT_NE(missing, nullptr);
        EXPECT_EQ(missing->reason, "pool_exhausted");
        EXPECT_EQ(missing->info.source_seq, 1U);
        EXPECT_EQ(missing->info.set_id, 1U);
    }
    request.tick = 2;
    auto next = source->read(request);
    ASSERT_EQ(std::get<sv::PreparedFrame>(next).info.source_seq, 2U);
    source->request_stop();
    EXPECT_TRUE(std::holds_alternative<sv::Eof>(source->read(request)));
    stop.request_stop();
    EXPECT_TRUE(std::holds_alternative<sv::Eof>(sv::make_ffmpeg_source(video, {avi})->read(request)));
}

TEST_F(FfmpegBackend, DelayedFramesAndSixEpochs) {
    SV_SPEC("REQ-3.1", "INV-1", "H.264 rewind", "Nine barcoded frames with B-frames",
            "Decode six epochs", "Every barcode, timestamp and first frame repeats exactly");
    ASSERT_TRUE(transcode(avi, mp4, "-pix_fmt yuv420p -video_track_timescale 1000"));
    auto source = sv::make_ffmpeg_source(video, {mp4, true});
    std::vector<std::uint8_t> first;
    double max_wrap_ms = 0;
    for (request.tick = 0; request.tick < 54; ++request.tick) {
        const auto seq = request.tick % 9;
        const auto start = clock.now();
        auto result = source->read(request);
        const auto elapsed = std::chrono::duration<double, std::milli>(clock.now() - start).count();
        const auto& frame = std::get<sv::PreparedFrame>(result);
        EXPECT_EQ(frame.info.source_epoch, request.tick / 9);
        EXPECT_EQ(frame.info.source_seq, seq);
        EXPECT_EQ(frame.info.set_id, request.tick);
        EXPECT_EQ(frame.info.source_pts, static_cast<std::int64_t>(seq * 40));
        EXPECT_EQ(frame.info.timebase, "1/1000");
        ASSERT_TRUE(frame.lease);
        const auto* pixels = frame.lease->data();
        const auto code = sv_it::decode_barcode(pixels, static_cast<std::size_t>(video.width),
                                                 video.width, video.height);
        ASSERT_EQ(code.status, sv_it::BarcodeStatus::Ok);
        EXPECT_EQ(code.payload, sv_it::payload_for(2, seq, 0));
        if (request.tick == 0) first.assign(pixels, pixels + video.i420_bytes());
        else if (seq == 0) {
            max_wrap_ms = std::max(max_wrap_ms, elapsed);
            EXPECT_TRUE(std::equal(first.begin(), first.end(), pixels));
        }
    }
    SV_METRIC("max_wrap_ms", max_wrap_ms);
}

TEST_F(FfmpegBackend, InvalidInputs) {
    SV_SPEC("REQ-3.1", "INV-1", "Input validation", "Missing file, wrong dimensions or 4:4:4 input",
            "Read frame", "SourceError without consuming a lease");
    EXPECT_TRUE(std::holds_alternative<sv::SourceError>(sv::make_ffmpeg_source(video, {mp4})->read(request)));
    EXPECT_TRUE(std::holds_alternative<sv::SourceError>(sv::make_ffmpeg_source({}, {avi})->read(request)));
    ASSERT_TRUE(transcode(avi, mp4, "-pix_fmt yuv444p"));
    EXPECT_TRUE(std::holds_alternative<sv::SourceError>(sv::make_ffmpeg_source(video, {mp4})->read(request)));
    EXPECT_TRUE(pool.try_acquire());
}

TEST_F(FfmpegBackend, ThreeChannel1080pSession) {
    SV_SPEC("REQ-3.1,REQ-3.2,REQ-3.3", "INV-1,INV-2", "1080p recording", "Three single-thread decoders",
            "Record through x264 and inspect segments", "All frames aligned and decodable with no partial files");
    fs::path input = "/home/wooch/sv-data/samples/H/channel_0.mp4";
    if (!fs::is_regular_file(input)) {
        ASSERT_TRUE(transcode(avi, mp4, "-vf scale=1920:1080 -pix_fmt yuv420p"));
        input = mp4;
    }
    sv::Config config;
    config.video.fps_num = 30;
    config.prefetch_ms = 500;
    config.max_sets = 9;
    config.out = tmp.path() / "out";
    config.network.enabled = false;
    const sv::FileSourceConfig file{input, false, false, sv::FileBackend::FfmpegCpu, 1};
    config.sources.assign(3, file);
    sv::validate_config(config);
    sv::SessionResources resources;
    for (std::size_t ch = 0; ch < config.sources.size(); ++ch) {
        resources.sources.push_back(sv::make_ffmpeg_source(config.video, file));
        resources.encoders.push_back(sv::make_x264_encoder(config.video));
    }
    resources.sensor = std::make_unique<sv::SimulatedSensorSource>();
    sv::StatusBoard board;
    // Long timed waits can wake several milliseconds apart on WSL. Keep
    // the final wait short while measuring actual publication times.
    struct SessionClock final : sv::IClock {
        sv::TimePoint now() const noexcept override { return sv::Clock::now(); }
        bool wait_until(sv::TimePoint deadline, sv::StopState& cancellation) override {
            if (deadline - now() > 100ms && !cancellation.wait_until(deadline - 30ms)) return false;
            return cancellation.wait_until(deadline);
        }
    } session_clock;
    {
        sv::Session session(config, "ffmpeg", std::move(resources), session_clock, board);
        ASSERT_TRUE(sv_it::run_until_finished(session, 60s));
    }
    EXPECT_TRUE(sv_it::part_paths(config.out).empty());
    sv_it::RunReport run;
    sv_it::InspectOptions options{3, config.segment_ns, config.video.fps_num};
    ASSERT_NO_FATAL_FAILURE(sv_it::inspect_run(config.out / "run_ffmpeg", options, run));
    ASSERT_EQ(run.segments.size(), 1U);
    const auto& segment = run.segments.front();
    ASSERT_EQ(run.accepted_ids().size(), *config.max_sets);
    SV_METRIC("accepted_sets", run.accepted_ids().size());
    sv::BufferPool output_pool(1, config.video.i420_bytes());
    for (std::size_t ch = 0; ch < 3; ++ch) {
        const auto path = segment.dir / ("channel_" + std::to_string(ch) + ".h264");
        EXPECT_TRUE(sv_it::idr_prefix_error(sv_it::read_bytes(path)).empty());
        auto decoder = sv::make_ffmpeg_source(config.video, {path});
        sv::VideoRequest read{ch, 0, t0, t0, 33333333ns, output_pool, clock, stop};
        ASSERT_EQ(segment.frames[ch].size(), *config.max_sets);
        for (const auto& row : segment.frames[ch]) {
            EXPECT_EQ(row.source_epoch, 0U);
            EXPECT_EQ(row.source_seq, read.tick);
            EXPECT_EQ(row.set_id, read.tick);
            ASSERT_TRUE(std::holds_alternative<sv::PreparedFrame>(decoder->read(read)));
            ++read.tick;
        }
        EXPECT_TRUE(std::holds_alternative<sv::Eof>(decoder->read(read)));
    }
}
#else
TEST(FfmpegAvailability, Disabled) {
    SV_SPEC("REQ-3.1", "INV-1", "Optional backend", "No FFmpeg", "Construct source", "Throws");
    EXPECT_FALSE(sv::has_ffmpeg_backend());
    EXPECT_THROW(sv::make_ffmpeg_source({}, {}), std::runtime_error);
}
#endif

} // namespace
