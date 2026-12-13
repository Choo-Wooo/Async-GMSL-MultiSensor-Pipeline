#include "sv/app.hpp"
#include "sv/bench_adapters.hpp"
#include "sv/media_adapters.hpp"
#include "sv/sensor_sources.hpp"
#include "sv/synthetic_source.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>

namespace sv {
namespace {
using Json = nlohmann::json;

void fields(const Json& obj, std::initializer_list<const char*> keys) {
    if (!obj.is_object()) throw std::invalid_argument("expected JSON object");
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (std::find(keys.begin(), keys.end(), it.key()) == keys.end()) {
            throw std::invalid_argument("unknown configuration key");
        }
    }
}

template<class T>
T integer(const Json& j) {
    if (!j.is_number_integer()) throw std::invalid_argument("expected integer");
    const auto text = j.dump();
    T value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{}) throw std::invalid_argument("integer out of range");
    return value;
}

template<class T>
void read(const Json& obj, const char* key, T& dest) {
    if (!obj.contains(key)) return;
    const auto& j = obj.at(key);
    if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
        dest = integer<T>(j);
    } else if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, std::filesystem::path>) {
        auto str = j.get<std::string>();
        if (str.find('\0') != std::string::npos) throw std::invalid_argument("embedded NUL");
        dest = std::move(str);
    } else {
        if constexpr (std::is_floating_point_v<T>) {
            if (!j.is_number()) throw std::invalid_argument("expected number");
        }
        dest = j.get<T>();
    }
}

VideoSourceConfig source_config(const Json& j, std::size_t channel) {
    const auto type = j.at("type").get<std::string>();
    if (type == "file" || type == "preloaded") {
        fields(j, {"type", "path", "loop", "preloaded", "backend", "decoder_threads"});
        FileSourceConfig s;
        s.preloaded = type == "preloaded";
        read(j, "path", s.path);
        read(j, "loop", s.loop);
        read(j, "preloaded", s.preloaded);
        read(j, "decoder_threads", s.decoder_threads);
        if (j.contains("backend")) {
            const auto& backend = j.at("backend");
            if (backend == "ffmpeg") s.backend = FileBackend::FfmpegCpu;
            else if (backend == "gstreamer") s.backend = FileBackend::GStreamer;
            else if (backend == "cuda") s.backend = FileBackend::FfmpegCuda;
            else if (backend != "opencv") throw std::invalid_argument("unknown file backend");
        }
        return s;
    }
    if (type == "webcam") {
        fields(j, {"type", "device"});
        WebcamSourceConfig s{static_cast<int>(channel)};
        read(j, "device", s.device);
        return s;
    }
    if (type == "network") {
        fields(j, {"type", "url", "open_timeout_ms", "read_timeout_ms", "reconnect_ms"});
        NetworkSourceConfig s;
        read(j, "url", s.url);
        read(j, "open_timeout_ms", s.open_timeout_ms);
        read(j, "read_timeout_ms", s.read_timeout_ms);
        read(j, "reconnect_ms", s.reconnect_ms);
        return s;
    }
    if (type != "synthetic") throw std::invalid_argument("unknown video source");
    fields(j, {"type", "delay_ns", "drift_ns_per_tick", "missing_every", "missing_ticks",
               "seed", "high_motion"});
    SyntheticSourceConfig s;
    read(j, "delay_ns", s.delay_ns);
    read(j, "drift_ns_per_tick", s.drift_ns_per_tick);
    read(j, "missing_every", s.missing_every);
    read(j, "seed", s.seed);
    read(j, "high_motion", s.high_motion);
    if (j.contains("missing_ticks")) {
        const auto& ticks = j.at("missing_ticks");
        if (!ticks.is_array()) throw std::invalid_argument("expected missing_ticks array");
        for (const auto& tick : ticks) s.missing_ticks.push_back(integer<std::uint64_t>(tick));
    }
    return s;
}

void network_config(const Json& j, NetworkConfig& n) {
    fields(j, {"enabled", "http_url", "mqtt_host", "mqtt_port", "tls",
               "remote_control_enabled", "require_target_collector_id"});
    read(j, "enabled", n.enabled);
    read(j, "remote_control_enabled", n.remote_control_enabled);
    read(j, "require_target_collector_id", n.require_target_collector_id);
    read(j, "http_url", n.http_url);
    read(j, "mqtt_host", n.mqtt_host);
    read(j, "mqtt_port", n.mqtt_port);
    if (j.contains("tls")) {
        const auto& tls = j.at("tls");
        fields(tls, {"ca_file", "cert_file", "key_file"});
        read(tls, "ca_file", n.tls.ca_file);
        read(tls, "cert_file", n.tls.cert_file);
        read(tls, "key_file", n.tls.key_file);
    }
}

std::unique_ptr<IVideoSource> make_source(VideoConfig video, const VideoSourceConfig& source) {
    if (const auto* file = std::get_if<FileSourceConfig>(&source)) {
        if (file->preloaded) return make_preloaded_source(video, *file);
        switch (file->backend) {
        case FileBackend::OpenCV: return make_file_source(video, *file);
        case FileBackend::FfmpegCpu: return make_ffmpeg_source(video, *file);
        case FileBackend::GStreamer: return make_gstreamer_source(video, *file);
        case FileBackend::FfmpegCuda: return make_cuda_source(video, *file);
        }
        throw std::invalid_argument("unknown file backend");
    }
    if (const auto* cam = std::get_if<WebcamSourceConfig>(&source)) return make_webcam_source(video, *cam);
    if (const auto* net = std::get_if<NetworkSourceConfig>(&source)) return make_network_source(video, *net);
    return std::make_unique<SyntheticVideoSource>(video, std::get<SyntheticSourceConfig>(source));
}
} // namespace

DropPolicy parse_drop_policy(const std::string& value) {
    if (value == "strict") return DropPolicy::StrictAllChannels;
    if (value == "preserve") return DropPolicy::PreserveAvailable;
    throw std::invalid_argument("unknown drop policy");
}

Config load_config(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) throw std::invalid_argument("cannot open configuration");
    const auto j = Json::parse(input);
    fields(j, {"collector_id", "out", "idle", "max_sets", "segment_sec", "codec", "queue_depth",
               "pool_slots", "storage_capacity", "min_free_bytes", "prefetch_ms", "video", "sources",
               "sensor", "sensor_hz", "network", "queue_mode", "status_batch_ms", "drop_policy"});
    Config c;
    read(j, "collector_id", c.collector_id);
    read(j, "out", c.out);
    read(j, "idle", c.idle);
    read(j, "queue_depth", c.queue_depth);
    if (j.contains("drop_policy")) c.drop_policy = parse_drop_policy(j.at("drop_policy").get<std::string>());
    if (j.contains("queue_mode")) {
        const auto& mode = j.at("queue_mode");
        if (mode == "mutex") c.queue_mode = QueueMode::Mutex;
        else if (mode == "spsc") c.queue_mode = QueueMode::LockFreeSpsc;
        else throw std::invalid_argument("unknown queue mode");
    }
    read(j, "status_batch_ms", c.status_batch_ms);
    read(j, "pool_slots", c.pool_slots);
    read(j, "storage_capacity", c.storage_capacity);
    read(j, "min_free_bytes", c.min_free_bytes);
    read(j, "prefetch_ms", c.prefetch_ms);
    read(j, "sensor_hz", c.sensor_hz);
    if (j.contains("max_sets")) c.max_sets = integer<std::uint64_t>(j.at("max_sets"));
    if (j.contains("segment_sec")) {
        const auto seconds = integer<std::uint64_t>(j.at("segment_sec"));
        if (seconds > std::numeric_limits<std::int64_t>::max() / 1'000'000'000) {
            throw std::invalid_argument("segment duration overflow");
        }
        c.segment_ns = static_cast<std::int64_t>(seconds) * 1'000'000'000;
    }
    if (j.contains("codec")) {
        const auto& codec = j.at("codec");
        if (codec == "raw") c.codec = Codec::Raw;
        else if (codec == "null") c.codec = Codec::Null;
        else if (codec == "h264_nvenc") c.codec = Codec::H264Nvenc;
        else if (codec == "hevc_nvenc") c.codec = Codec::HevcNvenc;
        else if (codec != "x264") throw std::invalid_argument("unknown codec");
    }
    if (j.contains("video")) {
        const auto& v = j.at("video");
        fields(v, {"width", "height", "fps_num", "fps_den", "x264_threads", "opencv_threads", "crf"});
        read(v, "width", c.video.width);
        read(v, "height", c.video.height);
        read(v, "fps_num", c.video.fps_num);
        read(v, "fps_den", c.video.fps_den);
        read(v, "x264_threads", c.video.x264_threads);
        read(v, "opencv_threads", c.video.opencv_threads);
        read(v, "crf", c.video.crf);
    }
    if (j.contains("sources")) {
        const auto& sources = j.at("sources");
        if (!sources.is_array()) throw std::invalid_argument("expected sources array");
        c.sources.clear();
        for (const auto& s : sources) c.sources.push_back(source_config(s, c.sources.size()));
    }
    if (j.contains("sensor")) {
        const auto& s = j.at("sensor");
        if (s.at("type") == "csv") {
            fields(s, {"type", "path"});
            CsvSensorConfig csv;
            read(s, "path", csv.path);
            c.sensor = csv;
        } else if (s.at("type") == "simulated") {
            fields(s, {"type", "seed"});
            read(s, "seed", std::get<SimulatedSensorConfig>(c.sensor).seed);
        } else throw std::invalid_argument("unknown sensor type");
    }
    if (j.contains("network")) network_config(j.at("network"), c.network);
    return c; // Validate only after applying CLI overrides.
}

SessionResources make_resources(const Config& c) {
    SessionResources resources;
    for (const auto& source : c.sources) {
        resources.sources.push_back(make_source(c.video, source));
        switch (c.codec) {
        case Codec::Raw:
            resources.encoders.push_back(make_raw_encoder(c.video));
            break;
        case Codec::H264Nvenc:
        case Codec::HevcNvenc:
            resources.encoders.push_back(make_nvenc_encoder(c.video, c.codec));
            break;
        case Codec::X264:
        case Codec::Null:
            resources.encoders.push_back(make_x264_encoder(c.video));
            break;
        }
    }
    if (const auto* csv = std::get_if<CsvSensorConfig>(&c.sensor)) {
        resources.sensor = std::make_unique<CsvSensorSource>(csv->path);
    } else {
        resources.sensor = std::make_unique<SimulatedSensorSource>(std::get<SimulatedSensorConfig>(c.sensor).seed);
    }
    if (c.codec == Codec::Null) {
        resources.sink_factory = [](const Config&, const RunInfo&, const CommitHandler&) {
            return make_null_sink();
        };
    }
    return resources;
}
} // namespace sv
