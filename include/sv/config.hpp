#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace sv {

enum class FileBackend { OpenCV, FfmpegCpu, GStreamer, FfmpegCuda };

struct FileSourceConfig {
    std::filesystem::path path{};
    bool loop{};
    bool preloaded{};
    FileBackend backend{FileBackend::OpenCV};
    int decoder_threads{1};
};
struct WebcamSourceConfig { int device{}; };
struct NetworkSourceConfig {
    std::string url{};
    int open_timeout_ms{3000}, read_timeout_ms{2000}, reconnect_ms{500};
};
struct SyntheticSourceConfig {
    std::int64_t delay_ns{}, drift_ns_per_tick{};
    std::uint64_t missing_every{};
    std::vector<std::uint64_t> missing_ticks{};
    std::uint32_t seed{1};
    bool high_motion{};
};
using VideoSourceConfig = std::variant<FileSourceConfig, WebcamSourceConfig,
                                       NetworkSourceConfig, SyntheticSourceConfig>;
struct CsvSensorConfig { std::filesystem::path path{}; };
struct SimulatedSensorConfig { std::uint32_t seed{42}; };
using SensorConfig = std::variant<CsvSensorConfig, SimulatedSensorConfig>;
enum class Codec { X264, Raw, Null, H264Nvenc, HevcNvenc };
enum class QueueMode { Mutex, LockFreeSpsc };
enum class DropPolicy { StrictAllChannels, PreserveAvailable };

struct VideoConfig {
    int width{1920}, height{1080};
    std::uint32_t fps_num{25}, fps_den{1};
    int x264_threads{1}, opencv_threads{0};
    double crf{23.0};
    [[nodiscard]] std::size_t i420_bytes() const;
};
struct TlsConfig {
    std::string ca_file{}, cert_file{}, key_file{};
};
struct NetworkConfig {
    bool enabled{true};
    std::string http_url{"http://127.0.0.1:8000/status"};
    std::string mqtt_host{"127.0.0.1"};
    int mqtt_port{1883};
    TlsConfig tls{};
    bool remote_control_enabled{true};
    bool require_target_collector_id{false};
};
struct Config {
    std::string collector_id{"sv-01"};
    VideoConfig video{};
    std::vector<VideoSourceConfig> sources{SyntheticSourceConfig{}, SyntheticSourceConfig{},
                                           SyntheticSourceConfig{}};
    SensorConfig sensor{SimulatedSensorConfig{}};
    std::uint32_t sensor_hz{10};
    std::filesystem::path out{"out"};
    std::int64_t segment_ns{180'000'000'000LL};
    std::uint64_t min_free_bytes{64ULL * 1024 * 1024};
    std::optional<std::uint64_t> max_sets{};
    Codec codec{Codec::X264};
    std::size_t queue_depth{3}, pool_slots{8}, storage_capacity{64};
    std::int64_t prefetch_ms{250};
    bool idle{false};
    NetworkConfig network{};
    QueueMode queue_mode{QueueMode::Mutex};
    std::int64_t status_batch_ms{50}; // Zero publishes rates on every tick.
    DropPolicy drop_policy{DropPolicy::StrictAllChannels};
};

// Throws std::invalid_argument for invalid settings. JSON belongs to the app.
void validate_config(const Config& config);

} // namespace sv
