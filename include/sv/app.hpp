#pragma once

#include "sv/session.hpp"

namespace sv {

[[nodiscard]] DropPolicy parse_drop_policy(const std::string& value);
[[nodiscard]] Config load_config(const std::filesystem::path& path);
[[nodiscard]] SessionResources make_resources(const Config& config);

} // namespace sv
