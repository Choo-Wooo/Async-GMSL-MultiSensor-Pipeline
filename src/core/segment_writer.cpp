#include "sv/segment_writer.hpp"
#include "sv/segment_clock.hpp"
#include "sv/scope_exit.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <unistd.h>

namespace sv {
namespace {
namespace fs = std::filesystem;

void fsync_directory(const fs::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) throw fs::filesystem_error("open directory", path, {errno, std::generic_category()});
    ScopeExit cleanup([fd] { ::close(fd); });
    if (::fsync(fd) != 0)
        throw fs::filesystem_error("fsync directory", path, {errno, std::generic_category()});
    cleanup.dismiss();
    if (::close(fd) != 0)
        throw fs::filesystem_error("close directory", path, {errno, std::generic_category()});
}

// All active segments share the same filesystem and writer lock.
class SpaceBudget {
    using Clock = std::chrono::steady_clock;
public:
    SpaceBudget(fs::path directory, std::uint64_t minimum)
        : directory_(std::move(directory)), minimum_(minimum) {}

    void refresh() {
        available_ = fs::space(directory_).available;
        if (available_ == std::uintmax_t(-1) || available_ < minimum_) insufficient();
        written_ = 0;
        checked_ = Clock::now();
    }

    void reserve(std::size_t bytes) {
        constexpr std::uintmax_t interval = 8ULL * 1024 * 1024;
        constexpr std::uintmax_t margin = 16ULL * 1024 * 1024;
        const auto headroom = available_ - minimum_ - written_;
        // Subtract only after bounds checks, including for very large frames.
        if (written_ >= interval || bytes >= interval - written_ ||
            bytes > headroom || headroom - bytes < margin ||
            Clock::now() - checked_ >= std::chrono::seconds(1))
            refresh();
        if (bytes > available_ - minimum_ - written_) insufficient();
        written_ += bytes;
    }

private:
    [[noreturn]] void insufficient() const {
        throw std::runtime_error("Insufficient space in " + directory_.string());
    }
    fs::path directory_;
    std::uintmax_t minimum_, available_{}, written_{};
    Clock::time_point checked_{};
};

struct FileClose {
    void operator()(std::FILE* file) const noexcept { std::fclose(file); }
};

class Output {
public:
    Output(const fs::path& path, SpaceBudget& space)
        : space_(space), path_(path), handle_(std::fopen(path.c_str(), "wbx")) {
        if (!handle_) fail("open");
    }

    void append(const void* data, std::size_t size) {
        space_.reserve(size);
        if (size > std::numeric_limits<std::uint64_t>::max() - bytes_ ||
            std::fwrite(data, 1, size, handle_.get()) != size || std::ferror(handle_.get()))
            fail("write");
        bytes_ += size;
    }

    void append(const std::string& text) { append(text.data(), text.size()); }
    std::uint64_t offset() const noexcept { return bytes_; }

    FileInfo close(std::uint64_t count, std::optional<std::size_t> channel = {}) {
        if (std::fflush(handle_.get()) != 0) fail("flush");
        if (::fdatasync(::fileno(handle_.get())) != 0) fail("fdatasync");
        if (std::fclose(handle_.release()) != 0) fail("close");
        if (fs::file_size(path_) != bytes_) fail("size check");
        return {path_.filename().string(), bytes_, count, channel};
    }
private:
    [[noreturn]] void fail(const char* action) const {
        throw std::runtime_error(std::string(action) + " failed for " + path_.string());
    }
    SpaceBudget& space_;
    fs::path path_;
    std::unique_ptr<std::FILE, FileClose> handle_;
    std::uint64_t bytes_{};
};

std::ostringstream stream() {
    std::ostringstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.imbue(std::locale::classic());
    return out;
}

std::string manifest_json(const SegmentManifest& m, const Config& config) {
    auto out = stream();
    out << "{\n  \"schema_version\":1,\"run_id\":" << std::quoted(m.run_id)
        << ",\"T0_utc\":" << std::quoted(m.t0_utc);
    if (config.drop_policy == DropPolicy::PreserveAvailable)
        out << ",\"drop_policy\":\"preserve\"";
    out << ",\n  \"segment_id\":" << m.segment_id
        << ",\"segment_duration_ns\":" << config.segment_ns
        << ",\"segment_range\":{\"start_ns\":" << m.start_ns << ",\"end_ns\":" << m.end_ns
        << "},\n  \"fps_ratio\":{\"num\":" << config.video.fps_num
        << ",\"den\":" << config.video.fps_den << "},\"width\":" << config.video.width
        << ",\"height\":" << config.video.height << ",\"channels\":" << config.sources.size()
        << ",\n  \"counts\":{\"expected_sets\":" << m.expected_sets
        << ",\"accepted_sets\":" << m.accepted_sets << ",\"written_sets\":" << m.written_sets
        << ",\"dropped_sets\":" << m.expected_sets - m.accepted_sets
        << ",\"sensor_samples\":" << m.sensor_samples << "},\n  \"files\":[";
    bool first = true;
    for (const auto& file : m.files) {
        if (!first) out << ',';
        first = false;
        out << "\n    {\"path\":" << std::quoted(file.path)
            << ",\"bytes\":" << file.bytes << ",\"count\":" << file.count << '}';
    }
    out << "\n  ],\"video_empty\":" << std::boolalpha << m.video_empty
        << ",\"complete\":true\n}\n";
    return out.str();
}

std::string cell(std::optional<std::int64_t> value) {
    return value ? std::to_string(*value) : "";
}

struct Track {
    std::optional<Output> video;
    std::vector<std::uint64_t> expected;
    std::vector<std::uint64_t> ticks;
};

struct Segment {
    SpaceBudget& space;
    fs::path part;
    Output sets, frames, sensors;
    SegmentManifest manifest;
    std::vector<Track> tracks;
    std::optional<std::uint64_t> last_tick;
    std::uint64_t frame_count{};

    Segment(const fs::path& path, const Config& config, const RunInfo& run, std::uint64_t id,
            SpaceBudget& budget)
        : space(budget), part(path), sets(part / "sets.csv", space), frames(part / "frames.csv", space),
          sensors(part / "sensors.csv", space), tracks(config.sources.size()) {
        manifest.run_id = run.run_id;
        manifest.t0_utc = format_utc(run.t0_utc);
        manifest.segment_id = id;
        manifest.start_ns = static_cast<std::int64_t>(id) * config.segment_ns;
        manifest.end_ns = manifest.start_ns + config.segment_ns;
        auto header = stream();
        header << "set_id,target_ns";
        for (std::size_t i = 0; i < tracks.size(); ++i) {
            const auto prefix = ",ch" + std::to_string(i);
            header << prefix << "_arrival_ns" << prefix << "_ready_ns"
                   << prefix << "_publish_ns" << prefix << "_age_us";
        }
        header << ",missing_mask,offset_ns,lateness_ns,verdict,drop_reason\n";
        sets.append(header.str());
        frames.append("channel,set_id,source_epoch,source_seq,source_pts,timebase,publish_ns,"
                      "output_pts,flags,byte_offset,byte_size\n");
        sensors.append("sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid\n");
    }

    void add(const SetRecord& set, DropPolicy policy) {
        if (last_tick && set.set_id <= *last_tick) throw std::runtime_error("Unordered set IDs");
        last_tick = set.set_id;
        auto row = stream();
        row << set.set_id << ',' << set.target_ns;
        for (std::size_t i = 0; i < tracks.size(); ++i) {
            if (i >= set.channels.size()) {
                row << ",,,,";
                continue;
            }
            const auto& info = set.channels[i];
            row << ',' << cell(info.arrival_ns) << ',' << cell(info.ready_ns)
                << ',' << cell(info.publish_ns) << ',';
            if (info.arrival_ns && info.publish_ns && *info.publish_ns >= *info.arrival_ns)
                row << (static_cast<std::uint64_t>(*info.publish_ns) -
                        static_cast<std::uint64_t>(*info.arrival_ns)) / 1000;
        }
        row << ',' << set.missing_mask << ',' << cell(set.offset_ns) << ',' << set.lateness_ns;
        if (set.accepted()) {
            const auto missing = policy == DropPolicy::PreserveAvailable ? set.missing_mask : 0;
            bool has_video = false;
            for (std::size_t i = 0; i < tracks.size(); ++i) {
                if (missing & (std::uint64_t{1} << i)) continue;
                tracks[i].expected.push_back(set.set_id);
                has_video = true;
            }
            if (!has_video) throw std::runtime_error("Accepted set has no available channels");
            ++manifest.accepted_sets;
            row << ",accepted,\n";
        } else {
            row << ",dropped," << to_string(set.drop_reason) << '\n';
        }
        sets.append(row.str());
        ++manifest.expected_sets;
    }

    void add(const SensorSample& sample) {
        if (!std::isfinite(sample.temperature_c) || !std::isfinite(sample.humidity_pct) ||
            !std::isfinite(sample.acceleration_m_s2)) throw std::runtime_error("Nonfinite sensor");
        auto row = stream();
        row << std::setprecision(std::numeric_limits<double>::max_digits10)
            << sample.sample_id << ',' << sample.sample_ns << ',' << sample.temperature_c
            << ',' << sample.humidity_pct << ',' << sample.acceleration_m_s2
            << ',' << sample.valid << '\n';
        sensors.append(row.str());
        ++manifest.sensor_samples;
    }

    void add(const AccessUnit& unit, const Config& config) {
        const auto& info = unit.info;
        if (unit.bytes.empty() || unit.output_pts < 0 ||
            static_cast<std::uint64_t>(unit.output_pts) != info.set_id ||
            info.timebase.find_first_of(",\r\n\"") != std::string::npos)
            throw std::runtime_error("Invalid access unit");
        auto& track = tracks.at(info.channel);
        if (!track.video) {
            const char* ext = ".h264";
            if (config.codec == Codec::Raw) ext = ".yuv";
            else if (config.codec == Codec::HevcNvenc) ext = ".h265";
            const auto name = "channel_" + std::to_string(info.channel) + ext;
            track.video.emplace(part / name, space);
        }
        // Index exactly the contiguous range appended to this channel.
        const auto offset = track.video->offset();
        track.video->append(unit.bytes.data(), unit.bytes.size());
        auto row = stream();
        row << info.channel << ',' << info.set_id << ',' << info.source_epoch
            << ',' << info.source_seq << ',' << cell(info.source_pts) << ',';
        // OpenCV may expose no reliable source PTS. Preserve the empty PTS
        // and specify the timebase of the one known timestamp, output_pts.
        if (info.timebase.empty()) row << config.video.fps_den << '/' << config.video.fps_num;
        else row << info.timebase;
        row << ',' << cell(info.publish_ns) << ',' << unit.output_pts << ','
            << (unit.keyframe ? "keyframe" : "") << ',' << offset << ',' << unit.bytes.size() << '\n';
        frames.append(row.str());
        track.ticks.push_back(info.set_id);
        ++frame_count;
    }

    void commit(const Config& config) {
        for (const auto& track : tracks)
            if (track.ticks != track.expected)
                throw std::runtime_error("Accepted and encoded ticks differ");
        manifest.written_sets = manifest.accepted_sets;
        manifest.video_empty = manifest.accepted_sets == 0;
        auto& files = manifest.files;
        files.push_back(sets.close(manifest.expected_sets));
        files.push_back(frames.close(frame_count));
        files.push_back(sensors.close(manifest.sensor_samples));
        for (std::size_t i = 0; i < tracks.size(); ++i) {
            auto& track = tracks[i];
            if (track.video) files.push_back(track.video->close(track.ticks.size(), i));
        }
        space.refresh();
        Output metadata(part / "manifest.json", space);
        metadata.append(manifest_json(manifest, config));
        metadata.close(1);
        const auto final = part.parent_path() / part.stem();
        if (fs::exists(final)) throw std::runtime_error("Segment already exists");
        fsync_directory(part);
        fs::rename(part, final);
        fsync_directory(final.parent_path());
        manifest.complete = true;
    }
};
} // namespace

struct SegmentWriter::Impl {
    Config config;
    RunInfo run;
    CommitHandler on_commit;
    SegmentClock clock;
    fs::path directory;
    SpaceBudget space;
    std::map<std::uint64_t, Segment> active;
    // Encoder slots first, followed by assembler and sensor. No value means
    // even segment zero can still receive data from this producer.
    std::vector<std::optional<std::uint64_t>> through;
    std::mutex mutex;
    bool closed{};

    Impl(const Config& settings, RunInfo origin, CommitHandler callback)
        : config(settings), run(std::move(origin)), on_commit(std::move(callback)),
          clock(config.segment_ns), directory(config.out / ("run_" + run.run_id)),
          space(directory, config.min_free_bytes), through(config.sources.size() + 2) {
        if (config.sources.empty() || config.sources.size() > std::numeric_limits<std::uint64_t>::digits ||
            run.run_id.empty() ||
            run.run_id.find_first_of("/\\") != std::string::npos ||
            std::any_of(run.run_id.begin(), run.run_id.end(), [](unsigned char c) { return c < 32; }))
            throw std::invalid_argument("Invalid run ID or channel count");
        fs::create_directories(config.out);
        if (!fs::create_directory(directory)) throw std::runtime_error("Run already exists");
        fsync_directory(directory.parent_path());
    }

    std::size_t slot(Producer producer, std::size_t channel = 0) const {
        const auto n = config.sources.size();
        if (producer == Producer::Assembler) return n;
        if (producer == Producer::Sensor) return n + 1;
        if (channel >= n) throw std::out_of_range("Invalid encoder channel");
        return channel;
    }

    Segment& segment(std::size_t producer, std::uint64_t id) {
        auto& done = through.at(producer);
        if (done && *done >= id) throw std::runtime_error("Data after segment watermark");
        if (id != 0) done = id - 1;
        const auto limit = std::numeric_limits<std::int64_t>::max() / config.segment_ns;
        if (id >= static_cast<std::uint64_t>(limit)) throw std::overflow_error("Segment range");
        const auto existing = active.find(id);
        if (existing != active.end()) return existing->second;
        auto name = stream();
        name << "segment_" << std::setw(3) << std::setfill('0') << id << ".part";
        const auto path = directory / name.str();
        if (!fs::create_directory(path)) throw std::runtime_error("Segment part already exists");
        space.refresh();
        return active.try_emplace(id, path, config, run, id, space).first->second;
    }

    void receive(const SegmentDone& marker) {
        auto& done = through.at(slot(marker.producer, marker.channel));
        if (!done || *done < marker.segment_id) done = marker.segment_id;
    }
    void receive(const AccessUnit& unit) {
        segment(slot(Producer::Encoder, unit.info.channel), unit.segment_id)
            .add(unit, config);
    }
    void receive(const SetRecord& set) {
        segment(slot(Producer::Assembler), set.segment_id).add(set, config.drop_policy);
    }
    void receive(const SensorSample& sample) {
        if (sample.sample_ns >= 0)
            segment(slot(Producer::Sensor), clock.segment_for_ns(sample.sample_ns)).add(sample);
    }

    void drain(bool final) {
        while (!active.empty()) {
            const auto first = active.begin();
            const auto id = first->first;
            if (!final && !std::all_of(through.begin(), through.end(), [id](const auto& mark) {
                    return mark && *mark >= id;
                })) return;
            first->second.commit(config);
            auto committed = active.extract(first);
            if (on_commit) on_commit(committed.mapped().manifest);
        }
    }

    void stop() noexcept {
        closed = true;
        active.clear();
    }
};

SegmentWriter::SegmentWriter(const Config& config, RunInfo run, CommitHandler on_commit)
    : impl_(std::make_unique<Impl>(config, std::move(run), std::move(on_commit))) {}

SegmentWriter::~SegmentWriter() = default;

void SegmentWriter::write(WriteEvent event) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->closed) throw std::logic_error("Segment writer closed");
    try {
        std::visit([this](const auto& item) { impl_->receive(item); }, event);
        impl_->drain(false);
    } catch (...) {
        impl_->stop();
        throw;
    }
}

void SegmentWriter::finish() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->closed) return;
    impl_->closed = true;
    try {
        impl_->drain(true);
    } catch (...) {
        impl_->stop();
        throw;
    }
}

void SegmentWriter::abort() noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->stop();
}

std::uint64_t SegmentWriter::count_incomplete(const fs::path& out) {
    if (!fs::exists(out)) return 0;
    std::uint64_t count = 0;
    for (const auto& run : fs::directory_iterator(out)) {
        if (run.is_symlink() || !run.is_directory() ||
            run.path().filename().string().rfind("run_", 0) != 0) continue;
        for (const auto& dir : fs::directory_iterator(run.path())) {
            if (!dir.is_symlink() && dir.is_directory() && dir.path().extension() == ".part" &&
                dir.path().filename().string().rfind("segment_", 0) == 0) ++count;
        }
    }
    return count;
}
} // namespace sv
