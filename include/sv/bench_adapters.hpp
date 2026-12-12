#pragma once

#include "sv/config.hpp"
#include "sv/interfaces.hpp"

namespace sv {

[[nodiscard]] std::unique_ptr<IVideoSource> make_preloaded_source(VideoConfig video,
                                                                  FileSourceConfig source);
[[nodiscard]] std::unique_ptr<IEncoder> make_raw_encoder(VideoConfig video);
[[nodiscard]] std::unique_ptr<ISegmentSink> make_null_sink();

} // namespace sv
