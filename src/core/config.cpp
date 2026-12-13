#include "sv/config.hpp"

#include "sv/frame.hpp"
#include "sv/tick_schedule.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace sv {
namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::invalid_argument(message);
}

void validate_source(const VideoSourceConfig& source, Codec codec) {
    require(!source.valueless_by_exception(), "missing video source");
    if (const auto* file = std::get_if<FileSourceConfig>(&source)) {
        require(!file->path.empty(), "empty video path");
        require(file->decoder_threads >= 0, "negative decoder thread count");
        if (file->backend == FileBackend::FfmpegCuda) {
            require(!file->preloaded, "CUDA decoding cannot be preloaded");
            require(codec == Codec::H264Nvenc || codec == Codec::HevcNvenc,
                    "CUDA decoding requires an NVENC encoder");
        }
    } else if (const auto* webcam = std::get_if<WebcamSourceConfig>(&source)) {
        require(webcam->device >= 0, "negative webcam index");
    } else if (const auto* stream = std::get_if<NetworkSourceConfig>(&source)) {
        require(!stream->url.empty(), "empty video URL");
        require(stream->open_timeout_ms > 0 && stream->read_timeout_ms > 0 &&
                stream->reconnect_ms >= 0, "invalid stream timeouts");
    } else {
        require(std::get<SyntheticSourceConfig>(source).delay_ns >= 0, "negative source delay");
    }
}

void validate_network(const NetworkConfig& network) {
    if (!network.enabled) return;
    require(!network.http_url.empty(), "empty status URL");
    require(!network.mqtt_host.empty(), "empty MQTT host");
    require(network.mqtt_port > 0 && network.mqtt_port <= 65535, "invalid MQTT port");
    require(network.tls.cert_file.empty() == network.tls.key_file.empty(),
            "TLS client certificate and key must be provided together");
}

} // namespace

std::size_t VideoConfig::i420_bytes() const {
    require(width > 0 && height > 0 && width % 2 == 0 && height % 2 == 0,
            "I420 requires positive even dimensions");
    const auto w = static_cast<std::size_t>(width);
    const auto h = static_cast<std::size_t>(height);
    constexpr auto limit = std::numeric_limits<std::size_t>::max();
    require(w <= limit / h, "pixel count overflow");
    const auto pixels = w * h;
    require(pixels <= limit - pixels / 2, "I420 byte count overflow");
    return pixels + pixels / 2;
}

void validate_config(const Config& config) {
    require(!config.collector_id.empty(), "empty collector ID");
    require(!config.out.empty(), "empty output path");
    const auto channels = config.sources.size();
    require(channels >= 1 && channels <= 16, "expected one to sixteen channels");
    for (const auto& source : config.sources) validate_source(source, config.codec);

    const auto& video = config.video;
    const auto bytes = video.i420_bytes();
    require(video.x264_threads > 0 && video.opencv_threads >= 0, "invalid video thread count");
    require(std::isfinite(video.crf) && video.crf >= 0 && video.crf <= 51, "invalid CRF");
    require(config.codec == Codec::X264 || config.codec == Codec::Raw ||
            config.codec == Codec::Null || config.codec == Codec::H264Nvenc ||
            config.codec == Codec::HevcNvenc, "invalid codec");

    const TickSchedule schedule(video.fps_num, video.fps_den);
    require(schedule.period_ns() > 0, "video period below one nanosecond");
    require(config.segment_ns > 0, "segment duration must be positive");
    constexpr auto max_ns = std::numeric_limits<std::int64_t>::max();
    require(config.prefetch_ms >= 0 && config.prefetch_ms <= max_ns / 1'000'000,
            "invalid prefetch interval");
    require(config.queue_mode == QueueMode::Mutex || config.queue_mode == QueueMode::LockFreeSpsc,
            "invalid queue mode");
    require(config.drop_policy == DropPolicy::StrictAllChannels ||
            config.drop_policy == DropPolicy::PreserveAvailable, "invalid drop policy");
    require(config.status_batch_ms >= 0 && config.status_batch_ms <= max_ns / 1'000'000,
            "invalid status batch interval");
    if (config.max_sets) {
        require(*config.max_sets > 0, "max_sets must be positive");
        try {
            const auto last = schedule.target_ns(*config.max_sets - 1);
            require(last <= max_ns - schedule.period_ns() / 2, "last deadline out of range");
        } catch (const std::overflow_error&) {
            throw std::invalid_argument("max_sets exceeds schedule range");
        }
    }

    constexpr auto limit = std::numeric_limits<std::size_t>::max();
    require(config.pool_slots > 0 && config.pool_slots <= limit / channels / bytes &&
            config.pool_slots <= std::vector<Slot>{}.max_size(), "invalid buffer pool size");
    require(config.queue_depth > 0 &&
            config.queue_depth <= std::vector<std::optional<EncodeJob>>{}.max_size() / channels,
            "invalid queue depth");
    require(config.storage_capacity > 0 &&
            config.storage_capacity <= std::vector<WriteEvent>{}.max_size(),
            "invalid storage capacity");

    require(config.sensor_hz > 0 && config.sensor_hz <= 1'000'000'000, "invalid sensor rate");
    require(!config.sensor.valueless_by_exception(), "missing sensor source");
    if (const auto* csv = std::get_if<CsvSensorConfig>(&config.sensor)) {
        require(!csv->path.empty(), "empty sensor path");
    }
    validate_network(config.network);
}

} // namespace sv
