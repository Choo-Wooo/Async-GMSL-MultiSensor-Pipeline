#pragma once

// Self-contained helpers for the integration suite. Nothing here depends on
// tests/common so the unit and integration suites never contend for files.

#include "sv/config.hpp"
#include "sv/frame.hpp"
#include "sv/interfaces.hpp"
#include "sv/session.hpp"
#include "sv/status.hpp"
#include "sv/tick_schedule.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace sv_it {

namespace fs = std::filesystem;

// ------------------------------------------------------------------ temp dirs

// Unique directory under the system temp path, removed on destruction.
// Set SV_IT_KEEP_TMP=1 to keep the artifacts of a failing run.
class TempDir {
public:
    explicit TempDir(const std::string& tag) {
        std::random_device entropy;
        const fs::path base = fs::temp_directory_path();
        for (int attempt = 0; attempt < 64; ++attempt) {
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            fs::path candidate = base / ("sv_it_" + tag + "_" + std::to_string(stamp) + "_" +
                                         std::to_string(entropy()));
            std::error_code error;
            if (fs::create_directories(candidate, error) && !error) {
                path_ = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("cannot create a temporary directory for " + tag);
    }
    ~TempDir() {
        if (path_.empty() || std::getenv("SV_IT_KEEP_TMP") != nullptr) return;
        std::error_code error;
        fs::remove_all(path_, error);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    [[nodiscard]] const fs::path& path() const noexcept { return path_; }

private:
    fs::path path_;
};

// ------------------------------------------------------------------ file io

[[nodiscard]] inline std::string read_text(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path.string());
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

[[nodiscard]] inline std::vector<std::uint8_t> read_bytes(const fs::path& path) {
    const std::string text = read_text(path);
    std::vector<std::uint8_t> bytes;
    bytes.reserve(text.size());
    for (const char c : text) bytes.push_back(static_cast<std::uint8_t>(c));
    return bytes;
}

inline void write_text(const fs::path& path, const std::string& text) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) throw std::runtime_error("cannot create " + path.string());
    output << text;
    output.flush();
    if (!output) throw std::runtime_error("cannot write " + path.string());
}

[[nodiscard]] inline std::uint64_t fnv1a(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint64_t hash = 1469598103934665603ULL;
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

[[nodiscard]] inline std::uint64_t fnv1a(const std::vector<std::uint8_t>& bytes) noexcept {
    return fnv1a(bytes.data(), bytes.size());
}

[[nodiscard]] inline std::size_t i420_size(int width, int height) noexcept {
    return static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3U / 2U;
}

// floor(tick * den * 1e9 / num); exact for the tick ranges used by the suite.
[[nodiscard]] inline std::int64_t tick_target_ns(std::uint64_t tick, std::uint32_t num,
                                                 std::uint32_t den) noexcept {
    return static_cast<std::int64_t>(tick * den * 1'000'000'000ULL / num);
}

// ------------------------------------------------------------------ Annex-B

struct NalUnit {
    std::size_t start{};   // first byte of the start code
    std::size_t header{};  // NAL header byte
    std::size_t end{};     // exclusive, trailing zero bytes trimmed
    int type{-1};
};

[[nodiscard]] inline std::vector<NalUnit> parse_annexb(const std::uint8_t* data, std::size_t size) {
    std::vector<NalUnit> nals;
    std::size_t i = 0;
    while (i + 3 <= size) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            NalUnit nal;
            nal.start = (i > 0 && data[i - 1] == 0) ? i - 1 : i;
            nal.header = i + 3;
            nals.push_back(nal);
            i += 3;
        } else {
            ++i;
        }
    }
    for (std::size_t k = 0; k < nals.size(); ++k) {
        std::size_t end = k + 1 < nals.size() ? nals[k + 1].start : size;
        while (end > nals[k].header && data[end - 1] == 0) --end;
        nals[k].end = end;
        nals[k].type = nals[k].header < end ? (data[nals[k].header] & 0x1F) : -1;
    }
    return nals;
}

[[nodiscard]] inline std::vector<NalUnit> parse_annexb(const std::vector<std::uint8_t>& bytes) {
    return parse_annexb(bytes.data(), bytes.size());
}

[[nodiscard]] inline bool is_vcl(int type) noexcept { return type >= 1 && type <= 5; }

[[nodiscard]] inline bool contains_nal(const std::uint8_t* data, std::size_t size, int type) {
    const auto nals = parse_annexb(data, size);
    return std::any_of(nals.begin(), nals.end(), [type](const NalUnit& nal) { return nal.type == type; });
}

[[nodiscard]] inline bool contains_nal(const std::vector<std::uint8_t>& bytes, int type) {
    return contains_nal(bytes.data(), bytes.size(), type);
}

// Empty when the stream begins with a start code, SPS (7) and PPS (8) precede
// the first VCL NAL and that first VCL NAL is an IDR slice (5).
[[nodiscard]] inline std::string idr_prefix_error(const std::uint8_t* data, std::size_t size) {
    if (size < 4) return "stream shorter than a start code";
    const auto nals = parse_annexb(data, size);
    if (nals.empty() || nals.front().start != 0) return "stream does not begin with an Annex-B start code";
    bool sps = false;
    bool pps = false;
    for (const auto& nal : nals) {
        if (nal.type == 7) {
            sps = true;
        } else if (nal.type == 8) {
            if (!sps) return "PPS precedes SPS";
            pps = true;
        } else if (is_vcl(nal.type)) {
            if (nal.type != 5) {
                return "first VCL NAL has type " + std::to_string(nal.type) + " instead of IDR (5)";
            }
            if (!sps || !pps) return "SPS/PPS missing before the first IDR";
            return {};
        }
    }
    return "no VCL NAL unit";
}

[[nodiscard]] inline std::string idr_prefix_error(const std::vector<std::uint8_t>& bytes) {
    return idr_prefix_error(bytes.data(), bytes.size());
}

// ------------------------------------------------------------------ CSV

[[nodiscard]] inline std::vector<std::string> split_csv(const std::string& line) {
    std::vector<std::string> cells;
    std::string cell;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    cell.push_back('"');
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                cell.push_back(c);
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            cells.push_back(cell);
            cell.clear();
        } else {
            cell.push_back(c);
        }
    }
    cells.push_back(cell);
    return cells;
}

struct CsvTable {
    std::vector<std::string> header{};
    std::vector<std::vector<std::string>> rows{};
    bool has_cr{};
    bool ends_with_lf{};

    [[nodiscard]] std::optional<std::size_t> column(const std::string& name) const {
        const auto it = std::find(header.begin(), header.end(), name);
        if (it == header.end()) return std::nullopt;
        return static_cast<std::size_t>(it - header.begin());
    }
    [[nodiscard]] const std::string& cell(std::size_t row, const std::string& name) const {
        const auto index = column(name);
        if (!index) throw std::out_of_range("missing CSV column " + name);
        const auto& values = rows.at(row);
        if (*index >= values.size()) throw std::out_of_range("short CSV row for column " + name);
        return values[*index];
    }
};

[[nodiscard]] inline CsvTable parse_csv(const std::string& text) {
    CsvTable table;
    table.has_cr = text.find('\r') != std::string::npos;
    table.ends_with_lf = !text.empty() && text.back() == '\n';
    std::size_t position = 0;
    bool first = true;
    while (position < text.size()) {
        std::size_t eol = text.find('\n', position);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(position, eol - position);
        position = eol + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (first) {
            table.header = split_csv(line);
            first = false;
        } else {
            table.rows.push_back(split_csv(line));
        }
    }
    return table;
}

[[nodiscard]] inline CsvTable read_csv(const fs::path& path) { return parse_csv(read_text(path)); }

[[nodiscard]] inline std::int64_t to_i64(const std::string& text) {
    std::size_t used = 0;
    const long long value = std::stoll(text, &used, 10);
    if (used != text.size()) throw std::invalid_argument("not an integer: '" + text + "'");
    return static_cast<std::int64_t>(value);
}

[[nodiscard]] inline std::uint64_t to_u64(const std::string& text) {
    if (text.empty() || text.front() == '-' || text.front() == '+') {
        throw std::invalid_argument("not an unsigned integer: '" + text + "'");
    }
    std::size_t used = 0;
    const unsigned long long value = std::stoull(text, &used, 10);
    if (used != text.size()) throw std::invalid_argument("not an unsigned integer: '" + text + "'");
    return static_cast<std::uint64_t>(value);
}

[[nodiscard]] inline std::optional<std::int64_t> to_opt_i64(const std::string& text) {
    if (text.empty()) return std::nullopt;
    return to_i64(text);
}

// ------------------------------------------------------------------ barcode

inline constexpr std::uint8_t kBarcodePreamble = 0xB2;
inline constexpr std::uint8_t kBarcodeWhite = 235;
inline constexpr std::uint8_t kBarcodeBlack = 16;
inline constexpr int kBarcodeBits = 64;

// CRC-8 polynomial 0x07, init 0, no reflection, no final XOR (CRC-8/SMBUS).
[[nodiscard]] inline std::uint8_t crc8_07(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint8_t crc = 0;
    for (std::size_t i = 0; i < size; ++i) {
        crc = static_cast<std::uint8_t>(crc ^ data[i]);
        for (int bit = 0; bit < 8; ++bit) {
            const unsigned shifted = static_cast<unsigned>(crc) << 1U;
            crc = (crc & 0x80U) != 0 ? static_cast<std::uint8_t>(shifted ^ 0x07U)
                                     : static_cast<std::uint8_t>(shifted);
        }
    }
    return crc;
}

struct BarcodePayload {
    std::uint8_t channel{};
    std::uint32_t seq{};
    std::uint8_t epoch{};
};

[[nodiscard]] inline bool operator==(const BarcodePayload& a, const BarcodePayload& b) noexcept {
    return a.channel == b.channel && a.seq == b.seq && a.epoch == b.epoch;
}
[[nodiscard]] inline bool operator!=(const BarcodePayload& a, const BarcodePayload& b) noexcept {
    return !(a == b);
}
inline std::ostream& operator<<(std::ostream& out, const BarcodePayload& payload) {
    return out << "{channel=" << static_cast<unsigned>(payload.channel) << ", seq=" << payload.seq
               << ", epoch=" << static_cast<unsigned>(payload.epoch) << "}";
}

// Expected payload for frame metadata: channel u8, source_seq u32, epoch u8.
[[nodiscard]] inline BarcodePayload payload_for(std::size_t channel, std::uint64_t source_seq,
                                                std::uint64_t source_epoch) noexcept {
    return BarcodePayload{static_cast<std::uint8_t>(channel & 0xFFU),
                          static_cast<std::uint32_t>(source_seq & 0xFFFFFFFFULL),
                          static_cast<std::uint8_t>(source_epoch & 0xFFU)};
}

// Preamble, channel, seq (big endian), epoch, CRC over the six payload bytes.
[[nodiscard]] inline std::array<std::uint8_t, 8> barcode_bytes(const BarcodePayload& payload) noexcept {
    std::array<std::uint8_t, 8> bytes{};
    bytes[0] = kBarcodePreamble;
    bytes[1] = payload.channel;
    bytes[2] = static_cast<std::uint8_t>((payload.seq >> 24) & 0xFFU);
    bytes[3] = static_cast<std::uint8_t>((payload.seq >> 16) & 0xFFU);
    bytes[4] = static_cast<std::uint8_t>((payload.seq >> 8) & 0xFFU);
    bytes[5] = static_cast<std::uint8_t>(payload.seq & 0xFFU);
    bytes[6] = payload.epoch;
    bytes[7] = crc8_07(bytes.data() + 1, 6);
    return bytes;
}

[[nodiscard]] inline bool barcode_bit(const std::array<std::uint8_t, 8>& bytes, int index) noexcept {
    const std::uint8_t byte = bytes[static_cast<std::size_t>(index / 8)];
    return ((byte >> (7 - index % 8)) & 1) != 0;
}

struct BarcodeLayout {
    int cell{};
    int columns{};
    int rows{};
};

// Cell 32 for width >= 1280, otherwise 16; row-major wrap at floor(width / cell).
[[nodiscard]] inline std::optional<BarcodeLayout> barcode_layout(int width, int height) noexcept {
    const int cell = width >= 1280 ? 32 : 16;
    const int columns = width / cell;
    if (columns <= 0) return std::nullopt;
    const int rows = (kBarcodeBits + columns - 1) / columns;
    if (rows * cell > height) return std::nullopt;
    return BarcodeLayout{cell, columns, rows};
}

[[nodiscard]] inline std::size_t luma_index(std::size_t stride, int x, int y) noexcept {
    return static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x);
}

// Pixels inside the 64 cells that differ from the exact contract value (16 or 235).
[[nodiscard]] inline std::size_t barcode_pixel_mismatches(const std::uint8_t* luma, std::size_t stride,
                                                          const BarcodeLayout& layout,
                                                          const BarcodePayload& payload) {
    const auto bytes = barcode_bytes(payload);
    std::size_t mismatches = 0;
    for (int index = 0; index < kBarcodeBits; ++index) {
        const int x0 = (index % layout.columns) * layout.cell;
        const int y0 = (index / layout.columns) * layout.cell;
        const std::uint8_t expected = barcode_bit(bytes, index) ? kBarcodeWhite : kBarcodeBlack;
        for (int dy = 0; dy < layout.cell; ++dy) {
            for (int dx = 0; dx < layout.cell; ++dx) {
                if (luma[luma_index(stride, x0 + dx, y0 + dy)] != expected) ++mismatches;
            }
        }
    }
    return mismatches;
}

// Paints one cell with a uniform value; used to inject corruption.
inline void paint_barcode_cell(std::uint8_t* luma, std::size_t stride, const BarcodeLayout& layout,
                               int index, std::uint8_t value) {
    const int x0 = (index % layout.columns) * layout.cell;
    const int y0 = (index / layout.columns) * layout.cell;
    for (int dy = 0; dy < layout.cell; ++dy) {
        std::uint8_t* row = luma + luma_index(stride, x0, y0 + dy);
        std::fill(row, row + layout.cell, value);
    }
}

enum class BarcodeStatus { Ok, TooSmall, Ambiguous, BadPreamble, CrcError };

inline const char* to_string(BarcodeStatus status) noexcept {
    switch (status) {
    case BarcodeStatus::Ok: return "ok";
    case BarcodeStatus::TooSmall: return "too_small";
    case BarcodeStatus::Ambiguous: return "ambiguous";
    case BarcodeStatus::BadPreamble: return "bad_preamble";
    case BarcodeStatus::CrcError: return "crc_error";
    }
    return "unknown";
}

struct BarcodeDecode {
    BarcodeStatus status{BarcodeStatus::TooSmall};
    BarcodePayload payload{};
};

// Averages the central half of every cell and thresholds at 128, like
// tools/barcode_codec.py; [96, 160] is ambiguous.
[[nodiscard]] inline BarcodeDecode decode_barcode(const std::uint8_t* luma, std::size_t stride, int width,
                                                  int height) {
    BarcodeDecode result;
    const auto layout = barcode_layout(width, height);
    if (!layout) return result;
    std::array<std::uint8_t, 8> bytes{};
    const int margin = layout->cell / 4;
    for (int index = 0; index < kBarcodeBits; ++index) {
        const int x0 = (index % layout->columns) * layout->cell;
        const int y0 = (index / layout->columns) * layout->cell;
        std::uint64_t sum = 0;
        std::uint64_t count = 0;
        for (int y = y0 + margin; y < y0 + layout->cell - margin; ++y) {
            for (int x = x0 + margin; x < x0 + layout->cell - margin; ++x) {
                sum += luma[luma_index(stride, x, y)];
                ++count;
            }
        }
        const std::uint64_t mean = sum / count;
        if (mean >= 96 && mean <= 160) {
            result.status = BarcodeStatus::Ambiguous;
            return result;
        }
        if (mean >= 128) {
            auto& byte = bytes[static_cast<std::size_t>(index / 8)];
            byte = static_cast<std::uint8_t>(byte | (0x80U >> (index % 8)));
        }
    }
    if (bytes[0] != kBarcodePreamble) {
        result.status = BarcodeStatus::BadPreamble;
        return result;
    }
    result.payload.channel = bytes[1];
    result.payload.seq = (static_cast<std::uint32_t>(bytes[2]) << 24) |
                         (static_cast<std::uint32_t>(bytes[3]) << 16) |
                         (static_cast<std::uint32_t>(bytes[4]) << 8) | static_cast<std::uint32_t>(bytes[5]);
    result.payload.epoch = bytes[6];
    result.status = crc8_07(bytes.data() + 1, 6) == bytes[7] ? BarcodeStatus::Ok : BarcodeStatus::CrcError;
    return result;
}

// Deterministic I420 test picture: textured luma, neutral chroma.
inline void fill_test_pattern(std::uint8_t* data, std::size_t size, int width, int height,
                              std::uint64_t seed) noexcept {
    const std::size_t luma = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const std::size_t w = static_cast<std::size_t>(width);
    for (std::size_t i = 0; i < luma && i < size; ++i) {
        const std::size_t x = i % w;
        const std::size_t y = i / w;
        data[i] = static_cast<std::uint8_t>(40 + (x * 3 + y * 5 + seed * 11) % 150);
    }
    for (std::size_t i = luma; i < size; ++i) data[i] = 128;
}

// ------------------------------------------------------------------ fake encoder

struct EncodeLogEntry {
    std::size_t channel{};
    std::uint64_t set_id{}, segment_id{}, source_seq{}, source_epoch{};
    bool keyframe{};
    bool had_lease{};
    BarcodeStatus barcode{BarcodeStatus::TooSmall};
    BarcodePayload decoded{};
};

// Thread-safe log shared by all fake encoders of one session.
class EncodeRecorder {
public:
    void add(const EncodeLogEntry& entry) {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.push_back(entry);
    }
    [[nodiscard]] std::vector<EncodeLogEntry> entries() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return entries_;
    }
    [[nodiscard]] std::vector<EncodeLogEntry> channel(std::size_t channel_index) const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<EncodeLogEntry> selected;
        for (const auto& entry : entries_) {
            if (entry.channel == channel_index) selected.push_back(entry);
        }
        return selected;
    }

private:
    mutable std::mutex mutex_;
    std::vector<EncodeLogEntry> entries_;
};

inline void append_nal(std::vector<std::uint8_t>& out, std::uint8_t header, const std::string& text) {
    static constexpr std::array<std::uint8_t, 4> start_code{0, 0, 0, 1};
    out.insert(out.end(), start_code.begin(), start_code.end());
    out.push_back(header);
    for (const char c : text) out.push_back(static_cast<std::uint8_t>(c));
}

// Parses "k=v;k=v" from the first VCL NAL written by FakeAnnexBEncoder.
[[nodiscard]] inline std::optional<std::map<std::string, std::string>> fake_vcl_fields(
    const std::uint8_t* data, std::size_t size) {
    for (const auto& nal : parse_annexb(data, size)) {
        if (!is_vcl(nal.type)) continue;
        std::string text;
        for (std::size_t i = nal.header + 1; i < nal.end; ++i) text.push_back(static_cast<char>(data[i]));
        std::map<std::string, std::string> fields;
        std::size_t position = 0;
        while (position <= text.size()) {
            std::size_t end = text.find(';', position);
            if (end == std::string::npos) end = text.size();
            const std::string item = text.substr(position, end - position);
            const std::size_t equals = item.find('=');
            if (equals != std::string::npos) fields[item.substr(0, equals)] = item.substr(equals + 1);
            position = end + 1;
        }
        return fields;
    }
    return std::nullopt;
}

[[nodiscard]] inline std::string barcode_field(const BarcodePayload& payload) {
    return "ok:" + std::to_string(payload.channel) + ":" + std::to_string(payload.seq) + ":" +
           std::to_string(payload.epoch);
}

// Behaves like the contract encoder without x264: forces an IDR (with SPS/PPS)
// whenever the segment of the actually submitted job differs from the previous
// one, decodes the pixel barcode of every input frame and emits ASCII-only
// NAL payloads (no emulation-prevention hazards) that name the set id.
class FakeAnnexBEncoder final : public sv::IEncoder {
public:
    FakeAnnexBEncoder(sv::VideoConfig video, std::shared_ptr<EncodeRecorder> recorder)
        : video_(video), recorder_(std::move(recorder)) {}

    std::vector<sv::AccessUnit> encode(sv::EncodeJob job) override {
        const sv::FrameInfo& info = job.frame.info;
        EncodeLogEntry entry;
        entry.channel = info.channel;
        entry.set_id = info.set_id;
        entry.segment_id = job.segment_id;
        entry.source_seq = info.source_seq;
        entry.source_epoch = info.source_epoch;
        entry.keyframe = !last_segment_ || *last_segment_ != job.segment_id;
        last_segment_ = job.segment_id;
        if (job.frame.lease) {
            entry.had_lease = true;
            const std::size_t luma =
                static_cast<std::size_t>(video_.width) * static_cast<std::size_t>(video_.height);
            if (job.frame.lease->size() >= luma) {
                const BarcodeDecode decoded = decode_barcode(
                    job.frame.lease->data(), static_cast<std::size_t>(video_.width), video_.width, video_.height);
                entry.barcode = decoded.status;
                entry.decoded = decoded.payload;
            }
        }
        std::string barcode = entry.barcode == BarcodeStatus::Ok ? barcode_field(entry.decoded)
                                                                   : std::string(to_string(entry.barcode));
        const std::string text = "set=" + std::to_string(info.set_id) + ";ch=" + std::to_string(info.channel) +
                                 ";seq=" + std::to_string(info.source_seq) +
                                 ";ep=" + std::to_string(info.source_epoch) +
                                 ";seg=" + std::to_string(job.segment_id) + ";bc=" + barcode;
        sv::AccessUnit unit;
        unit.info = info;
        unit.segment_id = job.segment_id;
        unit.output_pts = static_cast<std::int64_t>(info.set_id);
        unit.keyframe = entry.keyframe;
        if (entry.keyframe) {
            append_nal(unit.bytes, 0x67, "sps");
            append_nal(unit.bytes, 0x68, "pps");
        }
        append_nal(unit.bytes, static_cast<std::uint8_t>(entry.keyframe ? 0x65 : 0x41), text);
        if (recorder_) recorder_->add(entry);
        std::vector<sv::AccessUnit> out;
        out.push_back(std::move(unit));
        return out;
    }
    std::vector<sv::AccessUnit> flush() override { return {}; }

private:
    sv::VideoConfig video_;
    std::shared_ptr<EncodeRecorder> recorder_;
    std::optional<std::uint64_t> last_segment_{};
};

// ------------------------------------------------------------------ sessions

// Starts the session and waits for it to finish by itself (tick limit or EOF).
// On timeout the session is stopped and joined and false is returned. join()
// rethrows stage failures, which the caller should check with ASSERT_NO_THROW.
[[nodiscard]] inline bool run_until_finished(sv::Session& session, std::chrono::milliseconds timeout) {
    session.start();
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!session.finished()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            session.request_stop();
            session.join();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    session.join();
    return true;
}

// ------------------------------------------------------------------ output inspection

struct SegmentDir {
    std::uint64_t id{};
    fs::path path{};
};

// "segment_" followed by at least three digits and nothing else.
[[nodiscard]] inline std::optional<std::uint64_t> committed_segment_id(const std::string& name) {
    const std::string prefix = "segment_";
    if (name.size() < prefix.size() + 3 || name.compare(0, prefix.size(), prefix) != 0) return std::nullopt;
    const std::string digits = name.substr(prefix.size());
    if (!std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    return to_u64(digits);
}

[[nodiscard]] inline std::vector<SegmentDir> committed_segments(const fs::path& run_dir) {
    std::vector<SegmentDir> segments;
    for (const auto& entry : fs::directory_iterator(run_dir)) {
        if (!entry.is_directory()) continue;
        if (const auto id = committed_segment_id(entry.path().filename().string())) {
            segments.push_back(SegmentDir{*id, entry.path()});
        }
    }
    std::sort(segments.begin(), segments.end(),
              [](const SegmentDir& a, const SegmentDir& b) { return a.id < b.id; });
    return segments;
}

[[nodiscard]] inline std::vector<fs::path> part_paths(const fs::path& root) {
    std::vector<fs::path> parts;
    if (!fs::exists(root)) return parts;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.path().filename().string().find(".part") != std::string::npos) parts.push_back(entry.path());
    }
    return parts;
}

// Minimal scalar lookup for the manifest without a JSON library (core-only
// builds). Returns every value of "key": strings unquoted, other tokens raw.
[[nodiscard]] inline std::vector<std::string> json_scalars(const std::string& json, const std::string& key) {
    const auto is_space = [](char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; };
    std::vector<std::string> values;
    const std::string needle = "\"" + key + "\"";
    std::size_t position = 0;
    while ((position = json.find(needle, position)) != std::string::npos) {
        std::size_t i = position + needle.size();
        while (i < json.size() && is_space(json[i])) ++i;
        if (i >= json.size() || json[i] != ':') {
            position = i;
            continue;
        }
        ++i;
        while (i < json.size() && is_space(json[i])) ++i;
        if (i < json.size() && json[i] == '"') {
            std::string value;
            ++i;
            while (i < json.size() && json[i] != '"') {
                if (json[i] == '\\' && i + 1 < json.size()) ++i;
                value.push_back(json[i]);
                ++i;
            }
            values.push_back(value);
        } else {
            std::size_t j = i;
            while (j < json.size() && json[j] != ',' && json[j] != '}' && json[j] != ']' && !is_space(json[j])) {
                ++j;
            }
            values.push_back(json.substr(i, j - i));
        }
        position = i;
    }
    return values;
}

inline void expect_json_scalar(const std::string& json, const std::string& key, const std::string& expected) {
    const auto values = json_scalars(json, key);
    ASSERT_EQ(values.size(), 1U) << "manifest key \"" << key << "\" must occur exactly once";
    EXPECT_EQ(values.front(), expected) << "manifest key \"" << key << "\"";
}

struct SetRow {
    std::uint64_t set_id{};
    std::int64_t target_ns{};
    std::uint64_t missing_mask{};
    std::optional<std::int64_t> offset_ns{};
    bool accepted{};
    std::string drop_reason{};
};

struct FrameRow {
    std::size_t channel{};
    std::uint64_t set_id{}, source_epoch{}, source_seq{};
    std::int64_t output_pts{};
    bool keyframe{};
    std::uint64_t byte_offset{}, byte_size{};
    std::string timebase{};
};

struct SensorRow {
    std::uint64_t sample_id{};
    std::int64_t sample_ns{};
    bool valid{};
};

struct SegmentReport {
    std::uint64_t id{};
    fs::path dir{};
    std::string manifest{};
    std::vector<SetRow> sets{};
    std::vector<std::vector<FrameRow>> frames{};  // indexed by channel
    std::vector<SensorRow> sensors{};
    bool video_empty{};

    [[nodiscard]] std::vector<std::uint64_t> accepted_ids() const {
        std::vector<std::uint64_t> ids;
        for (const auto& row : sets) {
            if (row.accepted) ids.push_back(row.set_id);
        }
        return ids;
    }
};

struct RunReport {
    std::vector<SegmentReport> segments{};

    [[nodiscard]] std::vector<SetRow> all_sets() const {
        std::vector<SetRow> rows;
        for (const auto& segment : segments) rows.insert(rows.end(), segment.sets.begin(), segment.sets.end());
        return rows;
    }
    [[nodiscard]] std::vector<std::uint64_t> accepted_ids() const {
        std::vector<std::uint64_t> ids;
        for (const auto& segment : segments) {
            const auto part = segment.accepted_ids();
            ids.insert(ids.end(), part.begin(), part.end());
        }
        return ids;
    }
    [[nodiscard]] std::size_t count_reason(const std::string& reason) const {
        std::size_t count = 0;
        for (const auto& segment : segments) {
            for (const auto& row : segment.sets) {
                if (!row.accepted && row.drop_reason == reason) ++count;
            }
        }
        return count;
    }
};

struct InspectOptions {
    std::size_t channels{3};
    std::int64_t segment_ns{2'000'000'000};
    std::uint32_t fps_num{25}, fps_den{1};
    std::string video_ext{".h264"};
    bool fake_payload{false};  // access units come from FakeAnnexBEncoder
};

[[nodiscard]] inline std::vector<std::string> expected_sets_header(std::size_t channels) {
    std::vector<std::string> header{"set_id", "target_ns"};
    for (std::size_t ch = 0; ch < channels; ++ch) {
        const std::string prefix = "ch" + std::to_string(ch) + "_";
        header.push_back(prefix + "arrival_ns");
        header.push_back(prefix + "ready_ns");
        header.push_back(prefix + "publish_ns");
        header.push_back(prefix + "age_us");
    }
    for (const char* name : {"missing_mask", "offset_ns", "lateness_ns", "verdict", "drop_reason"}) {
        header.emplace_back(name);
    }
    return header;
}

[[nodiscard]] inline std::vector<std::string> expected_frames_header() {
    return {"channel", "set_id", "source_epoch", "source_seq", "source_pts", "timebase",
            "publish_ns", "output_pts", "flags", "byte_offset", "byte_size"};
}

[[nodiscard]] inline std::vector<std::string> expected_sensors_header() {
    return {"sample_id", "sample_ns", "temperature_c", "humidity_pct", "acceleration_m_s2", "valid"};
}

[[nodiscard]] inline bool is_ratio(const std::string& text) {
    const std::size_t slash = text.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= text.size()) return false;
    const auto digits = [](const std::string& part) {
        return !part.empty() && std::all_of(part.begin(), part.end(), [](char c) { return c >= '0' && c <= '9'; });
    };
    return digits(text.substr(0, slash)) && digits(text.substr(slash + 1));
}

inline void inspect_sets(const fs::path& path, const SegmentDir& segment, const InspectOptions& options,
                         SegmentReport& report) {
    const CsvTable sets = read_csv(path);
    EXPECT_FALSE(sets.has_cr) << "sets.csv must use LF line endings";
    EXPECT_TRUE(sets.rows.empty() || sets.ends_with_lf) << "sets.csv must end with LF";
    ASSERT_EQ(sets.header, expected_sets_header(options.channels));
    for (std::size_t i = 0; i < sets.rows.size(); ++i) {
        SCOPED_TRACE("sets.csv row " + std::to_string(i));
        ASSERT_EQ(sets.rows[i].size(), sets.header.size());
        SetRow row;
        row.set_id = to_u64(sets.cell(i, "set_id"));
        row.target_ns = to_i64(sets.cell(i, "target_ns"));
        row.missing_mask = to_u64(sets.cell(i, "missing_mask"));
        row.offset_ns = to_opt_i64(sets.cell(i, "offset_ns"));
        const std::string& verdict = sets.cell(i, "verdict");
        row.drop_reason = sets.cell(i, "drop_reason");
        row.accepted = verdict == "accepted";
        EXPECT_EQ(row.target_ns, tick_target_ns(row.set_id, options.fps_num, options.fps_den));
        EXPECT_GE(row.target_ns, 0);
        EXPECT_EQ(static_cast<std::uint64_t>(row.target_ns / options.segment_ns), segment.id)
            << "set " << row.set_id << " is stored in the wrong segment";
        if (row.accepted) {
            EXPECT_TRUE(row.drop_reason.empty());
            EXPECT_EQ(row.missing_mask, 0U);
            EXPECT_TRUE(row.offset_ns.has_value()) << "accepted set without offset_ns";
            if (row.offset_ns) {
                EXPECT_GE(*row.offset_ns, 0);
                EXPECT_LE(*row.offset_ns, 2'000'000) << "accepted set beyond the 2 ms budget";
            }
        } else {
            EXPECT_EQ(verdict, "dropped");
            EXPECT_TRUE(row.drop_reason == "timeout" || row.drop_reason == "missing" ||
                        row.drop_reason == "offset" || row.drop_reason == "overload")
                << "unexpected drop_reason '" << row.drop_reason << "'";
            if (row.drop_reason == "missing") {
                EXPECT_NE(row.missing_mask, 0U);
            }
        }
        if (!report.sets.empty()) {
            EXPECT_GT(row.set_id, report.sets.back().set_id) << "set ids must increase";
        }
        report.sets.push_back(row);
    }
}

inline void inspect_frames(const fs::path& path, const InspectOptions& options, SegmentReport& report) {
    const CsvTable frames = read_csv(path);
    EXPECT_FALSE(frames.has_cr) << "frames.csv must use LF line endings";
    ASSERT_EQ(frames.header, expected_frames_header());
    report.frames.assign(options.channels, {});
    for (std::size_t i = 0; i < frames.rows.size(); ++i) {
        SCOPED_TRACE("frames.csv row " + std::to_string(i));
        ASSERT_EQ(frames.rows[i].size(), frames.header.size());
        FrameRow row;
        row.channel = static_cast<std::size_t>(to_u64(frames.cell(i, "channel")));
        ASSERT_LT(row.channel, options.channels);
        row.set_id = to_u64(frames.cell(i, "set_id"));
        row.source_epoch = to_u64(frames.cell(i, "source_epoch"));
        row.source_seq = to_u64(frames.cell(i, "source_seq"));
        row.output_pts = to_i64(frames.cell(i, "output_pts"));
        const std::string& flags = frames.cell(i, "flags");
        EXPECT_TRUE(flags.empty() || flags == "keyframe") << "flags='" << flags << "'";
        row.keyframe = flags == "keyframe";
        row.byte_offset = to_u64(frames.cell(i, "byte_offset"));
        row.byte_size = to_u64(frames.cell(i, "byte_size"));
        row.timebase = frames.cell(i, "timebase");
        EXPECT_TRUE(is_ratio(row.timebase)) << "timebase '" << row.timebase << "' is not a ratio";
        EXPECT_EQ(row.output_pts, static_cast<std::int64_t>(row.set_id)) << "output PTS must equal the tick";
        report.frames[row.channel].push_back(row);
    }
}

inline void inspect_channel_file(const fs::path& file, std::size_t channel, const InspectOptions& options,
                                 const SegmentReport& report) {
    SCOPED_TRACE(file.string());
    const auto& rows = report.frames[channel];
    if (report.video_empty) {
        EXPECT_FALSE(fs::exists(file)) << "channel files must be omitted for empty video";
        EXPECT_TRUE(rows.empty());
        return;
    }
    ASSERT_TRUE(fs::is_regular_file(file));
    const auto bytes = read_bytes(file);
    std::uint64_t expected_offset = 0;
    for (const auto& row : rows) {
        EXPECT_EQ(row.byte_offset, expected_offset) << "byte ranges must be contiguous (set " << row.set_id << ")";
        EXPECT_GT(row.byte_size, 0U);
        expected_offset = row.byte_offset + row.byte_size;
    }
    EXPECT_EQ(expected_offset, static_cast<std::uint64_t>(bytes.size())) << "byte ranges must cover the file";
    if (options.video_ext != ".h264") return;
    EXPECT_EQ(idr_prefix_error(bytes), "");
    ASSERT_FALSE(rows.empty());
    EXPECT_TRUE(rows.front().keyframe) << "first frame of a segment must be a keyframe";
    for (const auto& row : rows) {
        if (row.byte_offset + row.byte_size > bytes.size()) {
            ADD_FAILURE() << "range of set " << row.set_id << " exceeds the file";
            continue;
        }
        const std::uint8_t* unit = bytes.data() + row.byte_offset;
        const std::size_t size = static_cast<std::size_t>(row.byte_size);
        const auto nals = parse_annexb(unit, size);
        ASSERT_FALSE(nals.empty()) << "set " << row.set_id;
        EXPECT_EQ(nals.front().start, std::size_t{0}) << "range of set " << row.set_id << " must start on a start code";
        EXPECT_EQ(row.keyframe, contains_nal(unit, size, 5)) << "keyframe flag vs IDR slice, set " << row.set_id;
        if (!options.fake_payload) continue;
        const auto fields = fake_vcl_fields(unit, size);
        ASSERT_TRUE(fields.has_value()) << "set " << row.set_id;
        const auto field = [&fields](const char* key) {
            const auto it = fields->find(key);
            return it == fields->end() ? std::string("<absent>") : it->second;
        };
        EXPECT_EQ(field("set"), std::to_string(row.set_id)) << "frames.csv row points at another access unit";
        EXPECT_EQ(field("ch"), std::to_string(channel));
        EXPECT_EQ(field("seq"), std::to_string(row.source_seq));
        EXPECT_EQ(field("ep"), std::to_string(row.source_epoch));
        EXPECT_EQ(field("seg"), std::to_string(report.id));
        EXPECT_EQ(field("bc"), barcode_field(payload_for(channel, row.source_seq, row.source_epoch)))
            << "pixel barcode disagrees with frames.csv metadata for set " << row.set_id;
    }
}

inline void inspect_sensors(const fs::path& path, const SegmentDir& segment, const InspectOptions& options,
                            SegmentReport& report) {
    const CsvTable sensors = read_csv(path);
    EXPECT_FALSE(sensors.has_cr) << "sensors.csv must use LF line endings";
    ASSERT_EQ(sensors.header, expected_sensors_header());
    for (std::size_t i = 0; i < sensors.rows.size(); ++i) {
        SCOPED_TRACE("sensors.csv row " + std::to_string(i));
        ASSERT_EQ(sensors.rows[i].size(), sensors.header.size());
        SensorRow row;
        row.sample_id = to_u64(sensors.cell(i, "sample_id"));
        row.sample_ns = to_i64(sensors.cell(i, "sample_ns"));
        const std::string& valid = sensors.cell(i, "valid");
        EXPECT_TRUE(valid == "1" || valid == "0") << "valid='" << valid << "'";
        row.valid = valid == "1";
        EXPECT_GE(row.sample_ns, 0) << "negative relative samples must be excluded";
        EXPECT_EQ(static_cast<std::uint64_t>(row.sample_ns / options.segment_ns), segment.id)
            << "sample " << row.sample_ns << " outside [kD,(k+1)D)";
        if (!report.sensors.empty()) {
            EXPECT_GT(row.sample_id, report.sensors.back().sample_id);
            EXPECT_GE(row.sample_ns, report.sensors.back().sample_ns);
        }
        report.sensors.push_back(row);
    }
}

inline void inspect_manifest(const fs::path& path, const SegmentDir& segment, const InspectOptions& options,
                             SegmentReport& report) {
    report.manifest = read_text(path);
    const std::string& manifest = report.manifest;
    const auto accepted = report.accepted_ids();
    expect_json_scalar(manifest, "schema_version", "1");
    expect_json_scalar(manifest, "complete", "true");
    expect_json_scalar(manifest, "segment_id", std::to_string(segment.id));
    expect_json_scalar(manifest, "channels", std::to_string(options.channels));
    expect_json_scalar(manifest, "video_empty", accepted.empty() ? "true" : "false");
    expect_json_scalar(manifest, "expected_sets", std::to_string(report.sets.size()));
    expect_json_scalar(manifest, "accepted_sets", std::to_string(accepted.size()));
    expect_json_scalar(manifest, "written_sets", std::to_string(accepted.size()));
    expect_json_scalar(manifest, "dropped_sets", std::to_string(report.sets.size() - accepted.size()));
    expect_json_scalar(manifest, "sensor_samples", std::to_string(report.sensors.size()));
    expect_json_scalar(manifest, "num", std::to_string(options.fps_num));
    expect_json_scalar(manifest, "den", std::to_string(options.fps_den));
    expect_json_scalar(manifest, "start_ns", std::to_string(static_cast<std::int64_t>(segment.id) * options.segment_ns));
    const auto end_values = json_scalars(manifest, "end_ns");
    if (end_values.size() == 1) {
        const std::int64_t start = static_cast<std::int64_t>(segment.id) * options.segment_ns;
        const std::int64_t end = to_i64(end_values.front());
        EXPECT_GT(end, start);
        EXPECT_LE(end, start + options.segment_ns);
    } else {
        ADD_FAILURE() << "manifest segment_range.end_ns missing";
    }
    const auto run_ids = json_scalars(manifest, "run_id");
    EXPECT_EQ(run_ids.size(), 1U);
    const auto t0 = json_scalars(manifest, "T0_utc");
    ASSERT_EQ(t0.size(), 1U) << "manifest T0_utc missing";
    EXPECT_TRUE(!t0.front().empty() && t0.front().back() == 'Z') << "T0_utc must be RFC 3339 UTC: " << t0.front();
    EXPECT_EQ(json_scalars(manifest, "width").size(), 1U);
    EXPECT_EQ(json_scalars(manifest, "height").size(), 1U);

    // files: relative basenames with exact sizes, manifest excluded, nothing unlisted.
    const auto paths = json_scalars(manifest, "path");
    const auto sizes = json_scalars(manifest, "bytes");
    const auto counts = json_scalars(manifest, "count");
    ASSERT_EQ(paths.size(), sizes.size());
    EXPECT_EQ(paths.size(), counts.size());
    for (std::size_t i = 0; i < paths.size(); ++i) {
        EXPECT_NE(paths[i], "manifest.json") << "manifest must not list itself";
        EXPECT_EQ(paths[i].find('/'), std::string::npos) << "files[].path must be a basename";
        const fs::path file = segment.path / paths[i];
        ASSERT_TRUE(fs::is_regular_file(file)) << "listed file missing: " << file;
        EXPECT_EQ(static_cast<std::uint64_t>(fs::file_size(file)), to_u64(sizes[i])) << paths[i];
    }
    for (const auto& entry : fs::directory_iterator(segment.path)) {
        const std::string name = entry.path().filename().string();
        if (name == "manifest.json") continue;
        EXPECT_NE(std::find(paths.begin(), paths.end(), name), paths.end()) << "unlisted file " << name;
    }
}

inline void inspect_segment(const SegmentDir& segment, const InspectOptions& options, SegmentReport& report) {
    SCOPED_TRACE("segment " + segment.path.string());
    report.id = segment.id;
    report.dir = segment.path;
    for (const char* name : {"manifest.json", "sets.csv", "frames.csv", "sensors.csv"}) {
        ASSERT_TRUE(fs::is_regular_file(segment.path / name)) << name << " missing";
    }
    ASSERT_NO_FATAL_FAILURE(inspect_sets(segment.path / "sets.csv", segment, options, report));
    ASSERT_NO_FATAL_FAILURE(inspect_frames(segment.path / "frames.csv", options, report));
    ASSERT_NO_FATAL_FAILURE(inspect_sensors(segment.path / "sensors.csv", segment, options, report));
    const auto accepted = report.accepted_ids();
    report.video_empty = accepted.empty();
    for (std::size_t ch = 0; ch < options.channels; ++ch) {
        std::vector<std::uint64_t> ids;
        for (const auto& row : report.frames[ch]) ids.push_back(row.set_id);
        EXPECT_EQ(ids, accepted) << "frames.csv set_id column of channel " << ch
                                 << " must equal the accepted rows of sets.csv";
        ASSERT_NO_FATAL_FAILURE(inspect_channel_file(
            segment.path / ("channel_" + std::to_string(ch) + options.video_ext), ch, options, report));
    }
    ASSERT_NO_FATAL_FAILURE(inspect_manifest(segment.path / "manifest.json", segment, options, report));
}

// Validates every committed segment of one run against docs/CONTRACTS.md.
inline void inspect_run(const fs::path& run_dir, const InspectOptions& options, RunReport& report) {
    ASSERT_TRUE(fs::is_directory(run_dir)) << run_dir;
    const auto parts = part_paths(run_dir);
    EXPECT_TRUE(parts.empty()) << "incomplete output left behind: " << (parts.empty() ? "" : parts.front().string());
    const auto segments = committed_segments(run_dir);
    ASSERT_FALSE(segments.empty()) << "no committed segment under " << run_dir;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        EXPECT_EQ(segments[i].id, static_cast<std::uint64_t>(i)) << "segment ids must be contiguous";
        SegmentReport segment_report;
        inspect_segment(segments[i], options, segment_report);
        if (::testing::Test::HasFatalFailure()) return;
        report.segments.push_back(std::move(segment_report));
    }
}

// ------------------------------------------------------------------ status checks

inline void expect_accounting(const sv::SyncStatus& sync) {
    const auto& dropped = sync.dropped;
    EXPECT_EQ(sync.expected_sets, dropped.missing + dropped.timeout + dropped.offset + sync.sync_passed);
    EXPECT_EQ(sync.sync_passed, sync.accepted_sets + dropped.overload);
    EXPECT_EQ(sync.dropped_sets, dropped.missing + dropped.timeout + dropped.offset + dropped.overload);
    EXPECT_GE(sync.sync_success_rate, 0.0);
    EXPECT_LE(sync.sync_success_rate, 1.0);
}

// The board after a clean run agrees with the committed files.
inline void expect_board_matches_run(const sv::StatusSnapshot& status, const RunReport& run, const fs::path& out,
                                     const std::string& run_id) {
    const auto& sync = status.sync_status;
    expect_accounting(sync);
    const auto sets = run.all_sets();
    const auto accepted = run.accepted_ids();
    EXPECT_EQ(sync.expected_sets, static_cast<std::uint64_t>(sets.size()));
    EXPECT_EQ(sync.accepted_sets, static_cast<std::uint64_t>(accepted.size()));
    EXPECT_EQ(sync.written_sets, static_cast<std::uint64_t>(accepted.size()));
    EXPECT_EQ(sync.dropped.missing, static_cast<std::uint64_t>(run.count_reason("missing")));
    EXPECT_EQ(sync.dropped.timeout, static_cast<std::uint64_t>(run.count_reason("timeout")));
    EXPECT_EQ(sync.dropped.offset, static_cast<std::uint64_t>(run.count_reason("offset")));
    EXPECT_EQ(sync.dropped.overload, static_cast<std::uint64_t>(run.count_reason("overload")));
    EXPECT_FALSE(status.saved_files.empty()) << "committed segments must be reported";
    EXPECT_LE(status.saved_files.size(), 50U);
    EXPECT_GE(status.total_files, static_cast<std::uint64_t>(status.saved_files.size()));
    for (const auto& file : status.saved_files) {
        SCOPED_TRACE(file.path);
        EXPECT_EQ(file.path.find(".part"), std::string::npos) << "saved_files must never expose .part paths";
        EXPECT_EQ(file.run_id, run_id);
        const fs::path full = out / file.path;
        ASSERT_TRUE(fs::is_regular_file(full)) << "saved file is not relative to the output root";
        EXPECT_EQ(static_cast<std::uint64_t>(fs::file_size(full)), file.bytes);
    }
}

}  // namespace sv_it
