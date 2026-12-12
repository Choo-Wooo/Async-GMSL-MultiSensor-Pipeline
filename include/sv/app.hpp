#pragma once

#include "sv/session.hpp"

namespace sv {

[[nodiscard]] Config load_config(const std::filesystem::path& path);
[[nodiscard]] SessionResources make_resources(const Config& config);

} // namespace sv
