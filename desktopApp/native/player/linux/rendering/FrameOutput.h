#pragma once

#include "../core/PlayerTypes.h"

namespace shiki {

struct TextCue {
    GstClockTime start;
    GstClockTime end;
    std::string markup;
};

struct Subtitle {
    std::vector<TextCue> cues;
    std::unique_ptr<ASS_Library, decltype(&ass_library_done)> library{nullptr, ass_library_done};
    std::unique_ptr<ASS_Renderer, decltype(&ass_renderer_done)> renderer{nullptr, ass_renderer_done};
    std::unique_ptr<ASS_Track, decltype(&ass_free_track)> track{nullptr, ass_free_track};

    ASS_Image* render(int width, int height, GstClockTime time) {
        ass_set_frame_size(renderer.get(), width, height);
        ass_set_storage_size(renderer.get(), width, height);
        return ass_render_frame(renderer.get(), track.get(), time / GST_MSECOND, nullptr);
    }
};

class TextOverlay {
    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> image{nullptr, cairo_surface_destroy};
    GstClockTime evaluatedAt = GST_CLOCK_TIME_NONE;
    GstClockTime nextChange = GST_CLOCK_TIME_NONE;
    int width = 0;
    int height = 0;
    int top = 0;

public:
    void reset() {
        evaluatedAt = GST_CLOCK_TIME_NONE;
        image.reset();
    }

    bool update(std::vector<TextCue> const& cues, GstClockTime time, int w, int h) {
        if (w == width && h == height && GST_CLOCK_TIME_IS_VALID(evaluatedAt) &&
            time >= evaluatedAt && time < nextChange) {
            return image != nullptr;
        }

        width = w;
        height = h;
        evaluatedAt = time;
        nextChange = GST_CLOCK_TIME_NONE;
        image.reset();
        std::string markup;
        for (auto const& cue : cues) {
            if (cue.start > time) {
                nextChange = std::min(nextChange, cue.start);
                break;
            }
            if (cue.end <= time) continue;
            nextChange = std::min(nextChange, cue.end);
            if (!markup.empty()) markup += '\n';
            markup += cue.markup;
        }
        if (markup.empty()) return false;

        std::unique_ptr<PangoContext, decltype(&g_object_unref)> context(
            pango_font_map_create_context(pango_cairo_font_map_get_default()), g_object_unref);
        std::unique_ptr<PangoLayout, decltype(&g_object_unref)> layout(pango_layout_new(context.get()), g_object_unref);
        std::unique_ptr<PangoFontDescription, decltype(&pango_font_description_free)> font(
            pango_font_description_from_string("Sans"), pango_font_description_free);
        pango_font_description_set_absolute_size(font.get(), std::max(8.0, height * 0.07) * PANGO_SCALE);
        pango_layout_set_font_description(layout.get(), font.get());
        pango_layout_set_markup(layout.get(), markup.c_str(), -1);
        const int margin = std::max(2, std::min(width, height) / 24);
        const int outline = std::max(1, height / 190);
        pango_layout_set_alignment(layout.get(), PANGO_ALIGN_CENTER);
        pango_layout_set_wrap(layout.get(), PANGO_WRAP_WORD_CHAR);
        pango_layout_set_width(layout.get(), std::max(1, width - margin * 2) * PANGO_SCALE);
        int textHeight = 0;
        pango_layout_get_pixel_size(layout.get(), nullptr, &textHeight);
        const int overlayHeight = std::min(height, textHeight + outline * 2);
        top = std::max(0, height - margin - overlayHeight);
        image.reset(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, overlayHeight));
        if (cairo_surface_status(image.get()) != CAIRO_STATUS_SUCCESS) {
            image.reset();
            return false;
        }

        std::unique_ptr<cairo_t, decltype(&cairo_destroy)> draw(cairo_create(image.get()), cairo_destroy);
        cairo_move_to(draw.get(), margin, outline);
        pango_cairo_layout_path(draw.get(), layout.get());
        cairo_set_source_rgb(draw.get(), 0, 0, 0);
        cairo_set_line_width(draw.get(), outline * 2);
        cairo_set_line_join(draw.get(), CAIRO_LINE_JOIN_ROUND);
        cairo_stroke(draw.get());
        cairo_move_to(draw.get(), margin, outline);
        cairo_set_source_rgb(draw.get(), 1, 1, 1);
        pango_cairo_show_layout(draw.get(), layout.get());
        return true;
    }

    void blend(uint8_t* pixels, int stride) const {
        std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> frame(
            cairo_image_surface_create_for_data(pixels, CAIRO_FORMAT_RGB24, width, height, stride),
            cairo_surface_destroy);
        std::unique_ptr<cairo_t, decltype(&cairo_destroy)> draw(cairo_create(frame.get()), cairo_destroy);
        cairo_set_source_surface(draw.get(), image.get(), 0, top);
        cairo_rectangle(draw.get(), 0, top, width, cairo_image_surface_get_height(image.get()));
        cairo_fill(draw.get());
        cairo_surface_flush(frame.get());
    }
};

inline void blendSubtitle(uint8_t* pixels, int width, int height, ASS_Image const* image) {
    for (; image; image = image->next) {
        const int left = std::max(0, -image->dst_x);
        const int top = std::max(0, -image->dst_y);
        const int right = std::min(image->w, width - image->dst_x);
        const int bottom = std::min(image->h, height - image->dst_y);
        if (!image->bitmap || image->stride < image->w || left >= right || top >= bottom) continue;
        const uint32_t opacity = 255 - (image->color & 255);
        const uint32_t color[] = {(image->color >> 8) & 255, (image->color >> 16) & 255, image->color >> 24};
        for (int y = top; y < bottom; ++y) {
            auto* dst = pixels + (static_cast<size_t>(y + image->dst_y) * width + image->dst_x + left) * 4;
            auto* mask = image->bitmap + static_cast<size_t>(y) * image->stride + left;
            for (int x = left; x < right; ++x, dst += 4, ++mask) {
                const auto alpha = (*mask * opacity + 127) / 255;
                for (int channel = 0; channel < 3; ++channel) {
                    dst[channel] = (color[channel] * alpha + dst[channel] * (255 - alpha) + 127) / 255;
                }
            }
        }
    }
}

class FrameOutput {
    struct FrameSource {
        FrameOutput& output;
        uint64_t generation;
        int64_t request;
    };

    std::atomic<uint64_t> const& generation;
    std::function<void(int64_t, uint8_t const*, int, int, int)> emit;
    GstObjectPtr<GstElement> sink{nullptr, gst_object_unref};
    std::unique_ptr<GstCaps, decltype(&gst_caps_unref)> sourceCaps{nullptr, gst_caps_unref};
    int sourceWidth = 0;
    int sourceHeight = 0;
    int outputWidth = 0;
    int outputHeight = 0;
    int viewportWidth = 1920;
    int viewportHeight = 1080;
    bool zoomed = false;
    std::mutex mutex;
    Sample lastFrame{nullptr, gst_sample_unref};
    std::atomic<double> rate{1};
    std::atomic<uint64_t> delivered{0};
    std::shared_ptr<Subtitle> activeSubtitle;
    TextOverlay textOverlay;
    std::vector<uint8_t> subtitlePixels;

public:
    FrameOutput(std::atomic<uint64_t> const& generation,
                std::function<void(int64_t, uint8_t const*, int, int, int)> emit)
        : generation(generation), emit(std::move(emit)) {}

    bool attach(GstElement* pipeline, int64_t request) {
        GstObjectPtr<GstElement> output(gst_parse_bin_from_description_full(
            "videoconvert ! videoscale ! appsink name=frames",
            TRUE, nullptr, GST_PARSE_FLAG_FATAL_ERRORS, nullptr), gst_object_unref);
        if (!output) return false;
        gst_object_ref_sink(output.get());
        sink.reset(gst_bin_get_by_name(GST_BIN(output.get()), "frames"));
        if (!sink) return false;

        auto* source = new (std::nothrow) FrameSource{*this, generation.load(), request};
        if (!source) return false;

        GstAppSinkCallbacks callbacks{};
        callbacks.new_preroll = &onPreroll;
        callbacks.new_sample = &onSample;
        gst_app_sink_set_callbacks(GST_APP_SINK(sink.get()), &callbacks, source,
            [](gpointer data) { delete static_cast<FrameSource*>(data); });
        setOutputCaps();
        g_object_set(sink.get(), "max-buffers", 1u, "drop", TRUE, "sync", TRUE,
            "qos", TRUE, "max-lateness", gint64{20 * GST_MSECOND},
            "wait-on-eos", FALSE, "enable-last-sample", FALSE, nullptr);
        g_object_set(pipeline, "video-sink", output.get(), nullptr);
        return true;
    }

    void reset() {
        sink.reset();
        sourceCaps.reset();
        sourceWidth = sourceHeight = outputWidth = outputHeight = 0;
        std::lock_guard lock(mutex);
        lastFrame.reset();
        rate = 1;
        activeSubtitle.reset();
        std::vector<uint8_t>().swap(subtitlePixels);
        textOverlay.reset();
    }

    bool resize(int width, int height, bool crop) {
        viewportWidth = std::min(width, 8192);
        viewportHeight = std::min(height, 8192);
        zoomed = crop;
        return updateOutputSize();
    }

    int width() const { return sourceWidth; }
    int height() const { return sourceHeight; }
    double speed() const { return rate.load(); }
    uint64_t count() const { return delivered.load(); }

    void setSubtitle(std::shared_ptr<Subtitle> subtitle, int64_t request) {
        std::lock_guard lock(mutex);
        activeSubtitle = std::move(subtitle);
        textOverlay.reset();
        if (lastFrame) renderFrame(lastFrame.get(), request, false);
    }

    bool updateOutputSize() {
        if (!sink || sourceWidth <= 0 || sourceHeight <= 0) return false;
        const double horizontal = static_cast<double>(viewportWidth) / sourceWidth;
        const double vertical = static_cast<double>(viewportHeight) / sourceHeight;
        const double fit = zoomed ? std::max(horizontal, vertical) : std::min(horizontal, vertical);
        const double scale = std::min({1.0, fit, 8192.0 / std::max(sourceWidth, sourceHeight)});
        const int width = std::max(1, static_cast<int>(std::round(sourceWidth * scale)));
        const int height = std::max(1, static_cast<int>(std::round(sourceHeight * scale)));
        if (outputWidth == width && outputHeight == height) return false;
        outputWidth = width;
        outputHeight = height;
        setOutputCaps();
        auto* pad = gst_element_get_static_pad(sink.get(), "sink");
        if (pad) {
            gst_pad_push_event(pad, gst_event_new_reconfigure());
            gst_object_unref(pad);
        }
        return true;
    }

    bool updateSourceSize(GstElement* pipeline) {
        GstPad* pad = nullptr;
        gint index = -1;
        g_object_get(pipeline, "current-video", &index, nullptr);
        if (index < 0) return false;
        g_signal_emit_by_name(pipeline, "get-video-pad", index, &pad);
        if (!pad) return false;
        std::unique_ptr<GstCaps, decltype(&gst_caps_unref)> caps(gst_pad_get_current_caps(pad), gst_caps_unref);
        gst_object_unref(pad);
        if (!caps || caps.get() == sourceCaps.get()) return false;

        sourceCaps = std::move(caps);
        GstVideoInfo info{};
        if (!gst_video_info_from_caps(&info, sourceCaps.get())) return false;

        const double displayWidth = static_cast<double>(GST_VIDEO_INFO_WIDTH(&info)) *
            (info.par_n > 0 && info.par_d > 0 ? static_cast<double>(info.par_n) / info.par_d : 1.0);
        const int width = static_cast<int>(std::clamp(std::round(displayWidth), 1.0, 65536.0));
        const int height = GST_VIDEO_INFO_HEIGHT(&info);
        if (sourceWidth == width && sourceHeight == height) return false;
        sourceWidth = width;
        sourceHeight = height;
        return true;
    }

private:
    static GstFlowReturn onPreroll(GstAppSink* sink, gpointer data) {
        auto& source = *static_cast<FrameSource*>(data);
        return source.output.deliverFrame(gst_app_sink_pull_preroll(sink), source);
    }

    static GstFlowReturn onSample(GstAppSink* sink, gpointer data) {
        auto& source = *static_cast<FrameSource*>(data);
        return source.output.deliverFrame(gst_app_sink_pull_sample(sink), source);
    }

    GstFlowReturn deliverFrame(GstSample* sample, FrameSource const& source) noexcept {
        Sample owned(sample, gst_sample_unref);
        if (!owned || source.generation != generation) return GST_FLOW_OK;
        std::lock_guard lock(mutex);
        if (source.generation != generation) return GST_FLOW_OK;
        lastFrame = std::move(owned);
        if (const auto* segment = gst_sample_get_segment(lastFrame.get())) {
            const double actual = segment->rate * segment->applied_rate;
            if (std::isfinite(actual) && actual > 0) rate = actual;
        }
        return renderFrame(lastFrame.get(), source.request, true);
    }

    GstFlowReturn renderFrame(GstSample* sample, int64_t request, bool newSample) noexcept {
        GstVideoInfo info{};
        auto* caps = gst_sample_get_caps(sample);
        auto* buffer = gst_sample_get_buffer(sample);
        if (!caps || !buffer || !gst_video_info_from_caps(&info, caps) ||
            GST_VIDEO_INFO_FORMAT(&info) != GST_VIDEO_FORMAT_BGRA) {
            return GST_FLOW_OK;
        }
        const int width = GST_VIDEO_INFO_WIDTH(&info);
        const int height = GST_VIDEO_INFO_HEIGHT(&info);
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192) {
            return GST_FLOW_OK;
        }
        GstVideoFrame frame{};
        if (!gst_video_frame_map(&frame, &info, buffer, GST_MAP_READ)) {
            return GST_FLOW_OK;
        }
        const std::unique_ptr<GstVideoFrame, decltype(&gst_video_frame_unmap)> mapped(&frame, gst_video_frame_unmap);
        try {
            auto* pixels = static_cast<uint8_t const*>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0));
            int stride = GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
            const int rowBytes = width * 4;
            if (pixels && (stride >= rowBytes || stride <= -rowBytes)) {
                ASS_Image* mask = nullptr;
                bool hasText = false;
                const auto* segment = gst_sample_get_segment(sample);
                if (activeSubtitle && segment && segment->format == GST_FORMAT_TIME && GST_BUFFER_PTS_IS_VALID(buffer)) {
                    const auto time = gst_segment_to_stream_time(segment, GST_FORMAT_TIME, GST_BUFFER_PTS(buffer));
                    if (GST_CLOCK_TIME_IS_VALID(time)) {
                        if (activeSubtitle->renderer) mask = activeSubtitle->render(width, height, time);
                        else hasText = textOverlay.update(activeSubtitle->cues, time, width, height);
                    }
                }
                if (mask || hasText || stride < 0) {
                    subtitlePixels.resize(static_cast<size_t>(rowBytes) * height);
                    for (int row = 0; row < height; ++row) {
                        std::memcpy(subtitlePixels.data() + static_cast<size_t>(row) * rowBytes,
                            pixels + static_cast<std::ptrdiff_t>(row) * stride, rowBytes);
                    }
                    if (mask) blendSubtitle(subtitlePixels.data(), width, height, mask);
                    if (hasText) textOverlay.blend(subtitlePixels.data(), rowBytes);
                    pixels = subtitlePixels.data();
                    stride = rowBytes;
                }
                emit(request, pixels, width, height, stride);
                if (newSample) ++delivered;
            }
        } catch (...) {
            return GST_FLOW_ERROR;
        }
        return GST_FLOW_OK;
    }

    void setOutputCaps() {
        auto* caps = gst_caps_new_simple("video/x-raw", "format", G_TYPE_STRING, "BGRA",
            "pixel-aspect-ratio", GST_TYPE_FRACTION, 1, 1, nullptr);
        if (outputWidth > 0 && outputHeight > 0) {
            gst_caps_set_simple(caps, "width", G_TYPE_INT, outputWidth,
                "height", G_TYPE_INT, outputHeight, nullptr);
        }
        gst_app_sink_set_caps(GST_APP_SINK(sink.get()), caps);
        gst_caps_unref(caps);
    }
};
}
