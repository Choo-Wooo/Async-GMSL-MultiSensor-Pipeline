#pragma once

#include "sv/config.hpp"
#include "sv/interfaces.hpp"

#include <fstream>
#include <random>

namespace sv {

class CsvSensorSource final : public ISensorSource {
public:
    explicit CsvSensorSource(const std::filesystem::path& path);
    ReadSensor read(std::uint64_t sample_id, std::int64_t target_ns) override;
    [[nodiscard]] std::size_t error_count() const noexcept { return errors_; }
    [[nodiscard]] const std::string& last_error() const noexcept { return last_error_; }
private:
    std::ifstream input_;
    std::size_t line_{}, errors_{}, columns_{};
    std::string last_error_;
    std::optional<std::int64_t> previous_ns_;
};

class SimulatedSensorSource final : public ISensorSource {
public:
    explicit SimulatedSensorSource(std::uint32_t seed = 42);
    ReadSensor read(std::uint64_t sample_id, std::int64_t target_ns) override;
private:
    std::mt19937 random_;
};

} // namespace sv
