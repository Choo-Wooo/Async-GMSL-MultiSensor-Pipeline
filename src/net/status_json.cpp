#include "sv/net_adapters.hpp"

#include <nlohmann/json.hpp>

namespace sv {
namespace {
using Json = nlohmann::json;

template<class T>
Json nullable(const std::optional<T>& value) {
    return value ? Json(*value) : Json(nullptr);
}

Json sync_json(const SyncStatus& s) {
    const auto& d = s.dropped;
    return {
        {"max_offset_ms", s.max_offset_ms}, {"p99_offset_ms", s.p99_offset_ms},
        {"locked", s.locked}, {"exposure_verified", s.exposure_verified},
        {"sync_basis", to_string(s.sync_basis)}, {"expected_sets", s.expected_sets},
        {"sync_passed", s.sync_passed}, {"accepted_sets", s.accepted_sets},
        {"written_sets", s.written_sets}, {"dropped_sets", s.dropped_sets},
        {"dropped", {{"offset", d.offset}, {"missing", d.missing},
                     {"timeout", d.timeout}, {"overload", d.overload}}},
        {"sync_success_rate", s.sync_success_rate},
        {"min_prefetch_margin_ms", nullable(s.min_prefetch_margin_ms)},
        {"max_lateness_ms", s.max_lateness_ms},
        {"max_source_age_ms", nullable(s.max_source_age_ms)},
        {"last_valid_time", nullable(s.last_valid_time)}
    };
}
} // namespace

std::string status_json(const StatusSnapshot& s) {
    Json channels = Json::array();
    for (const auto& c : s.channel_status) {
        channels.push_back({{"id", c.id}, {"fps", c.fps}, {"queue_length", c.queue_length},
                            {"encoded_fps", c.encoded_fps}, {"written_fps", c.written_fps},
                            {"sync_basis", to_string(c.sync_basis)}, {"source_epoch", c.source_epoch}});
    }
    Json files = Json::array();
    for (const auto& f : s.saved_files) {
        if (f.path.find(".part") != std::string::npos) {
            throw std::invalid_argument("incomplete file in status");
        }
        files.push_back({{"path", f.path}, {"run_id", f.run_id}, {"segment_id", f.segment_id},
                         {"bytes", f.bytes}, {"channel", nullable(f.channel)}});
    }
    const auto& sensor = s.sensor_status;
    Json body = {
        {"schema_version", s.schema_version}, {"collector_id", s.collector_id},
        {"boot_seq", s.boot_seq}, {"run_id", s.run_id}, {"status_seq", s.status_seq},
        {"state", to_string(s.state)}, {"generated_at", s.generated_at},
        {"channel_status", std::move(channels)}, {"sync_status", sync_json(s.sync_status)},
        {"sensor_status", {{"temperature", nullable(sensor.temperature)},
                           {"humidity", nullable(sensor.humidity)},
                           {"acceleration", nullable(sensor.acceleration)},
                           {"age_ms", nullable(sensor.age_ms)}}},
        {"saved_files", std::move(files)}, {"total_files", s.total_files},
        {"incomplete_segments", s.incomplete_segments},
        {"last_command_id", nullable(s.last_command_id)},
        {"last_command_result", nullable(s.last_command_result)},
        {"last_error", nullable(s.last_error)}, {"http_failures", s.http_failures}
    };
    return body.dump();
}

std::optional<Command> parse_command(const std::string& payload) {
    const auto j = Json::parse(payload, nullptr, false);
    if (!j.is_object() || !j.contains("command") || !j.contains("command_id") ||
        !j.at("command_id").is_string() ||
        j.size() != 2U + j.contains("target_boot_seq") + j.contains("target_collector_id")) {
        return std::nullopt;
    }
    Command cmd;
    cmd.command_id = j.at("command_id").get<std::string>();
    if (cmd.command_id.empty()) return std::nullopt;
    if (j.at("command") == "stop") cmd.action = Action::Stop;
    else if (j.at("command") != "start") return std::nullopt;
    if (j.contains("target_boot_seq")) {
        const auto& target = j.at("target_boot_seq");
        if (!target.is_number_unsigned()) return std::nullopt;
        cmd.target_boot_seq = target.get<std::uint64_t>();
    }
    if (j.contains("target_collector_id")) {
        const auto& target = j.at("target_collector_id");
        if (!target.is_string()) return std::nullopt;
        cmd.target_collector_id = target.get<std::string>();
        if (cmd.target_collector_id->empty()) return std::nullopt;
    }
    return cmd;
}
} // namespace sv
