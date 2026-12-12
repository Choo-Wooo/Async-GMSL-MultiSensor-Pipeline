#include "sv/media_adapters.hpp"

#include <stdexcept>

#ifdef SV_HAS_GSTREAMER
#include "sv/scope_exit.hpp"

#include <gst/app/gstappsink.h>
#include <gst/video/video.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <utility>
#endif

namespace sv {
#ifdef SV_HAS_GSTREAMER
namespace {

struct StopAndUnref {
    void operator()(GstElement* pipeline) const noexcept {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(pipeline);
    }
};

using Pipeline = std::unique_ptr<GstElement, StopAndUnref>;
using Caps = std::unique_ptr<GstCaps, decltype(&gst_caps_unref)>;
using Sample = std::unique_ptr<GstSample, decltype(&gst_sample_unref)>;

// The bin takes the floating reference and owns all borrowed element pointers.
GstElement* add_element(GstElement* pipeline, const char* factory, const char* name = nullptr) {
    auto* element = gst_element_factory_make(factory, name);
    if (!element) throw std::runtime_error(std::string("Missing GStreamer element: ") + factory);
    if (!gst_bin_add(GST_BIN(pipeline), element)) {
        gst_object_unref(element);
        throw std::runtime_error(std::string("Cannot add GStreamer element: ") + factory);
    }
    return element;
}

void link_video(GstElement*, GstPad* pad, gpointer converter) noexcept {
    Caps caps(gst_pad_get_current_caps(pad), gst_caps_unref);
    if (!caps || gst_caps_is_empty(caps.get()) ||
        !gst_structure_has_name(gst_caps_get_structure(caps.get(), 0), "video/x-raw")) return;
    std::unique_ptr<GstPad, decltype(&gst_object_unref)> sink(
        gst_element_get_static_pad(GST_ELEMENT(converter), "sink"), gst_object_unref);
    if (sink && !gst_pad_is_linked(sink.get())) gst_pad_link(pad, sink.get());
}

void configure_decoder(GstBin*, GstElement* child, gpointer threads) noexcept {
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(child), "max-threads")) {
        g_object_set(child, "max-threads", GPOINTER_TO_INT(threads), nullptr);
    }
}

class GStreamerSource final : public IVideoSource {
public:
    GStreamerSource(VideoConfig video, FileSourceConfig file)
        : video_(video), file_(std::move(file)) {}

    SourceTraits traits() const override {
        return {SyncBasis::Simulation, false, video_.width, video_.height,
                static_cast<double>(video_.fps_num) / video_.fps_den};
    }

    void request_stop() noexcept override {
        stopped_.store(true);
        // Keep the bin alive until the reader has returned from appsink.
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (pipeline_) gst_element_set_state(pipeline_.get(), GST_STATE_NULL);
    }

    ReadVideo read(const VideoRequest& request) override {
        const auto cancelled = [&] { return stopped_.load() || request.stop.stop_requested(); };
        try {
            if (!pipeline_) {
                std::lock_guard<std::mutex> lock(state_mutex_);
                if (cancelled()) return Eof{};
                open();
            }
            while (!cancelled()) {
                Sample sample(gst_app_sink_try_pull_sample(sink_, 10 * GST_MSECOND), gst_sample_unref);
                if (cancelled()) return Eof{};
                if (sample) return copy_frame(request, sample.get());

                std::unique_ptr<GstMessage, decltype(&gst_message_unref)> error(
                    gst_bus_pop_filtered(bus_.get(), GST_MESSAGE_ERROR), gst_message_unref);
                if (error) {
                    GError* detail = nullptr;
                    gst_message_parse_error(error.get(), &detail, nullptr);
                    ScopeExit cleanup([&] { g_clear_error(&detail); });
                    return SourceError{detail ? detail->message : "GStreamer playback failed"};
                }
                if (!gst_app_sink_is_eos(sink_)) continue;
                if (!file_.loop) return Eof{};
                if (sequence_ == 0) return SourceError{"GStreamer loop contains no video frames"};

                std::lock_guard<std::mutex> lock(state_mutex_);
                if (cancelled()) return Eof{};
                constexpr auto flags = static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT);
                if (!gst_element_seek_simple(pipeline_.get(), GST_FORMAT_TIME, flags, 0)) {
                    pipeline_.reset();
                    open();
                }
                ++epoch_;
                sequence_ = 0;
            }
            return Eof{};
        } catch (const std::exception& error) {
            return SourceError{error.what()};
        }
    }

private:
    void open() {
        Pipeline pipeline(gst_pipeline_new(nullptr));
        if (!pipeline) throw std::runtime_error("Cannot create GStreamer pipeline");
        auto* input = add_element(pipeline.get(), "filesrc");
        auto* decoder = add_element(pipeline.get(), "decodebin");
        auto* converter = add_element(pipeline.get(), "videoconvert");
        auto* output = add_element(pipeline.get(), "appsink", "sink");
        g_object_set(input, "location", file_.path.string().c_str(), nullptr);
        g_object_set(output, "sync", FALSE, "drop", FALSE, "max-buffers", 4U, nullptr);
        Caps caps(gst_caps_new_simple("video/x-raw", "format", G_TYPE_STRING, "I420", nullptr), gst_caps_unref);
        gst_app_sink_set_caps(GST_APP_SINK(output), caps.get());
        g_signal_connect(decoder, "pad-added", G_CALLBACK(link_video), converter);
        if (file_.decoder_threads > 0) {
            g_signal_connect(decoder, "element-added", G_CALLBACK(configure_decoder),
                             GINT_TO_POINTER(file_.decoder_threads));
        }
        if (!gst_element_link(input, decoder) || !gst_element_link(converter, output)) {
            throw std::runtime_error("Cannot link GStreamer video pipeline");
        }
        if (gst_element_set_state(pipeline.get(), GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
            throw std::runtime_error("Cannot start GStreamer playback of " + file_.path.string());
        }
        bus_.reset(gst_element_get_bus(pipeline.get()));
        sink_ = GST_APP_SINK(output);
        pipeline_ = std::move(pipeline);
    }

    ReadVideo copy_frame(const VideoRequest& request, GstSample* sample) {
        GstVideoInfo format{};
        auto* caps = gst_sample_get_caps(sample);
        auto* buffer = gst_sample_get_buffer(sample);
        if (!caps || !buffer || !gst_video_info_from_caps(&format, caps) ||
            GST_VIDEO_INFO_FORMAT(&format) != GST_VIDEO_FORMAT_I420 ||
            format.width != video_.width || format.height != video_.height) {
            return SourceError{"GStreamer sample does not match configured I420 dimensions"};
        }
        FrameInfo info;
        info.channel = request.channel;
        info.set_id = request.tick;
        info.source_epoch = epoch_;
        info.source_seq = sequence_++;
        auto lease = request.pool.try_acquire();
        if (!lease) return Missing{"pool_exhausted", std::move(info)};
        if (lease->size() < video_.i420_bytes()) return SourceError{"I420 pool slot too small"};

        GstVideoFrame frame{};
        if (!gst_video_frame_map(&frame, &format, buffer, GST_MAP_READ)) {
            return SourceError{"Cannot map GStreamer video frame"};
        }
        ScopeExit unmap([&] { gst_video_frame_unmap(&frame); });
        auto* destination = lease->data();
        for (int plane = 0; plane < 3; ++plane) {
            const auto* data = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&frame, plane));
            const std::ptrdiff_t stride = GST_VIDEO_FRAME_PLANE_STRIDE(&frame, plane);
            const int divisor = plane == 0 ? 1 : 2;
            const auto width = static_cast<std::size_t>(video_.width / divisor);
            for (int row = 0; row < video_.height / divisor; ++row) {
                std::memcpy(destination, data + row * stride, width);
                destination += width;
            }
        }
        info.ready_ns = relative_ns(request.clock.now(), request.t0);
        return PreparedFrame{std::move(info), std::move(lease)};
    }

    VideoConfig video_;
    FileSourceConfig file_;
    std::atomic<bool> stopped_{false};
    std::mutex state_mutex_;
    Pipeline pipeline_;
    GstAppSink* sink_{};
    std::unique_ptr<GstBus, decltype(&gst_object_unref)> bus_{nullptr, gst_object_unref};
    std::uint64_t epoch_{}, sequence_{};
};

} // namespace

bool has_gstreamer_backend() noexcept { return true; }

std::unique_ptr<IVideoSource> make_gstreamer_source(VideoConfig video, FileSourceConfig source) {
    static std::once_flag initialized;
    std::call_once(initialized, [] { gst_init(nullptr, nullptr); });
    return std::make_unique<GStreamerSource>(video, std::move(source));
}

#else

bool has_gstreamer_backend() noexcept { return false; }

std::unique_ptr<IVideoSource> make_gstreamer_source(VideoConfig, FileSourceConfig) {
    throw std::runtime_error("GStreamer support is unavailable in this build");
}

#endif
} // namespace sv
