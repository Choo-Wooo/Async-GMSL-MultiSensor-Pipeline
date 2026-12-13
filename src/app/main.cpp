#include "sv/app.hpp"
#include "sv/bounded_queue.hpp"
#include "sv/controller.hpp"
#include "sv/media_adapters.hpp"
#include "sv/net_adapters.hpp"
#include "sv/scope_exit.hpp"
#include "sv/status_reporter.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <csignal>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>

namespace sv {
namespace {
using namespace std::chrono_literals;

std::atomic<bool> interrupted{false};
static_assert(std::atomic<bool>::is_always_lock_free);
void interrupt(int) noexcept { interrupted.store(true); }

constexpr char usage[] = R"(sv_recorder [--config FILE] [--validate-only] [--help]
  --max-sets N --out DIR --segment-sec S --codec x264|raw|null|h264_nvenc|hevc_nvenc
  --source-mode synthetic|file|opencv|ffmpeg|gstreamer|cuda|preloaded|webcam|network
  --input PATH_OR_URL (repeat per channel) --loop   (file uses OpenCV)
  --channels 1..16 (default 3) --width W --height H --fps NUM[/DEN]
  --decoder-threads N (default 1) --x264-threads N --opencv-threads N
  --queue-depth N --pool-slots N
  --queue-mode mutex|spsc (default mutex, JSON queue_mode)
  --drop-policy strict|preserve (default strict, JSON drop_policy)
  --status-batch-ms N (default 50, 0 publishes every tick, JSON status_batch_ms)
  --sensor-csv FILE --seed N
  --idle --no-network --http-url URL --mqtt-host HOST --mqtt-port PORT
  --disable-remote-control --require-target-id
)";

template<class T>
T number(const std::string& value) {
    T n{};
    const auto end = value.data() + value.size();
    const auto r = std::from_chars(value.data(), end, n);
    if (r.ec != std::errc{} || r.ptr != end) throw std::invalid_argument("invalid number");
    return n;
}

struct SourceOptions {
    std::string mode;
    std::optional<std::size_t> channels;
    std::optional<int> decoder_threads;
    std::vector<std::string> inputs;
    bool loop{};

    void apply(Config& c) const {
        const auto count = channels.value_or(inputs.empty() ? c.sources.size() : inputs.size());
        if (count < 1 || count > 16 || (!inputs.empty() && inputs.size() != count)) {
            throw std::invalid_argument("invalid channel count");
        }
        c.sources.resize(count, SyntheticSourceConfig{});
        for (std::size_t i = 0; i < count; ++i) {
            auto& s = c.sources[i];
            if (mode == "synthetic") {
                if (!std::holds_alternative<SyntheticSourceConfig>(s)) s = SyntheticSourceConfig{};
            } else if (mode == "file" || mode == "opencv" || mode == "preloaded" ||
                       mode == "ffmpeg" || mode == "gstreamer" || mode == "cuda") {
                if (!std::holds_alternative<FileSourceConfig>(s)) s = FileSourceConfig{};
                auto& file = std::get<FileSourceConfig>(s);
                file.preloaded = mode == "preloaded";
                if (mode == "ffmpeg") file.backend = FileBackend::FfmpegCpu;
                else if (mode == "gstreamer") file.backend = FileBackend::GStreamer;
                else if (mode == "cuda") file.backend = FileBackend::FfmpegCuda;
                else file.backend = FileBackend::OpenCV;
            } else if (mode == "network") {
                if (!std::holds_alternative<NetworkSourceConfig>(s)) s = NetworkSourceConfig{};
            } else if (mode == "webcam") {
                if (!std::holds_alternative<WebcamSourceConfig>(s)) s = WebcamSourceConfig{static_cast<int>(i)};
            } else if (!mode.empty()) throw std::invalid_argument("unknown source mode");

            if (auto* file = std::get_if<FileSourceConfig>(&s)) {
                if (!inputs.empty()) file->path = inputs[i];
                if (decoder_threads) file->decoder_threads = *decoder_threads;
                if (loop) file->loop = true;
            } else if (!inputs.empty()) {
                if (auto* net = std::get_if<NetworkSourceConfig>(&s)) net->url = inputs[i];
                else if (auto* cam = std::get_if<WebcamSourceConfig>(&s)) cam->device = number<int>(inputs[i]);
                else throw std::invalid_argument("unexpected input");
            }
        }
    }
};

Config options(int argc, char** argv, bool& validate_only) {
    Config c;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--config") {
            if (++i >= argc) throw std::invalid_argument("missing configuration");
            c = load_config(argv[i]);
        }
    }
    SourceOptions sources;
    auto& v = c.video;
    for (int i = 1; i < argc; ++i) {
        const std::string key = argv[i];
        if (key == "--validate-only") { validate_only = true; continue; }
        if (key == "--loop") { sources.loop = true; continue; }
        if (key == "--idle") { c.idle = true; continue; }
        if (key == "--no-network") { c.network.enabled = false; continue; }
        if (key == "--disable-remote-control") { c.network.remote_control_enabled = false; continue; }
        if (key == "--require-target-id") { c.network.require_target_collector_id = true; continue; }
        if (++i >= argc) throw std::invalid_argument("missing option value");
        const std::string value = argv[i];
        if (value.empty() || value.rfind("--", 0) == 0) throw std::invalid_argument("missing value");
        if (key == "--config") continue;
        if (key == "--out") c.out = value;
        else if (key == "--max-sets") c.max_sets = number<std::uint64_t>(value);
        else if (key == "--segment-sec") {
            const auto sec = number<std::uint64_t>(value);
            if (sec > std::numeric_limits<std::int64_t>::max() / 1'000'000'000) {
                throw std::invalid_argument("duration overflow");
            }
            c.segment_ns = static_cast<std::int64_t>(sec) * 1'000'000'000;
        } else if (key == "--codec") {
            if (value == "x264") c.codec = Codec::X264;
            else if (value == "raw") c.codec = Codec::Raw;
            else if (value == "null") c.codec = Codec::Null;
            else if (value == "h264_nvenc") c.codec = Codec::H264Nvenc;
            else if (value == "hevc_nvenc") c.codec = Codec::HevcNvenc;
            else throw std::invalid_argument("unknown codec");
        } else if (key == "--source-mode" || key == "--source") sources.mode = value;
        else if (key == "--input" || key == "--uri") sources.inputs.push_back(value);
        else if (key == "--channels") sources.channels = number<std::size_t>(value);
        else if (key == "--decoder-threads") {
            sources.decoder_threads = number<int>(value);
            if (*sources.decoder_threads < 0) throw std::invalid_argument("negative decoder thread count");
        }
        else if (key == "--width") v.width = number<int>(value);
        else if (key == "--height") v.height = number<int>(value);
        else if (key == "--fps") {
            const auto slash = value.find('/');
            v.fps_num = number<std::uint32_t>(value.substr(0, slash));
            v.fps_den = slash == std::string::npos ? 1U : number<std::uint32_t>(value.substr(slash + 1));
        } else if (key == "--x264-threads") v.x264_threads = number<int>(value);
        else if (key == "--opencv-threads") v.opencv_threads = number<int>(value);
        else if (key == "--queue-depth") c.queue_depth = number<std::size_t>(value);
        else if (key == "--drop-policy") c.drop_policy = parse_drop_policy(value);
        else if (key == "--queue-mode") {
            if (value == "mutex") c.queue_mode = QueueMode::Mutex;
            else if (value == "spsc") c.queue_mode = QueueMode::LockFreeSpsc;
            else throw std::invalid_argument("unknown queue mode");
        } else if (key == "--status-batch-ms") c.status_batch_ms = number<std::int64_t>(value);
        else if (key == "--pool-slots") c.pool_slots = number<std::size_t>(value);
        else if (key == "--sensor-csv") c.sensor = CsvSensorConfig{value};
        else if (key == "--seed") c.sensor = SimulatedSensorConfig{number<std::uint32_t>(value)};
        else if (key == "--http-url") c.network.http_url = value;
        else if (key == "--mqtt-host") c.network.mqtt_host = value;
        else if (key == "--mqtt-port") c.network.mqtt_port = number<int>(value);
        else throw std::invalid_argument("unknown option");
    }
    sources.apply(c);
    validate_config(c);
    const auto& url = c.network.http_url;
    if (c.network.enabled && url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) {
        throw std::invalid_argument("expected HTTP or HTTPS URL");
    }
    return c;
}

// Serialize boots sharing a recording root. Rename the new high water mark
// before publishing anything, even when the wall clock has moved backwards.
std::uint64_t next_boot(const std::filesystem::path& out, UtcTime now) {
    std::filesystem::create_directories(out);
    const int dir = open(out.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0) throw std::runtime_error("output directory unavailable");
    ScopeExit close_dir([dir] { close(dir); });
    if (flock(dir, LOCK_EX) != 0) throw std::runtime_error("cannot lock output directory");
    const auto path = out / ".sv_boot_seq";
    std::uint64_t last = 0;
    if (std::filesystem::exists(path)) {
        std::ifstream input(path);
        std::string line;
        if (!std::getline(input, line)) throw std::runtime_error("missing boot sequence");
        last = number<std::uint64_t>(line);
    }
    if (last >= static_cast<std::uint64_t>(INT64_MAX)) throw std::overflow_error("boot sequence exhausted");
    const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();
    const auto next = std::max(last + 1, static_cast<std::uint64_t>(std::max<std::int64_t>(stamp, 0)));
    const auto temp = out / ".sv_boot_seq.tmp";
    const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) throw std::runtime_error("cannot create boot sequence");
    ScopeExit close_file([fd] { close(fd); });
    const auto data = std::to_string(next) + "\n";
    if (write(fd, data.data(), data.size()) != static_cast<ssize_t>(data.size()) || fsync(fd) != 0) {
        throw std::runtime_error("cannot persist boot sequence");
    }
    std::filesystem::rename(temp, path);
    if (::fsync(dir) != 0) throw std::runtime_error("cannot persist boot sequence rename");
    return next;
}

int run(const Config& c) {
    std::signal(SIGINT, interrupt);
    std::signal(SIGTERM, interrupt);
    NetworkRuntime runtime;
    SystemClock clock;
    StatusSnapshot initial;
    initial.collector_id = c.collector_id;
    initial.boot_seq = next_boot(c.out, clock.utc_now());
    initial.incomplete_segments = SegmentWriter::count_incomplete(c.out);
    StatusBoard board(std::move(initial));
    if (c.video.opencv_threads > 0) set_opencv_threads(c.video.opencv_threads);

    BoundedQueue<Command> commands(256);
    auto http = c.network.enabled ? make_http_client(c.network) : nullptr;
    std::unique_ptr<StatusReporter> reporter;
    auto mqtt = c.network.enabled ? make_mqtt_client(c.network, c.collector_id) : nullptr;
    if (mqtt) {
        mqtt->start([&commands](Command command) { commands.try_push(std::move(command)); });
        reporter = std::make_unique<StatusReporter>(board, *http, clock);
        reporter->start();
    }
    bool pending = false;
    const auto publish = [&mqtt, &clock, &board, &pending] {
        try {
            pending = mqtt && !mqtt->publish(board.next_report(clock.utc_now()));
        } catch (...) {
            pending = true;
        }
    };
    Controller controller(c, make_resources, clock, board);
    controller.on_transition(publish);
    if (!c.idle && !interrupted) controller.start();
    else publish();
    auto next = clock.now() + 5s;
    auto retry = clock.now() + 250ms;
    while (!interrupted) {
        const auto state = controller.state();
        if (!c.idle && (state == CollectorState::Idle || state == CollectorState::Failed)) break;
        // Poll one command at a time so repeated IDs each produce a result.
        auto cmd = commands.pop_until(clock.now() + 20ms);
        if (interrupted) break;
        if (cmd) static_cast<void>(controller.submit(std::move(*cmd)));
        controller.poll();
        const auto now = clock.now();
        if (cmd || now >= next || (pending && now >= retry)) {
            publish();
            retry = now + 250ms;
            if (now >= next) next += ((now - next) / 5s + 1) * 5s;
        }
    }
    commands.close();
    if (controller.state() == CollectorState::Running) controller.stop();
    if (mqtt) mqtt->stop();
    if (reporter) reporter->stop();
    if (controller.state() == CollectorState::Failed && !c.idle) {
        std::cerr << "Recording failed\n";
        return 1;
    }
    return 0;
}
} // namespace
} // namespace sv

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--help") {
            std::cout << sv::usage;
            return 0;
        }
    }
    sv::Config config;
    try {
        bool validate_only = false;
        config = sv::options(argc, argv, validate_only);
        if (validate_only) return 0;
    } catch (...) {
        std::cerr << "Invalid recorder configuration or arguments. See --help.\n";
        return 2;
    }
    try {
        return sv::run(config);
    } catch (...) {
        std::cerr << "Recorder initialization or runtime failure\n";
        return 1;
    }
}
