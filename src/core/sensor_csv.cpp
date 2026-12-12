#include "sv/sensor_sources.hpp"

#include <charconv>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace sv {
namespace {
template<class T>
bool number(std::string_view field, T& value) {
    const auto end = field.data() + field.size();
    const auto result = std::from_chars(field.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

std::string parse_sample(std::string_view row, SensorSample& sample, std::size_t& columns) {
    std::vector<std::string_view> cells;
    for (;;) {
        const auto comma = row.find(',');
        const auto cell = row.substr(0, comma);
        if (cell.empty()) return "empty_fields";
        cells.push_back(cell);
        if (comma == row.npos) break;
        if (cells.size() == 6) return "extra_column";
        row.remove_prefix(comma + 1);
    }
    if (columns && cells.size() != columns)
        return cells.size() < columns ? "missing_column" : "extra_column";
    const bool full = cells.size() == 6;
    if (!full && cells.size() != 4)
        return cells.size() < 4 ? "missing_column" : "extra_column";
    if (full) {
        if (!number(cells.front(), sample.sample_id)) return "invalid_sample_id";
        if (cells.back() != "0" && cells.back() != "1") return "invalid_valid_flag";
        sample.valid = cells.back() == "1";
    }
    const std::size_t first = full ? 1 : 0;
    if (!number(cells[first], sample.sample_ns) ||
        !number(cells[first + 1], sample.temperature_c) ||
        !number(cells[first + 2], sample.humidity_pct) ||
        !number(cells[first + 3], sample.acceleration_m_s2)) return "non_numeric";
    if (sample.sample_ns < 0) return "negative_timestamp";
    if (!std::isfinite(sample.temperature_c) || !std::isfinite(sample.humidity_pct) ||
        !std::isfinite(sample.acceleration_m_s2)) return "not_finite";
    if (sample.humidity_pct < 0 || sample.humidity_pct > 100) return "humidity_out_of_range";
    columns = cells.size();
    return {};
}
} // namespace

CsvSensorSource::CsvSensorSource(const std::filesystem::path& path) : input_(path) {
    if (!input_) throw std::runtime_error("Cannot open sensor CSV " + path.string());
}

ReadSensor CsvSensorSource::read(std::uint64_t sample_id, std::int64_t) {
    std::string line;
    while (std::getline(input_, line)) {
        ++line_;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line_ == 1) {
            if (line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0, 3);
            if (line == "sample_ns,temperature_c,humidity_pct,acceleration_m_s2") columns_ = 4;
            if (line == "sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid")
                columns_ = 6;
            if (columns_) continue;
        }
        SensorSample sample;
        sample.sample_id = sample_id;
        auto error = parse_sample(line, sample, columns_);
        if (error.empty() && previous_ns_ && sample.sample_ns < *previous_ns_)
            error = "timestamp_regression";
        if (error.empty()) {
            previous_ns_ = sample.sample_ns;
            return sample;
        }
        ++errors_;
        last_error_ = "sensor CSV line " + std::to_string(line_) + ": " + error;
        std::cerr << last_error_ << '\n';
    }
    if (input_.bad() || !input_.eof()) return SourceError{"Sensor CSV read failed"};
    return Eof{};
}
} // namespace sv
