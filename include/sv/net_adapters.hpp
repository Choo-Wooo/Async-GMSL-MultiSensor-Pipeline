#pragma once

#include "sv/config.hpp"
#include "sv/interfaces.hpp"

namespace sv {

class NetworkRuntime {
public:
    NetworkRuntime();
    ~NetworkRuntime();
    NetworkRuntime(const NetworkRuntime&) = delete;
    NetworkRuntime& operator=(const NetworkRuntime&) = delete;
};

[[nodiscard]] std::unique_ptr<IHttpClient> make_http_client(const NetworkConfig& config);
[[nodiscard]] std::unique_ptr<IMqttClient> make_mqtt_client(const NetworkConfig& config,
                                                            const std::string& collector_id);
[[nodiscard]] std::string status_json(const StatusSnapshot& status);
[[nodiscard]] std::optional<Command> parse_command(const std::string& payload);

} // namespace sv
