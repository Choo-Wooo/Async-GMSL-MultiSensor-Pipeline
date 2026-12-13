#pragma once

#include "sv/buffer_pool.hpp"
#include "sv/time.hpp"

#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace sv {

enum class SyncBasis { Simulation, HostObservation, SourceClock, Hardware };
enum class DropReason { None, Timeout, Missing, Offset, Overload };
[[nodiscard]] const char* to_string(SyncBasis value) noexcept;
[[nodiscard]] const char* to_string(DropReason value) noexcept;

struct SourceTraits {
    SyncBasis sync_basis{SyncBasis::Simulation};
    bool live{};
    int width{}, height{};
    double fps{};
    std::string clock_domain{}, reference_event{};
    bool exposure_verified{};
    bool owns_pool{false};
};

// Borrowed for one synchronous call only. Never retain or queue this view.
struct I420Span {
    std::uint8_t* data{};
    std::size_t size{};
    int width{}, height{};
};

struct FrameInfo {
    std::size_t channel{};
    std::uint64_t set_id{}, source_epoch{}, source_seq{};
    std::optional<std::int64_t> source_pts{};
    std::string timebase{};
    std::optional<std::int64_t> arrival_ns{}, ready_ns{}, publish_ns{}, hardware_time{};
};

enum class FrameMemoryKind { CpuI420, CudaHwFrame, DmaBuf };

// Type-erased RAII handle for zero-copy hardware/DMA frames (e.g. CUDA AVFrame, V4L2 DMABUF).
// sv_core stays free of FFmpeg/CUDA/V4L2 headers; media adapters supply the deleter in owner.
struct HwFrameHandle {
    FrameMemoryKind kind{FrameMemoryKind::CpuI420};
    int width{};
    int height{};
    std::uint64_t native_format{};
    int dmabuf_fd{-1};
    std::shared_ptr<void> owner{};
    [[nodiscard]] explicit operator bool() const noexcept { return owner != nullptr; }
};

struct PreparedFrame {
    FrameInfo info{};
    BufferLease lease{};
    HwFrameHandle hw{};
    [[nodiscard]] bool has_payload() const noexcept {
        return static_cast<bool>(lease) || static_cast<bool>(hw);
    }
};
struct Missing {
    std::string reason{"not_ready"};
    FrameInfo info{};
};
struct Eof {};
struct SourceError { std::string message{}; };
using ReadVideo = std::variant<PreparedFrame, Missing, Eof, SourceError>;

struct SensorSample {
    std::uint64_t sample_id{};
    std::int64_t sample_ns{};
    double temperature_c{}, humidity_pct{}, acceleration_m_s2{};
    bool valid{true};
};
using ReadSensor = std::variant<SensorSample, Eof, SourceError>;

struct EncodeJob {
    PreparedFrame frame{};
    std::uint64_t segment_id{};
};
struct AccessUnit {
    FrameInfo info{};
    std::uint64_t segment_id{};
    std::int64_t output_pts{};
    bool keyframe{};
    std::vector<std::uint8_t> bytes{};
};
struct FrameRecord {
    FrameInfo info{};
    std::int64_t output_pts{};
    bool keyframe{};
    std::uint64_t byte_offset{}, byte_size{};
};

struct SetRecord {
    std::uint64_t set_id{}, segment_id{};
    std::int64_t target_ns{};
    std::vector<FrameInfo> channels{};
    std::uint64_t missing_mask{};
    std::optional<std::int64_t> offset_ns{};
    std::int64_t lateness_ns{};
    DropReason drop_reason{DropReason::None};
    [[nodiscard]] bool accepted() const noexcept { return drop_reason == DropReason::None; }
};

// Inclusive watermark. A producer cannot emit further events through segment_id.
enum class Producer { Assembler, Encoder, Sensor };
struct SegmentDone {
    Producer producer{};
    std::size_t channel{};
    std::uint64_t segment_id{};
};
using WriteEvent = std::variant<SetRecord, AccessUnit, SensorSample, SegmentDone>;

struct FileInfo {
    std::string path{};
    std::uint64_t bytes{}, count{};
    std::optional<std::size_t> channel{};
};
struct SegmentManifest {
    std::string run_id{}, t0_utc{};
    std::uint64_t segment_id{};
    std::int64_t start_ns{}, end_ns{};
    std::uint64_t expected_sets{}, accepted_sets{}, written_sets{}, sensor_samples{};
    std::vector<FileInfo> files{};
    bool complete{}, video_empty{};
};

} // namespace sv
