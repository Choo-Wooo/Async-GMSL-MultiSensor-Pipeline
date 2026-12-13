#pragma once

#include "sv/status.hpp"

#include <functional>

namespace sv {

struct VideoRequest {
    std::size_t channel;
    std::uint64_t tick;
    TimePoint t0, target;
    Nanoseconds period;
    BufferPool& pool;
    IClock& clock;
    StopState& stop;
};

struct IVideoSource {
    virtual ~IVideoSource() = default;
    [[nodiscard]] virtual SourceTraits traits() const = 0;
    virtual ReadVideo read(const VideoRequest& request) = 0;
    virtual void request_stop() noexcept {}
};
struct ISensorSource {
    virtual ~ISensorSource() = default;
    virtual ReadSensor read(std::uint64_t sample_id, std::int64_t target_ns) = 0;
};
struct IEncoder {
    virtual ~IEncoder() = default;
    virtual std::vector<AccessUnit> encode(EncodeJob job) = 0;
    virtual std::vector<AccessUnit> flush() = 0;
};
struct ISegmentSink {
    virtual ~ISegmentSink() = default;
    virtual void write(WriteEvent event) = 0;
    virtual void finish() = 0;
    virtual void abort() noexcept = 0;
};
struct ISyncStatusProvider {
    virtual ~ISyncStatusProvider() = default;
    [[nodiscard]] virtual SyncStatus sync_status(TimePoint now) const = 0;
};
struct IHttpClient {
    virtual ~IHttpClient() = default;
    virtual bool post(const StatusSnapshot& status) = 0;
};

enum class Action { Start, Stop };
struct Command {
    std::string command_id{};
    Action action{Action::Start};
    std::optional<std::uint64_t> target_boot_seq{};
    std::optional<std::string> target_collector_id{};
};
using CommandHandler = std::function<void(Command)>;

struct IMqttClient {
    virtual ~IMqttClient() = default;
    virtual void start(CommandHandler handler) = 0;
    virtual bool publish(const StatusSnapshot& status) = 0;
    virtual void stop() noexcept = 0;
};

} // namespace sv
