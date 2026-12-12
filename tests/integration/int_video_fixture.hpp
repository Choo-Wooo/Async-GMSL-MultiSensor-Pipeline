#pragma once

// Video file fixtures for the media and bench suites (needs OpenCV, which is
// only linked when sv_media exists).

#include "int_helpers.hpp"

#include "sv/synthetic_source.hpp"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

#include <cstdint>
#include <vector>

namespace sv_it {

// Writes `frames` frames whose luma carries the contract barcode with
// seq = frame index and epoch 0 (fixed source file) into an MJPG AVI. Chroma
// is neutral so the BGR round trip keeps the cells at Y=16/235. Returns false
// when no writer backend is available.
[[nodiscard]] inline bool write_barcode_video(const fs::path& path, int width, int height, int frames, double fps,
                                              std::uint8_t channel = 0) {
    const int fourcc = cv::VideoWriter::fourcc('M', 'J', 'P', 'G');
    const cv::Size size(width, height);
    cv::VideoWriter writer;
    writer.open(path.string(), cv::CAP_OPENCV_MJPEG, fourcc, fps, size, true);
    if (!writer.isOpened()) writer.open(path.string(), fourcc, fps, size, true);
    if (!writer.isOpened()) return false;
    std::vector<std::uint8_t> i420(i420_size(width, height));
    cv::Mat bgr;
    for (int index = 0; index < frames; ++index) {
        fill_test_pattern(i420.data(), i420.size(), width, height, static_cast<std::uint64_t>(index));
        sv::draw_barcode(sv::I420Span{i420.data(), i420.size(), width, height}, channel,
                         static_cast<std::uint32_t>(index), 0);
        const cv::Mat yuv(height * 3 / 2, width, CV_8UC1, i420.data());
        cv::cvtColor(yuv, bgr, cv::COLOR_YUV2BGR_I420);
        writer.write(bgr);
    }
    writer.release();
    return fs::is_regular_file(path) && fs::file_size(path) > 0;
}

}  // namespace sv_it
