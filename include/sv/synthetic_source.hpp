#pragma once

#include "sv/config.hpp"
#include "sv/interfaces.hpp"

namespace sv {

class SyntheticVideoSource final : public IVideoSource {
public:
    explicit SyntheticVideoSource(VideoConfig video = {}, SyntheticSourceConfig source = {});
    [[nodiscard]] SourceTraits traits() const override;
    ReadVideo read(const VideoRequest& request) override;
private:
    VideoConfig video_;
    SyntheticSourceConfig source_;
};

void draw_barcode(I420Span pixels, std::uint8_t channel, std::uint32_t seq,
                  std::uint8_t epoch = 0);

} // namespace sv
