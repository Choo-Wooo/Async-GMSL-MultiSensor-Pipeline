#include "sv/segment_writer.hpp"
#include "sv/scope_exit.hpp"
#include "sv/sensor_sources.hpp"

#include "fake_clock.hpp"
#include "fake_sources.hpp"
#include "fault_decorators.hpp"
#include "spec_doc.hpp"
#include "test_support.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <unistd.h>
#include <utility>
#include <variant>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr std::int64_t kTickNs = 100'000'000; // 10 fps
constexpr std::int64_t kSegmentNs = 1'000'000'000; // 10 ticks per segment
constexpr std::size_t kChannels = 2;

const char* const kFramesHeader =
    "channel,set_id,source_epoch,source_seq,source_pts,timebase,publish_ns,output_pts,flags,"
    "byte_offset,byte_size";
const char* const kSetsHeader =
    "set_id,target_ns,ch0_arrival_ns,ch0_ready_ns,ch0_publish_ns,ch0_age_us,"
    "ch1_arrival_ns,ch1_ready_ns,ch1_publish_ns,ch1_age_us,"
    "missing_mask,offset_ns,lateness_ns,verdict,drop_reason";
const char* const kSensorsHeader =
    "sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid";

std::string segment_name(std::uint64_t id, bool part = false) {
    std::ostringstream name;
    name << "segment_" << std::setw(3) << std::setfill('0') << id;
    if (part) name << ".part";
    return name.str();
}

sv::FrameInfo frame_info(std::size_t channel, std::uint64_t tick) {
    sv::FrameInfo info;
    info.channel = channel;
    info.set_id = tick;
    info.source_seq = tick;
    info.source_pts = static_cast<std::int64_t>(tick);
    info.timebase = "1/10";
    const std::int64_t target = static_cast<std::int64_t>(tick) * kTickNs;
    info.arrival_ns = target - 3'000'000;
    info.ready_ns = target - 2'000'000;
    info.publish_ns = target + static_cast<std::int64_t>(channel) * 1'000;
    return info;
}

std::string text_of(const fs::path& path) { return sv::test::read_file(path); }

bool json_has(const std::string& json, const std::string& key, const std::string& value) {
    const std::regex pattern("\"" + key + "\"\\s*:\\s*" + value);
    return std::regex_search(json, pattern);
}

std::map<std::string, std::string> snapshot_dir(const fs::path& dir) {
    std::map<std::string, std::string> files;
    for (const auto& entry : fs::directory_iterator(dir)) {
        files[entry.path().filename().string()] = text_of(entry.path());
    }
    return files;
}

// Feeds a SegmentWriter (or a decorator around one) the way Session would, and keeps the
// per-channel byte totals it wrote.
class Feeder {
public:
    explicit Feeder(sv::ISegmentSink& sink) : sink_(sink) {}

    void accepted_tick(std::uint64_t tick, std::uint64_t segment, bool keyframe,
                       const std::vector<std::size_t>& channels_with_units = {0, 1},
                       std::uint64_t missing_mask = 0) {
        sv::SetRecord record;
        record.missing_mask = missing_mask;
        record.set_id = tick;
        record.segment_id = segment;
        record.target_ns = static_cast<std::int64_t>(tick) * kTickNs;
        for (std::size_t ch = 0; ch < kChannels; ++ch) record.channels.push_back(frame_info(ch, tick));
        record.offset_ns = 1'000;
        record.lateness_ns = 1'000;
        record.drop_reason = sv::DropReason::None;
        sink_.write(std::move(record));
        for (const std::size_t ch : channels_with_units) {
            sv::AccessUnit unit;
            unit.info = frame_info(ch, tick);
            unit.segment_id = segment;
            unit.output_pts = static_cast<std::int64_t>(tick);
            unit.keyframe = keyframe;
            const std::size_t size = 20 + static_cast<std::size_t>(tick % 7);
            unit.bytes.assign(size, static_cast<std::uint8_t>(0x10 + ch));
            unit.bytes[0] = 0;
            unit.bytes[1] = 0;
            unit.bytes[2] = 1;
            unit.bytes[3] = keyframe ? 0x65 : 0x41;
            bytes_[segment][ch] += size;
            units_[segment][ch] += 1;
            sink_.write(std::move(unit));
        }
        sensor(tick, tick * static_cast<std::uint64_t>(kTickNs) + 50'000'000);
    }

    void dropped_tick(std::uint64_t tick, std::uint64_t segment, sv::DropReason reason) {
        sv::SetRecord record;
        record.set_id = tick;
        record.segment_id = segment;
        record.target_ns = static_cast<std::int64_t>(tick) * kTickNs;
        for (std::size_t ch = 0; ch < kChannels; ++ch) {
            sv::FrameInfo info = frame_info(ch, tick);
            info.publish_ns = *info.publish_ns + static_cast<std::int64_t>(ch) * 5'000'000;
            record.channels.push_back(info);
        }
        record.offset_ns = 5'000'000;
        record.lateness_ns = 5'000'000;
        record.drop_reason = reason;
        sink_.write(std::move(record));
        sensor(tick, tick * static_cast<std::uint64_t>(kTickNs) + 50'000'000);
    }

    void sensor(std::uint64_t id, std::uint64_t sample_ns) {
        sv::SensorSample sample;
        sample.sample_id = id;
        sample.sample_ns = static_cast<std::int64_t>(sample_ns);
        sample.temperature_c = 20.0 + static_cast<double>(id) * 0.25;
        sample.humidity_pct = 40.0;
        sample.acceleration_m_s2 = 9.75;
        sample.valid = true;
        sink_.write(sample);
    }

    void watermarks(std::uint64_t segment) {
        sink_.write(sv::SegmentDone{sv::Producer::Assembler, 0, segment});
        for (std::size_t ch = 0; ch < kChannels; ++ch) {
            sink_.write(sv::SegmentDone{sv::Producer::Encoder, ch, segment});
        }
        sink_.write(sv::SegmentDone{sv::Producer::Sensor, 0, segment});
    }

    void end_of_stream() { watermarks(std::numeric_limits<std::uint64_t>::max()); }

    // Ticks [first, first + count) inside `segment`, keyframe on the first.
    void accepted_segment(std::uint64_t segment, std::uint64_t first, std::uint64_t count) {
        for (std::uint64_t tick = first; tick < first + count; ++tick) {
            accepted_tick(tick, segment, tick == first);
        }
    }

    [[nodiscard]] std::uint64_t bytes(std::uint64_t segment, std::size_t ch) {
        return bytes_[segment][ch];
    }

private:
    sv::ISegmentSink& sink_;
    std::map<std::uint64_t, std::map<std::size_t, std::uint64_t>> bytes_{};
    std::map<std::uint64_t, std::map<std::size_t, std::uint64_t>> units_{};
};

class SegmentWriterTest : public ::testing::Test {
protected:
    [[nodiscard]] fs::path out() const { return tmp_.path() / "out"; }
    [[nodiscard]] fs::path run_dir() const { return out() / "run_t1"; }
    [[nodiscard]] fs::path segment(std::uint64_t id, bool part = false) const {
        return run_dir() / segment_name(id, part);
    }
    [[nodiscard]] sv::Config config() const {
        sv::Config result = sv::test::make_test_config(out(), kChannels);
        result.video.fps_num = 10;
        result.video.fps_den = 1;
        result.segment_ns = kSegmentNs;
        result.codec = sv::Codec::X264;
        return result;
    }
    [[nodiscard]] std::unique_ptr<sv::SegmentWriter> make_writer(
        sv::DropPolicy policy = sv::DropPolicy::StrictAllChannels) {
        auto settings = config();
        settings.drop_policy = policy;
        sv::RunInfo run;
        run.run_id = "t1";
        run.t0 = sv::TimePoint{} + std::chrono::hours(1);
        run.t0_utc = sv::UtcTime(std::chrono::seconds(sv::test::kFakeUtcEpochSeconds));
        return std::make_unique<sv::SegmentWriter>(
            settings, run, [this](const sv::SegmentManifest& manifest) { commits_.push_back(manifest); });
    }

    void expect_byte_ranges_cover_channel_files(const fs::path& dir) {
        const auto rows = sv::test::read_lines(dir / "frames.csv");
        ASSERT_FALSE(rows.empty());
        std::map<std::string, std::uint64_t> next_offset;
        for (std::size_t i = 1; i < rows.size(); ++i) {
            const auto cells = sv::test::split_csv(rows[i]);
            ASSERT_EQ(cells.size(), 11U) << rows[i];
            const std::string& channel = cells[0];
            const std::uint64_t offset = std::stoull(cells[9]);
            const std::uint64_t size = std::stoull(cells[10]);
            EXPECT_EQ(offset, next_offset[channel]) << "gap or overlap in channel " << channel;
            EXPECT_EQ(cells[7], cells[1]) << "output_pts must equal the tick";
            EXPECT_TRUE(cells[8].empty() || cells[8] == "keyframe") << cells[8];
            next_offset[channel] = offset + size;
        }
        for (const auto& [channel, end] : next_offset) {
            const fs::path file = dir / ("channel_" + channel + ".h264");
            ASSERT_TRUE(fs::exists(file)) << file;
            EXPECT_EQ(fs::file_size(file), end) << file;
        }
    }

    sv::test::TempDir tmp_{"writer"};
    std::vector<sv::SegmentManifest> commits_{};
};

} // namespace

TEST_F(SegmentWriterTest, WatermarksCommitSegmentAtomically) {
    SV_SPEC("REQ-3.3", "INV-1,INV-5", "모든 생산자 표지 후 원자적 구간 확정",
            "2채널 10틱 구간 0 이벤트",
            "assembler·encoder·sensor SegmentDone 전달",
            "표지 전에는 미공개, 이후 .part 없는 segment_000과 바이트 범위·manifest 일치");
    auto writer = make_writer();
    Feeder feed(*writer);
    feed.accepted_segment(0, 0, 10);
    EXPECT_FALSE(fs::exists(segment(0))) << "committed before every producer finished";
    EXPECT_TRUE(commits_.empty());

    feed.watermarks(0);
    ASSERT_TRUE(fs::is_directory(segment(0)));
    EXPECT_FALSE(fs::exists(segment(0, true)));
    ASSERT_EQ(commits_.size(), 1U);

    const fs::path dir = segment(0);
    EXPECT_EQ(fs::file_size(dir / "channel_0.h264"), feed.bytes(0, 0));
    EXPECT_EQ(fs::file_size(dir / "channel_1.h264"), feed.bytes(0, 1));

    const auto frames = sv::test::read_lines(dir / "frames.csv");
    ASSERT_EQ(frames.size(), 1U + 10U * kChannels);
    EXPECT_EQ(frames[0], kFramesHeader);
    const auto sets = sv::test::read_lines(dir / "sets.csv");
    ASSERT_EQ(sets.size(), 11U);
    EXPECT_EQ(sets[0], kSetsHeader);
    const auto first_set = sv::test::split_csv(sets[1]);
    ASSERT_EQ(first_set.size(), 15U);
    EXPECT_EQ(first_set[0], "0");
    EXPECT_EQ(first_set[13], "accepted");
    EXPECT_EQ(first_set[14], "");
    const auto sensors = sv::test::read_lines(dir / "sensors.csv");
    ASSERT_EQ(sensors.size(), 11U);
    EXPECT_EQ(sensors[0], kSensorsHeader);
    expect_byte_ranges_cover_channel_files(dir);

    const std::string json = text_of(dir / "manifest.json");
    EXPECT_TRUE(json_has(json, "schema_version", "1"));
    EXPECT_TRUE(json_has(json, "segment_id", "0"));
    EXPECT_TRUE(json_has(json, "complete", "true"));
    EXPECT_TRUE(json_has(json, "video_empty", "false"));
    EXPECT_TRUE(json_has(json, "run_id", "\"t1\""));

    const sv::SegmentManifest& manifest = commits_.front();
    EXPECT_EQ(manifest.run_id, "t1");
    EXPECT_EQ(manifest.segment_id, 0U);
    EXPECT_EQ(manifest.start_ns, 0);
    EXPECT_EQ(manifest.end_ns, kSegmentNs);
    EXPECT_EQ(manifest.expected_sets, 10U);
    EXPECT_EQ(manifest.accepted_sets, 10U);
    EXPECT_EQ(manifest.written_sets, 10U);
    EXPECT_EQ(manifest.sensor_samples, 10U);
    EXPECT_TRUE(manifest.complete);
    EXPECT_FALSE(manifest.video_empty);
    std::map<std::string, sv::FileInfo> listed;
    for (const auto& file : manifest.files) listed[file.path] = file;
    EXPECT_EQ(listed.count("manifest.json"), 0U) << "files must exclude the manifest";
    for (const char* name : {"channel_0.h264", "channel_1.h264", "frames.csv", "sets.csv", "sensors.csv"}) {
        ASSERT_EQ(listed.count(name), 1U) << name;
        EXPECT_EQ(listed[name].bytes, fs::file_size(dir / name)) << name;
    }
    EXPECT_EQ(listed["channel_0.h264"].count, 10U);
    EXPECT_EQ(listed["channel_0.h264"].channel, std::optional<std::size_t>(0));
    EXPECT_EQ(listed["channel_1.h264"].channel, std::optional<std::size_t>(1));

    writer->finish();
    EXPECT_EQ(commits_.size(), 1U);
    EXPECT_FALSE(fs::exists(segment(1)));
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(out()), 0U);
}

TEST_F(SegmentWriterTest, CommitCallbackSeesFinalManifestAndClosedFiles) {
    SV_SPEC("REQ-3.3", "INV-5", "확정 콜백에서 최종 파일 확인",
            "두 채널 영상과 센서 표본", "finish 호출", "콜백에서 완성된 파일과 크기 확인");
    sv::RunInfo run{};
    run.run_id = "t1";
    sv::SegmentWriter writer(config(), run, [this](const sv::SegmentManifest& manifest) {
        EXPECT_TRUE(manifest.complete);
        EXPECT_FALSE(fs::exists(segment(0, true)));
        const auto json = text_of(segment(0) / "manifest.json");
        EXPECT_TRUE(json_has(json, "complete", "true"));
        EXPECT_EQ(json.find("drop_policy"), std::string::npos);
        ASSERT_EQ(manifest.files.size(), 5U);
        for (const auto& file : manifest.files)
            EXPECT_EQ(fs::file_size(segment(0) / file.path), file.bytes);
        commits_.push_back(manifest);
    });
    Feeder(writer).accepted_tick(0, 0, true);
    writer.finish();
    EXPECT_EQ(commits_.size(), 1U);
}

TEST_F(SegmentWriterTest, UnreadablePartDirectoryBlocksSyncAndPublication) {
    SV_SPEC("REQ-3.3", "INV-5", "임시 디렉터리 동기화 실패",
            "임시 디렉터리 읽기 권한 제거", "finish 호출", "공개와 콜백 차단");
    auto writer = make_writer();
    Feeder(*writer).accepted_tick(0, 0, true);
    const auto part = segment(0, true);
    const auto original = fs::status(part).permissions();
    sv::ScopeExit restore([&] {
        std::error_code ignored;
        fs::permissions(part, original, ignored);
    });
    // Keep write and search permissions so creating the manifest still succeeds.
    fs::permissions(part, fs::perms::owner_write | fs::perms::owner_exec);
    if (::access(part.c_str(), R_OK) == 0) GTEST_SKIP() << "Directory permissions bypassed";
    EXPECT_THROW(writer->finish(), fs::filesystem_error);
    EXPECT_TRUE(fs::exists(part / "manifest.json"));
    EXPECT_FALSE(fs::exists(segment(0)));
    EXPECT_TRUE(commits_.empty());
}

TEST_F(SegmentWriterTest, StrictStillRequiresEveryTrackForAcceptedTicks) {
    SV_SPEC("REQ-3.3", "INV-1,INV-5", "기본 정책의 부분 세트 거부",
            "누락 표시한 채널 영상 없음", "finish 호출", "확정 차단");
    auto writer = make_writer();
    Feeder(*writer).accepted_tick(0, 0, true, {0}, 2);
    EXPECT_THROW(writer->finish(), std::runtime_error);
    EXPECT_TRUE(commits_.empty());
    EXPECT_FALSE(fs::exists(segment(0)));
}

TEST_F(SegmentWriterTest, PreserveCountsPartialSetsOnceAndIndexesOnlyAvailableTracks) {
    SV_SPEC("REQ-3.3", "INV-1,INV-5", "부분 세트의 채널별 기록",
            "채널별 누락과 전체 세트 혼합", "구간 확정", "세트별 한 번 집계하고 가용 채널만 기록");
    auto writer = make_writer(sv::DropPolicy::PreserveAvailable);
    Feeder feed(*writer);
    feed.accepted_tick(0, 0, true, {0}, 2);
    feed.accepted_tick(1, 0, true, {1}, 1);
    feed.accepted_tick(2, 0, false);
    feed.dropped_tick(3, 0, sv::DropReason::Offset);
    writer->finish();
    ASSERT_EQ(commits_.size(), 1U);
    EXPECT_EQ(commits_[0].expected_sets, 4U);
    EXPECT_EQ(commits_[0].accepted_sets, 3U);
    EXPECT_EQ(commits_[0].written_sets, 3U);
    EXPECT_FALSE(commits_[0].video_empty);
    const auto json = text_of(segment(0) / "manifest.json");
    EXPECT_TRUE(json_has(json, "drop_policy", "\"preserve\""));
    EXPECT_TRUE(json_has(json, "dropped_sets", "1"));
    const auto sets = sv::test::read_lines(segment(0) / "sets.csv");
    ASSERT_EQ(sets.size(), 5U);
    const auto row = sv::test::split_csv(sets[1]);
    ASSERT_EQ(row.size(), 15U);
    EXPECT_EQ(row[10], "2");
    EXPECT_EQ(row[13], "accepted");
    EXPECT_TRUE(row[14].empty());
    EXPECT_EQ(sv::test::read_lines(segment(0) / "frames.csv").size(), 5U);
    expect_byte_ranges_cover_channel_files(segment(0));
}

TEST_F(SegmentWriterTest, PreserveRejectsEncodedMissingChannel) {
    SV_SPEC("REQ-3.3", "INV-1,INV-5", "누락 채널의 영상 거부",
            "누락 표시한 채널도 인코딩", "finish 호출", "확정 차단");
    auto writer = make_writer(sv::DropPolicy::PreserveAvailable);
    Feeder(*writer).accepted_tick(0, 0, true, {0, 1}, 2);
    EXPECT_THROW(writer->finish(), std::runtime_error);
    EXPECT_TRUE(commits_.empty());
    EXPECT_FALSE(fs::exists(segment(0)));
}

TEST_F(SegmentWriterTest, PreserveRejectsSwappedTicksWithEqualTrackCounts) {
    SV_SPEC("REQ-3.3", "INV-1,INV-5", "채널별 틱 불일치 거부",
            "두 채널의 틱만 교환", "finish 호출", "개수가 같아도 확정 차단");
    auto writer = make_writer(sv::DropPolicy::PreserveAvailable);
    Feeder feed(*writer);
    feed.accepted_tick(0, 0, true, {1}, 2);
    feed.accepted_tick(1, 0, true, {0}, 1);
    EXPECT_THROW(writer->finish(), std::runtime_error);
    EXPECT_TRUE(commits_.empty());
    EXPECT_FALSE(fs::exists(segment(0)));
}

TEST_F(SegmentWriterTest, FinishCommitsShortLastSegment) {
    SV_SPEC("REQ-3.3", "INV-5", "finish가 짧은 마지막 구간 확정",
            "구간 0 확정 후 구간 1에 3틱",
            "EOS 표지와 finish()",
            "구간 1이 3세트로 확정되고 미완료 0");
    auto writer = make_writer();
    Feeder feed(*writer);
    feed.accepted_segment(0, 0, 10);
    feed.watermarks(0);
    feed.accepted_segment(1, 10, 3);
    feed.end_of_stream();
    writer->finish();

    ASSERT_EQ(commits_.size(), 2U);
    ASSERT_TRUE(fs::is_directory(segment(1)));
    EXPECT_FALSE(fs::exists(segment(1, true)));
    EXPECT_EQ(commits_[1].segment_id, 1U);
    EXPECT_EQ(commits_[1].expected_sets, 3U);
    EXPECT_EQ(commits_[1].accepted_sets, 3U);
    EXPECT_EQ(commits_[1].start_ns, kSegmentNs);
    EXPECT_EQ(sv::test::read_lines(segment(1) / "sets.csv").size(), 4U);
    EXPECT_EQ(sv::test::read_lines(segment(1) / "frames.csv").size(), 1U + 3U * kChannels);
    expect_byte_ranges_cover_channel_files(segment(1));
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(out()), 0U);
}

TEST_F(SegmentWriterTest, FinishIsTheFinalBarrierWithoutWatermarks) {
    SV_SPEC("REQ-3.3", "INV-5", "표지 없이도 finish가 최종 장벽",
            "4틱만 기록",
            "finish()",
            "구간 0이 4세트로 확정");
    auto writer = make_writer();
    Feeder feed(*writer);
    feed.accepted_segment(0, 0, 4);
    writer->finish();
    ASSERT_EQ(commits_.size(), 1U);
    EXPECT_EQ(commits_[0].expected_sets, 4U);
    EXPECT_TRUE(fs::is_directory(segment(0)));
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(out()), 0U);
}

TEST_F(SegmentWriterTest, EmptyVideoSegmentHasNoChannelFiles) {
    SV_SPEC("REQ-3.3", "INV-2,INV-5", "영상 없는 구간은 채널 파일 생략",
            "구간 1의 10틱 모두 offset 폐기",
            "표지·finish로 3개 구간 확정",
            "구간 1은 video_empty이고 채널 파일이 없으며 구간 2는 키프레임 선두 채널 파일로 재개");
    auto writer = make_writer();
    Feeder feed(*writer);
    feed.accepted_segment(0, 0, 10);
    feed.watermarks(0);
    for (std::uint64_t tick = 10; tick < 20; ++tick) feed.dropped_tick(tick, 1, sv::DropReason::Offset);
    feed.watermarks(1);
    feed.accepted_segment(2, 20, 3);
    feed.end_of_stream();
    writer->finish();

    ASSERT_EQ(commits_.size(), 3U);
    const fs::path empty = segment(1);
    ASSERT_TRUE(fs::is_directory(empty));
    for (std::size_t ch = 0; ch < kChannels; ++ch) {
        EXPECT_FALSE(fs::exists(empty / ("channel_" + std::to_string(ch) + ".h264")));
        EXPECT_FALSE(fs::exists(empty / ("channel_" + std::to_string(ch) + ".yuv")));
    }
    EXPECT_TRUE(commits_[1].video_empty);
    EXPECT_EQ(commits_[1].expected_sets, 10U);
    EXPECT_EQ(commits_[1].accepted_sets, 0U);
    EXPECT_TRUE(json_has(text_of(empty / "manifest.json"), "video_empty", "true"));
    const auto sets = sv::test::read_lines(empty / "sets.csv");
    ASSERT_EQ(sets.size(), 11U);
    const auto row = sv::test::split_csv(sets[1]);
    ASSERT_EQ(row.size(), 15U);
    EXPECT_EQ(row[13], "dropped");
    EXPECT_EQ(row[14], "offset");
    for (const auto& file : commits_[1].files) {
        EXPECT_EQ(file.path.find("channel_"), std::string::npos) << file.path;
    }

    // Video resumes in the next segment with its own keyframe-led channel files.
    EXPECT_FALSE(commits_[2].video_empty);
    EXPECT_TRUE(fs::exists(segment(2) / "channel_0.h264"));
    expect_byte_ranges_cover_channel_files(segment(2));
}

TEST_F(SegmentWriterTest, AbortNeverPublishesOpenSegment) {
    SV_SPEC("REQ-3.3", "INV-5", "abort는 열린 구간을 공개하지 않음",
            "구간 0 확정, 구간 1 기록 중",
            "abort()",
            "구간 1은 .part로 남고 미완료 1");
    auto writer = make_writer();
    Feeder feed(*writer);
    feed.accepted_segment(0, 0, 10);
    feed.watermarks(0);
    feed.accepted_segment(1, 10, 5);
    writer->abort();
    writer.reset();

    EXPECT_EQ(commits_.size(), 1U);
    EXPECT_TRUE(fs::is_directory(segment(0)));
    EXPECT_FALSE(fs::exists(segment(1)));
    EXPECT_TRUE(fs::is_directory(segment(1, true)));
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(out()), 1U);
}

TEST_F(SegmentWriterTest, TickListMismatchBlocksRename) {
    SV_SPEC("REQ-3.3", "INV-1,INV-5", "채널 tick 목록 불일치 시 rename 차단",
            "tick 3에서 채널 1 AccessUnit 누락",
            "표지·finish",
            "segment_000이 공개되지 않고 commit 없음");
    auto writer = make_writer();
    Feeder feed(*writer);
    try {
        for (std::uint64_t tick = 0; tick < 5; ++tick) {
            if (tick == 3) {
                feed.accepted_tick(tick, 0, false, {0}); // channel 1 lost the unit for tick 3
            } else {
                feed.accepted_tick(tick, 0, tick == 0);
            }
        }
        feed.watermarks(0);
        writer->finish();
    } catch (const std::exception&) {
        writer->abort();
    }
    EXPECT_FALSE(fs::exists(segment(0))) << "a segment whose channels disagree was published";
    EXPECT_TRUE(commits_.empty());
}

TEST(SegmentWriterIncomplete, CountsPartDirectoriesOnly) {
    SV_SPEC("REQ-3.3", "INV-5", ".part 디렉터리만 미완료로 계수",
            "run_a·run_b에 확정 1개와 .part 2개",
            "count_incomplete",
            "2 반환");
    sv::test::TempDir tmp("incomplete");
    const fs::path out = tmp.path() / "out";
    fs::create_directories(out / "run_a" / "segment_000");
    fs::create_directories(out / "run_a" / "segment_001.part");
    fs::create_directories(out / "run_b" / "segment_000.part");
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(out), 2U);
}

// FailingSegmentSink at each boundary: the previously committed segment stays
// byte-identical and the failing segment is never published.
class SegmentWriterFailure : public SegmentWriterTest,
                             public ::testing::WithParamInterface<sv::test::SinkFailPoint> {};

TEST_P(SegmentWriterFailure, BoundaryFailureLeavesEarlierSegmentUntouched) {
    SV_SPEC("REQ-3.3,REQ-3.6", "INV-5", "경계 장애 시 이전 구간 불변",
            "구간 0 확정 후 write/flush/close/rename 지점 장애 주입",
            "구간 1 기록·표지·finish 후 abort",
            "구간 0 바이트 동일, commit 1회 유지, 구간 1은 .part로만 남음");
    const sv::test::SinkFailPoint point = GetParam();
    sv::test::FailingSinkSpec spec;
    spec.point = point;
    switch (point) {
    case sv::test::SinkFailPoint::Write: spec.nth = 10 * kChannels + 1; break; // first unit of segment 1
    case sv::test::SinkFailPoint::Flush: spec.nth = 2 + kChannels + 1; break;  // first watermark of segment 1
    case sv::test::SinkFailPoint::Rename:
        spec.nth = 2 + kChannels + 1;
        spec.rename_blocker = segment(1);
        break;
    case sv::test::SinkFailPoint::Close: spec.nth = 1; break;
    }
    sv::test::FailingSegmentSink sink(make_writer(), spec);
    Feeder feed(sink);
    feed.accepted_segment(0, 0, 10);
    feed.watermarks(0);
    ASSERT_TRUE(fs::is_directory(segment(0)));
    const auto before = snapshot_dir(segment(0));

    auto rest = [&] {
        feed.accepted_segment(1, 10, 3);
        if (point != sv::test::SinkFailPoint::Close) feed.watermarks(1);
        sink.finish();
    };
    EXPECT_ANY_THROW(rest());
    EXPECT_TRUE(sink.triggered());
    sink.abort();

    EXPECT_EQ(snapshot_dir(segment(0)), before);
    EXPECT_EQ(commits_.size(), 1U);
    EXPECT_FALSE(fs::is_directory(segment(1))) << "failed segment was published";
    EXPECT_TRUE(fs::is_directory(segment(1, true)));
    EXPECT_EQ(sv::SegmentWriter::count_incomplete(out()), 1U);
}

INSTANTIATE_TEST_SUITE_P(Boundaries, SegmentWriterFailure,
                         ::testing::Values(sv::test::SinkFailPoint::Write, sv::test::SinkFailPoint::Flush,
                                           sv::test::SinkFailPoint::Close, sv::test::SinkFailPoint::Rename),
                         [](const ::testing::TestParamInfo<sv::test::SinkFailPoint>& param_info) {
                             return std::string(sv::test::to_string(param_info.param));
                         });

// ---------------------------------------------------------------------------------------
// Sensors
// ---------------------------------------------------------------------------------------

namespace {

const sv::SensorSample& expect_sample(const sv::ReadSensor& read) {
    static const sv::SensorSample empty{};
    const auto* sample = std::get_if<sv::SensorSample>(&read);
    EXPECT_NE(sample, nullptr) << "expected a SensorSample";
    return sample ? *sample : empty;
}

} // namespace

TEST(CsvSensorSource, SkipsMalformedRowAndKeepsNextValidValue) {
    SV_SPEC("REQ-3.1", "", "CSV 잘못된 행 건너뜀",
            "숫자가 아닌 온도 행이 섞인 6열 CSV",
            "연속 read()",
            "잘못된 행은 줄 번호 진단과 함께 건너뛰고 다음 유효 값과 valid=0 행을 반환한 뒤 Eof");
    sv::test::TempDir tmp("csv");
    const fs::path path = tmp.path() / "sensor.csv";
    sv::test::write_text(path,
                         "sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid\n"
                         "0,0,20.5,40.0,9.8,1\n"
                         "1,100000000,not_a_number,40.0,9.8,1\n"
                         "2,200000000,21.0,41.0,9.7,1\n"
                         "3,300000000,22.0,42.0,9.6,0\n");
    sv::CsvSensorSource source(path);

    const auto first = source.read(0, 0);
    EXPECT_EQ(expect_sample(first).sample_ns, 0);
    EXPECT_DOUBLE_EQ(expect_sample(first).temperature_c, 20.5);
    EXPECT_EQ(source.error_count(), 0U);

    const auto second = source.read(1, 100'000'000);
    EXPECT_EQ(expect_sample(second).sample_ns, 200'000'000);
    EXPECT_DOUBLE_EQ(expect_sample(second).temperature_c, 21.0);
    EXPECT_DOUBLE_EQ(expect_sample(second).humidity_pct, 41.0);
    EXPECT_DOUBLE_EQ(expect_sample(second).acceleration_m_s2, 9.7);
    EXPECT_TRUE(expect_sample(second).valid);
    EXPECT_EQ(source.error_count(), 1U);
    EXPECT_FALSE(source.last_error().empty());
    EXPECT_NE(source.last_error().find('3'), std::string::npos)
        << "diagnostic should name line 3: " << source.last_error();

    const auto third = source.read(2, 200'000'000);
    EXPECT_EQ(expect_sample(third).sample_ns, 300'000'000);
    EXPECT_FALSE(expect_sample(third).valid);

    EXPECT_TRUE(std::holds_alternative<sv::Eof>(source.read(3, 300'000'000)));
    EXPECT_EQ(source.error_count(), 1U);
}

TEST(CsvSensorSource, RejectsShortRowsAndTimeGoingBackwards) {
    SV_SPEC("REQ-3.1", "", "짧은 행·시간 역행 거부",
            "열 부족 행과 timestamp 역행 행이 있는 CSV",
            "연속 read()",
            "두 행을 오류로 건너뛰고 오류 수 2, 마지막 진단은 5행");
    sv::test::TempDir tmp("csv");
    const fs::path path = tmp.path() / "sensor.csv";
    sv::test::write_text(path,
                         "sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid\n"
                         "0,0,20.0,40.0,9.8,1\n"
                         "1,100000000,20.1,40.1\n"
                         "2,200000000,20.2,40.2,9.8,1\n"
                         "3,150000000,20.3,40.3,9.8,1\n"
                         "4,300000000,20.4,40.4,9.8,1\n");
    sv::CsvSensorSource source(path);
    EXPECT_EQ(expect_sample(source.read(0, 0)).sample_ns, 0);
    EXPECT_EQ(expect_sample(source.read(1, 0)).sample_ns, 200'000'000);
    EXPECT_EQ(source.error_count(), 1U);
    EXPECT_EQ(expect_sample(source.read(2, 0)).sample_ns, 300'000'000);
    EXPECT_EQ(source.error_count(), 2U);
    EXPECT_NE(source.last_error().find('5'), std::string::npos) << source.last_error();
    EXPECT_TRUE(std::holds_alternative<sv::Eof>(source.read(3, 0)));
}

TEST(CsvSensorSource, AcceptsFourMeasurementColumns) {
    SV_SPEC("REQ-3.1", "", "4열 측정 스키마 허용",
            "sample_ns부터 시작하는 4열 CSV",
            "연속 read()",
            "두 표본 반환 후 Eof, 오류 0");
    sv::test::TempDir tmp("csv");
    const fs::path path = tmp.path() / "sensor.csv";
    sv::test::write_text(path,
                         "sample_ns,temperature_c,humidity_pct,acceleration_m_s2\n"
                         "0,20.5,40.0,9.8\n"
                         "100000000,20.6,40.1,9.7\n");
    sv::CsvSensorSource source(path);
    const auto first = source.read(0, 0);
    EXPECT_EQ(expect_sample(first).sample_ns, 0);
    EXPECT_DOUBLE_EQ(expect_sample(first).temperature_c, 20.5);
    const auto second = source.read(1, 0);
    EXPECT_EQ(expect_sample(second).sample_ns, 100'000'000);
    EXPECT_DOUBLE_EQ(expect_sample(second).acceleration_m_s2, 9.7);
    EXPECT_TRUE(std::holds_alternative<sv::Eof>(source.read(2, 0)));
    EXPECT_EQ(source.error_count(), 0U);
}

TEST(CsvSensorSource, MissingFileIsReportedNotSilentlyEmpty) {
    SV_SPEC("REQ-3.1", "", "없는 CSV 파일 보고",
            "존재하지 않는 경로",
            "CsvSensorSource 생성·read()",
            "예외 또는 SourceError로 보고");
    sv::test::TempDir tmp("csv");
    bool reported = false;
    try {
        sv::CsvSensorSource source(tmp.path() / "absent.csv");
        reported = std::holds_alternative<sv::SourceError>(source.read(0, 0));
    } catch (const std::exception&) {
        reported = true;
    }
    EXPECT_TRUE(reported);
}

TEST(SimulatedSensorSource, FixedSeedIsReproducible) {
    SV_SPEC("REQ-3.1", "", "고정 시드 재현성",
            "시드 42 두 개와 시드 43 하나",
            "50회 read()",
            "같은 시드는 동일 값, 다른 시드는 다른 수열, 값은 유한하고 sample_ns는 목표와 같음");
    sv::SimulatedSensorSource a(42);
    sv::SimulatedSensorSource b(42);
    sv::SimulatedSensorSource c(43);
    bool any_difference = false;
    for (std::uint64_t id = 0; id < 50; ++id) {
        const std::int64_t target = static_cast<std::int64_t>(id) * 100'000'000;
        const auto ra = a.read(id, target);
        const auto rb = b.read(id, target);
        const auto rc = c.read(id, target);
        const auto& sa = expect_sample(ra);
        const auto& sb = expect_sample(rb);
        const auto& sc = expect_sample(rc);
        EXPECT_EQ(sa.sample_ns, target);
        EXPECT_TRUE(sa.valid);
        EXPECT_TRUE(std::isfinite(sa.temperature_c));
        EXPECT_TRUE(std::isfinite(sa.humidity_pct));
        EXPECT_TRUE(std::isfinite(sa.acceleration_m_s2));
        EXPECT_EQ(sa.temperature_c, sb.temperature_c) << id;
        EXPECT_EQ(sa.humidity_pct, sb.humidity_pct) << id;
        EXPECT_EQ(sa.acceleration_m_s2, sb.acceleration_m_s2) << id;
        if (sa.temperature_c != sc.temperature_c || sa.humidity_pct != sc.humidity_pct ||
            sa.acceleration_m_s2 != sc.acceleration_m_s2) {
            any_difference = true;
        }
    }
    EXPECT_TRUE(any_difference) << "different seeds produced identical sequences";
}
