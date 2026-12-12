#include "sv/synthetic_source.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

namespace sv {
void draw_barcode(I420Span pixels, std::uint8_t channel, std::uint32_t seq,
                  std::uint8_t epoch) {
    if (pixels.width < 16 || pixels.height < 16) return;
    const auto width = static_cast<std::size_t>(pixels.width);
    const auto height = static_cast<std::size_t>(pixels.height);
    const std::size_t cell = width >= 1280 ? 32 : 16;
    const auto columns = width / cell;
    const auto band = (63 / columns + 1) * cell;
    if (height < band) return;
    if (!pixels.data || pixels.size / width < band)
        throw std::invalid_argument("Short barcode buffer");

    std::array<std::uint8_t, 8> code{
        0xB2, channel, static_cast<std::uint8_t>(seq >> 24),
        static_cast<std::uint8_t>(seq >> 16), static_cast<std::uint8_t>(seq >> 8),
        static_cast<std::uint8_t>(seq), epoch, 0};
    auto& crc = code.back();
    for (std::size_t i = 1; i < 7; ++i) {
        crc ^= code[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = static_cast<std::uint8_t>((crc << 1) ^ ((crc & 128) ? 7 : 0));
    }
    std::fill_n(pixels.data, width * band, 16);
    for (std::size_t i = 0; i < 64; ++i) {
        if (!(code[i / 8] & (128U >> (i % 8)))) continue;
        const auto origin = ((i / columns) * width + i % columns) * cell;
        for (std::size_t y = 0; y < cell; ++y)
            std::fill_n(pixels.data + origin + y * width, cell, 235);
    }
}

SyntheticVideoSource::SyntheticVideoSource(VideoConfig video, SyntheticSourceConfig source)
    : video_(video), source_(std::move(source)) {
    if (!video_.fps_num || !video_.fps_den || video_.width <= 0 || video_.height <= 0 ||
        video_.width % 2 || video_.height % 2)
        throw std::invalid_argument("Invalid synthetic format");
}

SourceTraits SyntheticVideoSource::traits() const {
    return {SyncBasis::Simulation, false, video_.width, video_.height,
            static_cast<double>(video_.fps_num) / video_.fps_den, {}, {}, false};
}

ReadVideo SyntheticVideoSource::read(const VideoRequest& request) {
    if (request.stop.stop_requested()) return Eof{};
    if (request.channel > 255 || request.tick > std::numeric_limits<std::uint32_t>::max())
        return SourceError{"Synthetic barcode out of range"};
    FrameInfo info;
    info.channel = request.channel;
    info.set_id = info.source_seq = request.tick;
    info.source_pts = static_cast<std::int64_t>(request.tick);
    info.timebase = std::to_string(video_.fps_den) + "/" + std::to_string(video_.fps_num);
    const auto& missing = source_.missing_ticks;
    if ((source_.missing_every && (request.tick + 1) % source_.missing_every == 0) ||
        std::find(missing.begin(), missing.end(), request.tick) != missing.end())
        return Missing{"configured_missing", std::move(info)};

    auto lease = request.pool.try_acquire();
    if (!lease) return Missing{"pool_exhausted", std::move(info)};
    const auto size = video_.i420_bytes();
    if (lease->size() < size) return SourceError{"Short synthetic I420 slot"};
    const auto width = static_cast<std::size_t>(video_.width);
    const auto height = static_cast<std::size_t>(video_.height);
    const auto y_size = width * height;
    auto* data = lease->data();
    const auto phase = source_.seed + request.channel * 47 + request.tick;
    if (source_.high_motion) {
        // Shift a fine checkerboard in both axes on every frame.
        for (std::size_t y = 0; y < height; ++y) {
            auto* row = data + y * width;
            for (std::size_t x = 0; x < width; ++x)
                row[x] = (((x + 7 * phase) ^ (y + 5 * phase)) & 16) ? 210 : 36;
        }
    } else {
        std::fill_n(data, y_size, 48 + (phase / 8) % 128);
        const auto stripe = std::min(width, std::size_t{64});
        const auto left = (phase * 3) % (width - stripe + 1);
        for (std::size_t y = 0; y < height; ++y)
            std::fill_n(data + y * width + left, stripe, 205);
    }
    std::fill_n(data + y_size, size - y_size, 128);
    draw_barcode({data, size, video_.width, video_.height},
                 static_cast<std::uint8_t>(request.channel), static_cast<std::uint32_t>(request.tick));
    info.ready_ns = relative_ns(request.clock.now(), request.t0);
    return PreparedFrame{std::move(info), std::move(lease)};
}
} // namespace sv
