#include "int_helpers.hpp"
#include "int_spec_doc.hpp"
#include "int_video_fixture.hpp"
#include "sv/media_adapters.hpp"
#include "sv/segment_writer.hpp"
#include "sv/sensor_sources.hpp"
#include "sv/session.hpp"

#ifdef SV_HAS_FFMPEG
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}
#endif

namespace {

class CudaNvenc : public testing::Test {
protected:
    void SetUp() override {
        if (!sv::has_cuda_nvenc_backend()) GTEST_SKIP() << "CUDA/NVENC unavailable";
        video.fps_num = 30;
        for (int i = 0; i < 4; ++i) {
            if (!std::filesystem::exists(sample(i).path)) {
                root = tmp.path();
                video.width = 320;
                video.height = 240;
                frame_count = 65;
                cv::VideoWriter writer(sample(0).path.string(), cv::VideoWriter::fourcc('a','v','c','1'),
                                       30, {video.width, video.height});
                ASSERT_TRUE(writer.isOpened());
                for (int j = 0; j < 65; ++j)
                    writer.write(cv::Mat(video.height, video.width, CV_8UC3, cv::Scalar(j, 100, 200)));
                writer.release();
                for (int ch = 1; ch < 4; ++ch)
                    std::filesystem::copy_file(sample(0).path, sample(ch).path);
                break;
            }
        }
    }

    sv::FileSourceConfig sample(int ch, bool loop = false) const {
        return {root / ("channel_" + std::to_string(ch) + ".mp4"), loop, false, sv::FileBackend::FfmpegCuda};
    }

    sv::PreparedFrame next(sv::IVideoSource& source, std::uint64_t tick) {
        const auto now = clock.now();
        auto result = source.read({0, tick, now, now, sv::Nanoseconds{33333333}, pool, clock, stop});
        if (auto* err = std::get_if<sv::SourceError>(&result)) throw std::runtime_error(err->message);
        return std::get<sv::PreparedFrame>(std::move(result));
    }

    void check_segments(sv::Codec codec) {
        auto source = sv::make_cuda_source(video, sample(0));
        auto encoder = sv::make_nvenc_encoder(video, codec);
        std::vector<sv::AccessUnit> units;
        auto collect = [&](std::vector<sv::AccessUnit> batch) {
            for (auto& unit : batch) units.push_back(std::move(unit));
        };
        for (std::uint64_t tick = 0; tick < 18; ++tick) {
            auto frame = next(*source, tick);
            if (tick == 8 || tick == 9) continue;
            ASSERT_TRUE(frame.hw);
            ASSERT_FALSE(frame.lease);
            collect(encoder->encode({std::move(frame), tick < 8 ? 0U : 1U}));
        }
        collect(encoder->flush());
        EXPECT_TRUE(encoder->flush().empty());
        ASSERT_EQ(units.size(), 16U);
        std::size_t bytes = 0;
        for (std::size_t i = 0; i < units.size(); ++i) {
            const auto& unit = units[i];
            bytes += unit.bytes.size();
            EXPECT_EQ(unit.info.set_id, i < 8 ? i : i + 2);
            EXPECT_EQ(unit.output_pts, static_cast<std::int64_t>(unit.info.set_id));
            EXPECT_EQ(unit.segment_id, i / 8);
            const auto nals = sv_it::parse_annexb(unit.bytes);
            ASSERT_FALSE(nals.empty());
            EXPECT_EQ(nals.front().start, 0U);
            if (i % 8 == 0) { EXPECT_TRUE(unit.keyframe); }
            if (codec == sv::Codec::H264Nvenc) {
                EXPECT_EQ(unit.keyframe, sv_it::contains_nal(unit.bytes, 5));
                if (i % 8 == 0) { EXPECT_EQ(sv_it::idr_prefix_error(unit.bytes), ""); }
            } else {
                int expected = 32;
                bool idr = false;
                for (const auto& nal : nals) {
                    ASSERT_LT(nal.header + 1, nal.end);
                    const int type = (unit.bytes[nal.header] >> 1) & 63;
                    if (type < 32) {
                        idr = type == 19 || type == 20;
                        break;
                    }
                    if (type == expected && expected <= 34) ++expected;
                }
                EXPECT_EQ(unit.keyframe, idr);
                if (i % 8 == 0) { EXPECT_EQ(expected, 35); }
            }
        }
        SV_METRIC("access_units", units.size());
        SV_METRIC("encoded_bytes", bytes);
    }

    sv_it::TempDir tmp{"cuda"};
    std::filesystem::path root{"/home/wooch/sv-data/samples/H"};
    sv::VideoConfig video;
    std::uint64_t frame_count{300};
    sv::SystemClock clock;
    sv::StopState stop;
    sv::BufferPool pool{1, 1};
};

TEST_F(CudaNvenc, CudaSourceProducesGpuHwFrameWithoutCpuLease) {
    SV_SPEC("REQ-3.1", "INV-1", "NVDEC looping", "H.264 MP4", "Read three epochs", "CUDA frames with reset sequence");
    auto source = sv::make_cuda_source(video, sample(0, true));
    auto held = pool.try_acquire();
    for (std::uint64_t tick = 0; tick < 3 * frame_count; ++tick) {
        auto frame = next(*source, tick);
        ASSERT_TRUE(frame.hw);
        EXPECT_EQ(frame.hw.kind, sv::FrameMemoryKind::CudaHwFrame);
        EXPECT_EQ(frame.hw.width, video.width);
        EXPECT_EQ(frame.hw.height, video.height);
#ifdef SV_HAS_FFMPEG
        EXPECT_EQ(frame.hw.native_format, static_cast<std::uint64_t>(AV_PIX_FMT_CUDA));
        const auto* raw = static_cast<const AVFrame*>(frame.hw.owner.get());
        ASSERT_NE(raw->hw_frames_ctx, nullptr);
        EXPECT_EQ(raw->format, AV_PIX_FMT_CUDA);
#endif
        EXPECT_FALSE(frame.lease);
        EXPECT_EQ(frame.info.source_epoch, tick / frame_count);
        EXPECT_EQ(frame.info.source_seq, tick % frame_count);
        EXPECT_TRUE(frame.info.ready_ns);
        EXPECT_FALSE(frame.info.publish_ns);
    }
    SV_METRIC("gpu_frames", 3 * frame_count);
}

TEST_F(CudaNvenc, NvencH264ZeroCopySegmentSwitchForcesIdrAndStandaloneHeaders) {
    SV_SPEC("REQ-3.3", "INV-2", "H.264 segment switch", "CUDA frames", "Skip two ticks", "SPS/PPS and IDR at each start");
    check_segments(sv::Codec::H264Nvenc);
}

TEST_F(CudaNvenc, NvencHevcZeroCopyProducesValidAnnexBIdr) {
    SV_SPEC("REQ-3.3", "INV-2", "HEVC segment switch", "CUDA frames", "Skip two ticks", "VPS/SPS/PPS and IDR at each start");
    check_segments(sv::Codec::HevcNvenc);
}

TEST_F(CudaNvenc, NvencAcceptsCpuI420) {
    SV_SPEC("REQ-3.3", "INV-2", "CPU input", "I420 lease", "Encode and flush", "Standalone frame and returned lease");
    sv::BufferPool cpu(1, video.i420_bytes());
    sv::PreparedFrame frame;
    frame.lease = cpu.try_acquire();
    auto encoder = sv::make_nvenc_encoder(video, sv::Codec::H264Nvenc);
    auto units = encoder->encode({std::move(frame), 0});
    for (auto& unit : encoder->flush()) units.push_back(std::move(unit));
    ASSERT_EQ(units.size(), 1U);
    EXPECT_EQ(sv_it::idr_prefix_error(units.front().bytes), "");
    EXPECT_EQ(cpu.available(), 1U);
    SV_METRIC("encoded_bytes", units.front().bytes.size());
}

TEST_F(CudaNvenc, CudaNvencFourChannelSessionEndToEndPassesInspectRun) {
    SV_SPEC("REQ-3.1,REQ-3.3", "INV-1,INV-2", "Four channels", "NVDEC and NVENC", "Record two segments", "Aligned decodable channels");
    sv::Config config;
    config.video = video;
    config.out = tmp.path() / "out";
    config.sources.clear();
    config.codec = sv::Codec::H264Nvenc;
    config.network.enabled = false;
    config.max_sets = 60;
    // Leave room for frames queued while four NVENC sessions open on their first tick.
    config.queue_depth = 12;
    config.prefetch_ms = 500;
    config.segment_ns = 1'000'000'000;
    sv::SessionResources resources;
    for (int ch = 0; ch < 4; ++ch) {
        config.sources.emplace_back(sample(ch));
        resources.sources.push_back(sv::make_cuda_source(video, sample(ch)));
        resources.encoders.push_back(sv::make_nvenc_encoder(video, config.codec));
    }
    resources.sensor = std::make_unique<sv::SimulatedSensorSource>();
    sv::StatusBoard board;
    {
        sv::Session session(config, "cuda", std::move(resources), clock, board);
        ASSERT_TRUE(sv_it::run_until_finished(session, std::chrono::seconds(60)));
    }
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(config.out), 0U);
    sv_it::RunReport run;
    sv_it::InspectOptions options;
    options.channels = 4;
    options.segment_ns = config.segment_ns;
    options.fps_num = video.fps_num;
    ASSERT_NO_FATAL_FAILURE(sv_it::inspect_run(config.out / "run_cuda", options, run));
    ASSERT_EQ(run.segments.size(), 2U);
    EXPECT_EQ(run.all_sets().size(), 60U);
    for (const auto& segment : run.segments) {
        ASSERT_FALSE(segment.accepted_ids().empty());
        for (std::size_t ch = 0; ch < 4; ++ch) {
            cv::VideoCapture capture((segment.dir / ("channel_" + std::to_string(ch) + ".h264")).string());
            ASSERT_TRUE(capture.isOpened());
            cv::Mat image;
            for (const auto& row : segment.frames[ch]) {
                EXPECT_EQ(row.source_seq, row.set_id);
                ASSERT_TRUE(capture.read(image));
                EXPECT_EQ(image.size(), cv::Size(video.width, video.height));
            }
            EXPECT_FALSE(capture.read(image));
        }
    }
    const auto status = board.snapshot();
    sv_it::expect_board_matches_run(status, run, config.out, "cuda");
    SV_METRIC("segments", run.segments.size());
    SV_METRIC("accepted_sets", run.accepted_ids().size());
    SV_METRIC("dropped_missing", status.sync_status.dropped.missing);
    SV_METRIC("dropped_timeout", status.sync_status.dropped.timeout);
    SV_METRIC("dropped_overload", status.sync_status.dropped.overload);
    SV_METRIC("dropped_offset", status.sync_status.dropped.offset);
    SV_METRIC("max_offset_ms", status.sync_status.max_offset_ms);
}

} // namespace
