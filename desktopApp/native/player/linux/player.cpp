#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/video/video.h>
#include <json-glib/json-glib.h>
#include <ass/ass.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace {

using Headers = std::vector<std::pair<std::string, std::string>>;
constexpr guint textFlag = 1u << 2;

enum class Command : int {
    Play,
    Pause,
    SetVolume,
    SetSpeed,
    Seek,
    SelectAudio
};

enum class PlaybackState : int32_t {
    Opening = 1,
    Buffering,
    Playing,
    Paused
};

struct PlayerStatus {
    int32_t opened;
    int32_t error;
    int32_t ended;
    PlaybackState playbackState;
    double position;
    double duration;
    int32_t width;
    int32_t height;
    double buffered;

    bool operator==(PlayerStatus const&) const = default;
};

static_assert(sizeof(PlayerStatus) == 48 && alignof(PlayerStatus) == 8);
static_assert(offsetof(PlayerStatus, playbackState) == 12);
static_assert(offsetof(PlayerStatus, position) == 16);
static_assert(offsetof(PlayerStatus, width) == 32);
static_assert(offsetof(PlayerStatus, buffered) == 40);

using StateCallback = void (*)(int64_t, PlayerStatus const*);
using FrameCallback = void (*)(int64_t, uint8_t const*, int, int, int);
using SubtitleCallback = void (*)(int64_t, int, int, int);
using ErrorCallback = void (*)(int64_t, int);

bool decodeOptions(char const* headerJson, char const* subtitleJson,
                   Headers& headers, std::vector<std::string>& subtitles) {
    std::unique_ptr<JsonParser, decltype(&g_object_unref)> parser(json_parser_new(), g_object_unref);
    if (!json_parser_load_from_data(parser.get(), headerJson, -1, nullptr)) {
        return false;
    }
    auto* headerRoot = json_parser_get_root(parser.get());
    if (!headerRoot || !JSON_NODE_HOLDS_OBJECT(headerRoot)) {
        return false;
    }

    JsonObjectIter iter;
    json_object_iter_init(&iter, json_node_get_object(headerRoot));
    char const* name;
    JsonNode* entry;
    while (json_object_iter_next(&iter, &name, &entry)) {
        if (g_ascii_strcasecmp(name, "Origin") != 0 &&
            g_ascii_strcasecmp(name, "Referer") != 0 &&
            g_ascii_strcasecmp(name, "User-Agent") != 0) {
            continue;
        }
        if (!JSON_NODE_HOLDS_VALUE(entry) || json_node_get_value_type(entry) != G_TYPE_STRING) {
            return false;
        }
        auto value = json_node_get_string(entry);
        if (!value || std::strpbrk(value, "\r\n")) {
            return false;
        }
        headers.emplace_back(name, value);
    }

    if (!json_parser_load_from_data(parser.get(), subtitleJson, -1, nullptr)) {
        return false;
    }
    auto* subtitleRoot = json_parser_get_root(parser.get());
    if (!subtitleRoot || !JSON_NODE_HOLDS_ARRAY(subtitleRoot)) {
        return false;
    }

    auto* tracks = json_node_get_array(subtitleRoot);
    const auto trackCount = json_array_get_length(tracks);
    subtitles.reserve(trackCount);
    for (guint index = 0; index < trackCount; ++index) {
        entry = json_array_get_element(tracks, index);
        if (!JSON_NODE_HOLDS_VALUE(entry) || json_node_get_value_type(entry) != G_TYPE_STRING) {
            return false;
        }
        auto uri = json_node_get_string(entry);
        subtitles.emplace_back(uri ? uri : "");
    }
    return true;
}

void releasePipeline(GstElement* pipeline) {
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
}

template<typename T>
using GstObjectPtr = std::unique_ptr<T, decltype(&gst_object_unref)>;
using Pipeline = std::unique_ptr<GstElement, decltype(&releasePipeline)>;
using Sample = std::unique_ptr<GstSample, decltype(&gst_sample_unref)>;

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

void setSourceHeaders(GstElement* element, Headers const& headers) {
    if (headers.empty() || !g_object_class_find_property(G_OBJECT_GET_CLASS(element), "extra-headers")) {
        return;
    }
    auto* values = gst_structure_new_empty("headers");
    for (auto const& [name, value] : headers) {
        if (g_ascii_strcasecmp(name.c_str(), "User-Agent") == 0 &&
            g_object_class_find_property(G_OBJECT_GET_CLASS(element), "user-agent")) {
            g_object_set(element, "user-agent", value.c_str(), nullptr);
        } else {
            gst_structure_set(values, name.c_str(), G_TYPE_STRING, value.c_str(), nullptr);
        }
    }
    g_object_set(element, "extra-headers", values, nullptr);
    gst_structure_free(values);
}

GstMessageType subtitlePipelineResult(GstBus* bus) {
    constexpr auto messages = static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS);
    auto* message = gst_bus_timed_pop_filtered(bus, 10 * GST_MSECOND, messages);
    if (!message) return GST_MESSAGE_UNKNOWN;
    const auto type = GST_MESSAGE_TYPE(message);
    gst_message_unref(message);
    return type;
}

class SubtitleCache {
    static constexpr size_t trackLimit = 32 * 1024 * 1024;
    static constexpr size_t cacheLimit = 128 * 1024 * 1024;

    struct Entry {
        std::unique_ptr<std::FILE, decltype(&std::fclose)> file{nullptr, std::fclose};
        size_t bytes = 0;
        uint64_t lastUsed = 0;
        bool ready = false;
    };

    std::mutex mutex;
    std::vector<Entry> entries;
    size_t used = 0;
    size_t selected = 0;
    size_t active = 0;
    uint64_t clock = 0;

public:
    explicit SubtitleCache(size_t count) : entries(count) {}

    void prioritize(size_t index) {
        std::lock_guard lock(mutex);
        selected = index;
    }

    void setActive(size_t index) {
        std::lock_guard lock(mutex);
        active = index;
    }

    bool begin(size_t index) {
        std::lock_guard lock(mutex);
        auto& entry = entries[index];
        entry.file.reset(std::tmpfile());
        return entry.file != nullptr;
    }

    bool downloading(size_t index) {
        std::lock_guard lock(mutex);
        const auto& entry = entries[index];
        return entry.file && !entry.ready;
    }

    bool ready(size_t index) {
        std::lock_guard lock(mutex);
        return entries[index].ready;
    }

    bool canFit(size_t index, size_t size) {
        std::lock_guard lock(mutex);
        const auto& entry = entries[index];
        return entry.file && size <= trackLimit - entry.bytes && makeSpace(index, size);
    }

    bool write(size_t index, uint8_t const* data, size_t size) {
        std::lock_guard lock(mutex);
        auto& entry = entries[index];
        if (!entry.file || size > trackLimit - entry.bytes || !makeSpace(index, size)) return false;

        entry.bytes += size;
        used += size;
        return std::fwrite(data, 1, size, entry.file.get()) == size;
    }

    bool finish(size_t index, bool complete) {
        std::lock_guard lock(mutex);
        auto& entry = entries[index];
        if (!complete || !entry.file || !entry.bytes || std::fflush(entry.file.get()) != 0) {
            discard(entry);
            return false;
        }

        entry.ready = true;
        entry.lastUsed = ++clock;
        return true;
    }

    void invalidate(size_t index) {
        std::lock_guard lock(mutex);
        discard(entries[index]);
    }

    std::string read(size_t index) {
        std::lock_guard lock(mutex);
        auto& entry = entries[index];
        if (!entry.ready || std::fseek(entry.file.get(), 0, SEEK_SET) != 0) return {};

        std::string bytes(entry.bytes, '\0');
        if (std::fread(bytes.data(), 1, bytes.size(), entry.file.get()) != bytes.size()) return {};
        entry.lastUsed = ++clock;
        return bytes;
    }

private:
    void discard(Entry& entry) {
        const size_t bytes = entry.bytes;
        entry = {};
        used -= bytes;
    }

    bool makeSpace(size_t index, size_t size) {
        if (index != selected) {
            size_t reserve = 0;
            if (selected && !entries[selected].ready) reserve = trackLimit - entries[selected].bytes;
            return size + reserve <= cacheLimit - used;
        }

        while (size > cacheLimit - used) {
            Entry* oldest = nullptr;
            Entry* partial = nullptr;
            for (size_t candidate = 1; candidate < entries.size(); ++candidate) {
                auto& entry = entries[candidate];
                if (candidate == selected || candidate == active || !entry.bytes) continue;
                if (entry.ready) {
                    if (!oldest || entry.lastUsed < oldest->lastUsed) oldest = &entry;
                } else if (!partial) {
                    partial = &entry;
                }
            }

            auto* victim = oldest ? oldest : partial;
            if (!victim) return false;
            discard(*victim);
        }
        return true;
    }
};

const char* subtitleHeader(GstStructure const* headers, char const* name) {
    for (int index = 0; index < gst_structure_n_fields(headers); ++index) {
        auto* field = gst_structure_nth_field_name(headers, index);
        if (g_ascii_strcasecmp(field, name) == 0) return gst_structure_get_string(headers, field);
    }
    return nullptr;
}

std::optional<size_t> subtitleContentLength(GstPad* pad) {
    if (!pad) return {};
    for (guint index = 0;; ++index) {
        std::unique_ptr<GstEvent, decltype(&gst_event_unref)> event(
            gst_pad_get_sticky_event(pad, GST_EVENT_CUSTOM_DOWNSTREAM_STICKY, index), gst_event_unref);
        if (!event) return {};

        const auto* info = gst_event_get_structure(event.get());
        if (!info || !gst_structure_has_name(info, "http-headers")) continue;
        guint status = 0;
        if (gst_structure_get_uint(info, "http-status-code", &status) && (status < 200 || status >= 300)) continue;

        const auto* value = gst_structure_get_value(info, "response-headers");
        if (!value || !GST_VALUE_HOLDS_STRUCTURE(value)) continue;
        const auto* headers = gst_value_get_structure(value);
        const auto* encoding = subtitleHeader(headers, "Content-Encoding");
        if (encoding && g_ascii_strcasecmp(encoding, "identity") != 0) continue;
        const auto* length = subtitleHeader(headers, "Content-Length");
        if (!length) continue;

        size_t size = 0;
        const auto* end = length + std::strlen(length);
        const auto [ptr, error] = std::from_chars(length, end, size);
        if (ptr == end) {
            if (error == std::errc{}) return size;
            if (error == std::errc::result_out_of_range) return std::numeric_limits<size_t>::max();
        }
    }
}

bool downloadSubtitle(std::string const& uri, Headers const& headers, SubtitleCache& cache,
                      size_t index, auto cancelled) {
    Pipeline pipeline(gst_pipeline_new(nullptr), releasePipeline);
    std::unique_ptr<GstElement, decltype(&gst_object_unref)> source(
        gst_element_make_from_uri(GST_URI_SRC, uri.c_str(), nullptr, nullptr), gst_object_unref);
    std::unique_ptr<GstElement, decltype(&gst_object_unref)> sink(
        gst_element_factory_make("appsink", nullptr), gst_object_unref);
    if (!pipeline || !source || !sink) return false;

    auto* input = source.get();
    auto* output = sink.get();
    setSourceHeaders(input, headers);
    if (auto* factory = gst_element_get_factory(input);
        factory && g_strcmp0(GST_OBJECT_NAME(factory), "souphttpsrc") == 0) {
        g_object_set(input, "compress", TRUE, "timeout", 35u, nullptr);
    }
    g_object_set(output, "sync", FALSE, "max-buffers", 4u, "enable-last-sample", FALSE, "wait-on-eos", TRUE, nullptr);
    if (!gst_bin_add(GST_BIN(pipeline.get()), input)) return false;
    source.release();
    if (!gst_bin_add(GST_BIN(pipeline.get()), output)) return false;
    sink.release();
    if (!gst_element_link(input, output) ||
        gst_element_set_state(pipeline.get(), GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) return false;

    std::unique_ptr<GstBus, decltype(&gst_object_unref)> bus(gst_element_get_bus(pipeline.get()), gst_object_unref);
    if (!bus) return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
    GstObjectPtr<GstPad> pad(gst_element_get_static_pad(output, "sink"), gst_object_unref);
    bool first = true;
    while (!cancelled() && std::chrono::steady_clock::now() < deadline) {
        Sample sample(gst_app_sink_try_pull_sample(GST_APP_SINK(output), 50 * GST_MSECOND), gst_sample_unref);
        if (!sample) {
            const auto result = subtitlePipelineResult(bus.get());
            if (result == GST_MESSAGE_ERROR) return false;
            if (result == GST_MESSAGE_EOS) return true;
            continue;
        }
        if (first) {
            first = false;
            if (const auto size = subtitleContentLength(pad.get()); size && !cache.canFit(index, *size)) return false;
        }

        auto* buffer = gst_sample_get_buffer(sample.get());
        if (!buffer || !gst_buffer_get_size(buffer)) continue;
        GstMapInfo info{};
        if (!gst_buffer_map(buffer, &info, GST_MAP_READ)) return false;
        const auto unmap = [buffer](GstMapInfo* map) { gst_buffer_unmap(buffer, map); };
        const std::unique_ptr<GstMapInfo, decltype(unmap)> mapped(&info, unmap);
        if (!cache.write(index, info.data, info.size)) return false;
    }
    return false;
}

std::string captionMarkup(GstSample* sample) {
    auto* buffer = gst_sample_get_buffer(sample);
    std::string text(gst_buffer_get_size(buffer), '\0');
    if (text.empty()) return {};
    gst_buffer_extract(buffer, 0, text.data(), text.size());
    while (!text.empty() && text.back() == '\0') text.pop_back();

    auto* caps = gst_sample_get_caps(sample);
    if (caps && g_strcmp0(gst_structure_get_string(gst_caps_get_structure(caps, 0), "format"), "pango-markup") == 0) {
        return text;
    }
    std::unique_ptr<gchar, decltype(&g_free)> escaped(g_markup_escape_text(text.data(), text.size()), g_free);
    return escaped.get();
}

GstBuffer* subtitleBuffer(std::string_view bytes) {
    auto* buffer = gst_buffer_new_allocate(nullptr, bytes.size(), nullptr);
    if (buffer) gst_buffer_fill(buffer, 0, bytes.data(), bytes.size());
    return buffer;
}

GstClockTime ssaTime(std::string_view time) {
    unsigned hours, minutes, seconds, centiseconds;
    int consumed = 0;
    const std::string field(time);
    if (std::sscanf(field.c_str(), " %4u:%2u:%2u.%2u%n", &hours, &minutes, &seconds, &centiseconds, &consumed) != 4 ||
        static_cast<size_t>(consumed) != field.size() || hours > 9999 || minutes > 59 || seconds > 59 || centiseconds > 99) {
        return GST_CLOCK_TIME_NONE;
    }
    return ((static_cast<GstClockTime>(hours) * 60 + minutes) * 60 + seconds) * GST_SECOND +
        centiseconds * 10 * GST_MSECOND;
}

bool pushSsa(GstAppSrc* input, std::string_view bytes, auto cancelled) {
    const auto trim = [](std::string_view value) {
        const auto start = value.find_first_not_of(" \t");
        if (start == std::string_view::npos) return std::string_view{};
        return value.substr(start, value.find_last_not_of(" \t") - start + 1);
    };
    const auto field = [](std::string_view& fields, char separator) {
        const auto end = fields.find(separator);
        const auto value = fields.substr(0, end);
        fields.remove_prefix(end == std::string_view::npos ? fields.size() : end + 1);
        return value;
    };

    // SSA declares the event columns in [Events], with Text last so it can contain commas.
    int startColumn = 1;
    int endColumn = 2;
    int textColumn = 9;
    bool inEvents = false;
    auto lines = bytes;
    size_t index = 0;
    while (!lines.empty() && !cancelled()) {
        const auto offset = bytes.size() - lines.size();
        const auto end = lines.find_first_of("\r\n");
        auto line = lines.substr(0, end);
        lines.remove_prefix(end == std::string_view::npos ? lines.size() : end + 1);
        const auto trimmed = trim(line);
        if (trimmed.starts_with('[')) {
            inEvents = trimmed == "[Events]";
            continue;
        }
        if (!inEvents || line.find(':') == std::string_view::npos) continue;

        const auto key = trim(field(line, ':'));
        if (key == "Format") {
            startColumn = endColumn = textColumn = -1;
            for (int column = 0; !line.empty(); ++column) {
                const auto name = trim(field(line, ','));
                if (name == "Start") startColumn = column;
                else if (name == "End") endColumn = column;
                else if (name == "Text" && line.empty()) textColumn = column;
            }
            continue;
        }
        if (key != "Dialogue" || startColumn < 0 || endColumn < 0 ||
            textColumn <= std::max(startColumn, endColumn)) continue;

        GstClockTime start = GST_CLOCK_TIME_NONE;
        GstClockTime stop = GST_CLOCK_TIME_NONE;
        int column = 0;
        for (; column < textColumn && line.find(',') != std::string_view::npos; ++column) {
            const auto value = field(line, ',');
            if (column == startColumn) start = ssaTime(trim(value));
            else if (column == endColumn) stop = ssaTime(trim(value));
        }
        if (column != textColumn || line.empty() || !GST_CLOCK_TIME_IS_VALID(start) ||
            !GST_CLOCK_TIME_IS_VALID(stop) || stop <= start) continue;

        if (index == 0) {
            auto* header = subtitleBuffer(bytes.substr(0, offset));
            if (!header) return false;
            auto* caps = gst_caps_new_simple("application/x-ssa", "codec_data", GST_TYPE_BUFFER, header, nullptr);
            gst_buffer_unref(header);
            gst_app_src_set_caps(input, caps);
            gst_caps_unref(caps);
        }
        // ssaparse takes the Matroska event layout and uses only ReadOrder and Text.
        std::string packet = std::to_string(index++) + ",0,,,,,,,";
        packet += line;
        auto* buffer = subtitleBuffer(packet);
        if (!buffer) return false;
        GST_BUFFER_PTS(buffer) = start;
        GST_BUFFER_DURATION(buffer) = stop - start;
        if (gst_app_src_push_buffer(input, buffer) != GST_FLOW_OK) return false;
    }
    return index > 0 && !cancelled();
}

std::vector<TextCue> loadTextCues(std::string const& bytes, char const* decoder, bool ssa,
                                 auto cancelled, char const* inputCaps = nullptr) {
    struct DecodeOutput {
        GstElement* sink = nullptr;
        std::atomic<bool> noTextPad{false};
    } decoded;

    const auto description = std::string(ssa ? "appsrc name=input format=time ! " : "appsrc name=input format=bytes ! ") +
        decoder + " ! appsink name=output caps=text/x-raw sync=false enable-last-sample=false wait-on-eos=true";
    Pipeline pipeline(
        gst_parse_launch_full(description.c_str(), nullptr, GST_PARSE_FLAG_FATAL_ERRORS, nullptr),
        releasePipeline);
    if (!pipeline) return {};

    std::unique_ptr<GstElement, decltype(&gst_object_unref)> input(
        gst_bin_get_by_name(GST_BIN(pipeline.get()), "input"), gst_object_unref);
    std::unique_ptr<GstElement, decltype(&gst_object_unref)> output(
        gst_bin_get_by_name(GST_BIN(pipeline.get()), "output"), gst_object_unref);
    std::unique_ptr<GstBus, decltype(&gst_object_unref)> bus(
        gst_element_get_bus(pipeline.get()), gst_object_unref);
    if (!input || !output || !bus) return {};

    std::unique_ptr<GstElement, decltype(&gst_object_unref)> detector(
        gst_bin_get_by_name(GST_BIN(pipeline.get()), "subtitle_decoder"), gst_object_unref);
    if (detector) {
        decoded.sink = output.get();
        g_signal_connect(detector.get(), "no-more-pads", G_CALLBACK(+[](GstElement*, gpointer data) {
            auto& result = *static_cast<DecodeOutput*>(data);
            auto* pad = gst_element_get_static_pad(result.sink, "sink");
            result.noTextPad = !pad || !gst_pad_is_linked(pad);
            if (pad) gst_object_unref(pad);
        }), &decoded);
    }

    auto* source = GST_APP_SRC(input.get());
    auto* sink = GST_APP_SINK(output.get());
    if (!ssa) gst_app_src_set_size(source, static_cast<gint64>(bytes.size()));
    if (inputCaps) {
        auto* caps = gst_caps_new_empty_simple(inputCaps);
        gst_app_src_set_caps(source, caps);
        gst_caps_unref(caps);
    }
    if (gst_element_set_state(pipeline.get(), GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) return {};

    if (ssa) {
        if (!pushSsa(source, bytes, cancelled)) return {};
    } else {
        auto* buffer = subtitleBuffer(bytes);
        if (!buffer || gst_app_src_push_buffer(source, buffer) != GST_FLOW_OK) return {};
    }
    if (gst_app_src_end_of_stream(source) != GST_FLOW_OK) return {};

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    std::vector<TextCue> cues;
    while (!cancelled() && !decoded.noTextPad && std::chrono::steady_clock::now() < deadline) {
        Sample sample(gst_app_sink_try_pull_sample(sink, 50 * GST_MSECOND), gst_sample_unref);
        if (!sample) {
            const auto result = subtitlePipelineResult(bus.get());
            if (result == GST_MESSAGE_ERROR) return {};
            if (result == GST_MESSAGE_EOS) {
                std::stable_sort(cues.begin(), cues.end(), [](auto const& left, auto const& right) {
                    return left.start < right.start;
                });
                return cues;
            }
            continue;
        }
        auto* cue = gst_sample_get_buffer(sample.get());
        if (!cue || !GST_BUFFER_PTS_IS_VALID(cue) || !GST_BUFFER_DURATION_IS_VALID(cue)) continue;
        const auto start = GST_BUFFER_PTS(cue);
        const auto duration = GST_BUFFER_DURATION(cue);
        if (!duration || duration >= GST_CLOCK_TIME_NONE - start) continue;
        auto markup = captionMarkup(sample.get());
        if (!markup.empty()) cues.push_back({start, start + duration, std::move(markup)});
    }
    return {};
}

bool normalizeSubtitleEncoding(std::string& bytes) {
    auto content = std::string_view(bytes);
    if (content.starts_with("\xEF\xBB\xBF")) {
        bytes.erase(0, 3);
        return true;
    }

    const char* encoding = nullptr;
    size_t bomSize = 0;
    if (content.starts_with(std::string_view("\xFF\xFE\0\0", 4))) {
        encoding = "UTF-32LE";
        bomSize = 4;
    } else if (content.starts_with(std::string_view("\0\0\xFE\xFF", 4))) {
        encoding = "UTF-32BE";
        bomSize = 4;
    } else if (content.starts_with("\xFF\xFE")) {
        encoding = "UTF-16LE";
        bomSize = 2;
    } else if (content.starts_with("\xFE\xFF")) {
        encoding = "UTF-16BE";
        bomSize = 2;
    }
    if (!encoding) return true;

    gsize size = 0;
    std::unique_ptr<gchar, decltype(&g_free)> utf8(
        g_convert(content.data() + bomSize, content.size() - bomSize, "UTF-8", encoding, nullptr, &size, nullptr),
        g_free);
    if (!utf8) return false;
    bytes.assign(utf8.get(), size);
    return true;
}

void normalizeWebVttTimestamps(std::string& bytes) {
    const auto shortTimestamp = [](std::string_view value) {
        constexpr std::string_view pattern = "00:00.000";
        if (value.size() != pattern.size()) return false;
        for (size_t i = 0; i < value.size(); ++i) {
            if (pattern[i] == '0' ? !g_ascii_isdigit(value[i]) : value[i] != pattern[i]) return false;
        }
        return true;
    };

    // Some versions of subparse fail to detect WebVTT with omitted hours.
    std::string normalized;
    size_t copied = 0;
    const auto addHours = [&](size_t offset) {
        normalized.append(bytes, copied, offset - copied);
        normalized += "00:";
        copied = offset;
    };
    const std::string_view content(bytes);
    constexpr std::string_view separator = " --> ";
    for (size_t start = 0; start < content.size();) {
        const auto end = content.find('\n', start);
        const auto line = content.substr(start, end == std::string_view::npos ? end : end - start);
        const auto arrow = line.find(separator);
        if (arrow != std::string_view::npos) {
            const auto stop = line.substr(arrow + separator.size());
            if (shortTimestamp(line.substr(0, arrow))) addHours(start);
            if (shortTimestamp(stop.substr(0, stop.find_first_of(" \t\r")))) {
                addHours(start + arrow + separator.size());
            }
        }
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    if (!normalized.empty()) {
        normalized.append(bytes, copied, std::string::npos);
        bytes = std::move(normalized);
    }
}

std::shared_ptr<Subtitle> loadSubtitle(std::string bytes, std::string const& uri, auto cancelled) {
    if (cancelled() || bytes.empty() || !normalizeSubtitleEncoding(bytes)) return {};
    const auto content = std::string_view(bytes);
    constexpr std::string_view webVttHeader = "WEBVTT";
    const bool webVtt = content.starts_with(webVttHeader) &&
        (content.size() == webVttHeader.size() ||
         std::string_view(" \t\r\n").find(content[webVttHeader.size()]) != std::string_view::npos);
    const auto path = std::string_view(uri).substr(0, uri.find_first_of("?#"));
    const auto extension = path.size() >= 4 ? path.substr(path.size() - 4).data() : "";
    const bool ssa = g_ascii_strncasecmp(extension, ".ssa", 4) == 0;
    const bool ass = !webVtt && !ssa && (g_ascii_strncasecmp(extension, ".ass", 4) == 0 ||
        (bytes.find("[Script Info]") < 128 && bytes.find("ScriptType: v4.00+") != std::string::npos));
    auto result = std::make_shared<Subtitle>();
    if (!ass) {
        const bool legacySsa = ssa || bytes.find("[Script Info]") < 128;
        if (webVtt) {
            normalizeWebVttTimestamps(bytes);
            result->cues = loadTextCues(bytes, "subparse", false, cancelled, "application/x-subtitle-vtt");
        } else if (legacySsa) {
            result->cues = loadTextCues(bytes, "ssaparse", true, cancelled);
        } else {
            result->cues = loadTextCues(bytes, "decodebin name=subtitle_decoder caps=text/x-raw expose-all-streams=false", false, cancelled);
            if (result->cues.empty() && !cancelled()) {
                result->cues = loadTextCues(bytes, "subparse", false, cancelled);
            }
        }
        return result->cues.empty() || cancelled() ? nullptr : result;
    }

    result->library.reset(ass_library_init());
    if (!result->library) return {};
    ass_set_message_cb(result->library.get(), +[](int, const char*, va_list, void*) {}, nullptr);
    ass_set_extract_fonts(result->library.get(), 1);
    result->track.reset(ass_read_memory(result->library.get(), bytes.data(), bytes.size(), nullptr));
    if (!result->track || result->track->n_events == 0 || cancelled()) return {};
    result->renderer.reset(ass_renderer_init(result->library.get()));
    if (!result->renderer) return {};
    ass_set_fonts(result->renderer.get(), nullptr, "sans-serif", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
    return result;
}

void blendSubtitle(uint8_t* pixels, int width, int height, ASS_Image const* image) {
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
        activeSubtitle.reset();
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

    void setSubtitle(std::shared_ptr<Subtitle> subtitle, int64_t request) {
        std::lock_guard lock(mutex);
        activeSubtitle = std::move(subtitle);
        textOverlay.reset();
        if (lastFrame) renderFrame(lastFrame.get(), request);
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
        g_signal_emit_by_name(pipeline, "get-video-pad", 0, &pad);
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
        return renderFrame(lastFrame.get(), source.request);
    }

    GstFlowReturn renderFrame(GstSample* sample, int64_t request) noexcept {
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

class Player;

class ExternalSubtitles {
    static constexpr size_t maxDownloads = 3;

    struct Job {
        uint64_t generation;
        Headers headers;
        std::vector<std::string> urls;
        SubtitleCache cache;

        Job(uint64_t generation, Headers const& headers, std::vector<std::string> urls)
            : generation(generation), headers(headers), urls(std::move(urls)), cache(this->urls.size()) {}
    };

    enum class Track { Skip, Queued, Downloading, Ready, Failed };

    Player& player;
    std::shared_ptr<Job> job;
    std::vector<Track> tracks;
    int selectedIndex = 0;
    int activeIndex = 0;
    int selectionId = 0;
    bool awaitingSelection = false;
    std::map<std::pair<uint64_t, size_t>, std::jthread> downloads;
    std::jthread parser;

public:
    explicit ExternalSubtitles(Player& player) : player(player) {}

    void preload(Headers const& headers, std::vector<std::string> urls, int selected, int selection);
    void select(int index, int selection);

    void cancel() {
        for (auto& entry : downloads) entry.second.request_stop();
        parser.request_stop();
        job.reset();
        tracks.clear();
        selectedIndex = activeIndex = selectionId = 0;
        awaitingSelection = false;
    }

private:
    bool validTrack(int index) const {
        return index == 0 || (index > 0 && job && static_cast<size_t>(index) < tracks.size() &&
            tracks[index] != Track::Skip);
    }

    void schedule();
    void startDownload(size_t index);
    void startParse(size_t index);
    void rejectSelection();
};

class Player {
    friend class ExternalSubtitles;

    struct Resize {
        int width;
        int height;
        bool crop;
    };

    using QueuedCommand = std::variant<std::function<void()>, Resize>;

    // The worker owns the pipeline. The mutex protects only the command queue and shutdown flag.
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<QueuedCommand> commands;
    std::mutex callbackMutex;
    StateCallback stateCallback = nullptr;
    FrameCallback frameCallback = nullptr;
    SubtitleCallback subtitleCallback = nullptr;
    ErrorCallback errorCallback = nullptr;
    std::atomic<uint64_t> generation{0};
    Pipeline pipeline{nullptr, releasePipeline};
    GstObjectPtr<GstBus> bus{nullptr, gst_object_unref};
    Headers headers;
    std::string uri;
    bool closing = false;
    bool initialized = false;
    bool failed = false;
    bool ended = false;
    bool ready = false;
    bool wantsPlay = false;
    bool live = false;
    int buffering = 100;
    int audio = -1;
    double speed = 1;
    double volume = 1;
    double pendingPosition = -1;
    double pendingSpeed = 1;
    gint64 durationNs = 0;
    int64_t requestId = 0;
    std::optional<PlayerStatus> lastStatus;
    std::chrono::steady_clock::time_point openDeadline;
    FrameOutput frames;
    ExternalSubtitles subtitles;
    std::thread worker;

public:
    Player()
        : frames(generation, [this](int64_t request, uint8_t const* pixels, int width, int height, int stride) {
            publishFrame(request, pixels, width, height, stride);
        }),
          subtitles(*this),
          worker([this] { run(); }) {}

    ~Player() {
        {
            std::lock_guard lock(mutex);
            closing = true;
        }
        changed.notify_one();
        worker.join();
    }

    void setCallbacks(StateCallback state, FrameCallback frame, SubtitleCallback subtitle, ErrorCallback error) {
        std::lock_guard lock(callbackMutex);
        stateCallback = state;
        frameCallback = frame;
        subtitleCallback = subtitle;
        errorCallback = error;
    }

    int load(char const* url, char const* headerJson, char const* subtitleJson, int index,
             int selected, int selection, int64_t request, double at, double level, double rate) {
        Headers newHeaders;
        std::vector<std::string> newSubtitles;
        if (!decodeOptions(headerJson, subtitleJson, newHeaders, newSubtitles)) {
            return -1;
        }
        std::string newUri(url);

        return enqueue([this, newUri = std::move(newUri), newHeaders = std::move(newHeaders),
                        newSubtitles = std::move(newSubtitles), index, selected, selection, request, at, level, rate]() mutable {
            stop();
            uri = std::move(newUri);
            headers = std::move(newHeaders);
            requestId = request;
            failed = false;
            if (!initialized) initialized = gst_init_check(nullptr, nullptr, nullptr);
            if (!initialized || !gst_uri_is_valid(uri.c_str())) {
                fail();
                return;
            }

            pendingPosition = at > 0 ? at : -1;
            volume = std::clamp(level, 0.0, 1.0);
            speed = 1;
            pendingSpeed = rate;
            audio = index;
            wantsPlay = true;

            subtitles.preload(headers, std::move(newSubtitles), selected, selection);
            if (!open()) fail();
        });
    }

    int control(Command command, double value) noexcept {
        if (command < Command::Play || command > Command::SelectAudio ||
            (command == Command::SetSpeed && value <= 0) ||
            (command == Command::Seek && (value < 0 || value >= maxPosition())) ||
            (command == Command::SelectAudio && (value < -1 || value > std::numeric_limits<int>::max()))) {
            return -1;
        }
        return enqueue([this, command, value] {
            if (applyControl(command, value) < 0 && (command == Command::Play || command == Command::Pause)) {
                fail();
            }
        });
    }

    int resize(int width, int height, bool crop) noexcept {
        return enqueue(Resize{width, height, crop});
    }

    int selectSubtitle(int index, int selection) noexcept {
        return enqueue([this, index, selection] {
            if (pipeline && !failed) subtitles.select(index, selection);
        });
    }

    static double maxPosition() {
        return static_cast<double>(std::numeric_limits<gint64>::max()) / GST_SECOND;
    }

private:
    // A successful enqueue acknowledges acceptance. Playback failures and subtitle results use callbacks.
    template<typename Action>
    int enqueue(Action&& action) noexcept {
        try {
            {
                std::lock_guard lock(mutex);
                if (closing) return -1;
                if constexpr (std::is_same_v<std::remove_cvref_t<Action>, Resize>) {
                    if (!commands.empty()) {
                        if (auto* last = std::get_if<Resize>(&commands.back())) {
                            *last = action;
                            return 0;
                        }
                    }
                }
                commands.emplace_back(std::forward<Action>(action));
            }
            changed.notify_one();
            return 0;
        } catch (...) {
            return -1;
        }
    }

    int applyControl(Command command, double value) {
        if (!pipeline || failed) {
            return -1;
        }
        switch (command) {
            case Command::Play:
                if (ended && !seek(0)) return -1;
                wantsPlay = true;
                if (ready && (live || buffering == 100) && !setState(GST_STATE_PLAYING)) return -1;
                break;
            case Command::Pause:
                wantsPlay = false;
                if (ready && !setState(GST_STATE_PAUSED)) return -1;
                break;
            case Command::SetVolume:
                volume = std::clamp(value, 0.0, 1.0);
                g_object_set(pipeline.get(), "volume", volume, nullptr);
                break;
            case Command::SetSpeed: {
                if (!ready) {
                    pendingSpeed = value;
                } else if (speed != value && !seek(position(), value)) {
                    return -1;
                }
                break;
            }
            case Command::Seek:
                if (!ready) {
                    pendingPosition = value;
                } else if (!seek(value)) {
                    return -1;
                }
                break;
            case Command::SelectAudio:
                audio = static_cast<int>(value);
                if (ready) applyAudioTrack();
                break;
            default:
                return -1;
        }
        return 0;
    }

    void applyAudioTrack() const {
        if (audio < 0) return;
        gint count = 0;
        g_object_get(pipeline.get(), "n-audio", &count, nullptr);
        if (audio < count) g_object_set(pipeline.get(), "current-audio", audio, nullptr);
    }

    static void configureSource(GstElement* element, gpointer data) {
        setSourceHeaders(element, static_cast<Player*>(data)->headers);
    }

    void stop() {
        ++generation;
        subtitles.cancel();
        pipeline.reset();
        bus.reset();
        frames.reset();
        ready = false;
        durationNs = 0;
    }

    bool open() {
        lastStatus.reset();
        pipeline.reset(gst_element_factory_make("playbin", nullptr));
        if (!pipeline) return false;
        gst_object_ref_sink(pipeline.get());
        if (!frames.attach(pipeline.get(), requestId)) return false;
        g_object_set(pipeline.get(), "volume", volume, nullptr);

        GstObjectPtr<GstElement> tempo(gst_element_factory_make("scaletempo", nullptr), gst_object_unref);
        if (tempo) {
            gst_object_ref_sink(tempo.get());
            g_object_set(pipeline.get(), "audio-filter", tempo.get(), nullptr);
        }
        if (!headers.empty()) {
            g_signal_connect(pipeline.get(), "source-setup",
                G_CALLBACK(+[](GstElement*, GstElement* element, gpointer data) {
                    configureSource(element, data);
                }), this);
            g_signal_connect(pipeline.get(), "deep-element-added",
                G_CALLBACK(+[](GstBin*, GstBin*, GstElement* element, gpointer data) {
                    configureSource(element, data);
                }), this);
        }
        bus.reset(gst_element_get_bus(pipeline.get()));
        return bus && startPlayback();
    }

    bool startPlayback() {
        ready = false;
        ended = false;
        buffering = 100;
        durationNs = 0;
        openDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        guint flags = 0;
        g_object_get(pipeline.get(), "flags", &flags, nullptr);
        constexpr guint bufferingFlag = 1u << 8;
        g_object_set(pipeline.get(), "uri", uri.c_str(), "flags", (flags & ~textFlag) | bufferingFlag, nullptr);
        const auto result = gst_element_set_state(pipeline.get(), GST_STATE_PAUSED);
        live = result == GST_STATE_CHANGE_NO_PREROLL;
        return result != GST_STATE_CHANGE_FAILURE;
    }

    bool setState(GstState state) const {
        return gst_element_set_state(pipeline.get(), state) != GST_STATE_CHANGE_FAILURE;
    }

    gint64 queryPosition() const {
        gint64 value = 0;
        if (gst_element_query_position(pipeline.get(), GST_FORMAT_TIME, &value) && value >= 0) return value;
        return lastStatus ? static_cast<gint64>(lastStatus->position * GST_SECOND) : 0;
    }

    double position() const {
        return static_cast<double>(queryPosition()) / GST_SECOND;
    }

    bool seek(double seconds) {
        return seek(seconds, speed);
    }

    bool seek(double seconds, double rate) {
        if (seconds >= maxPosition()) return false;
        if (!gst_element_seek(pipeline.get(), rate, GST_FORMAT_TIME,
            static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE),
            GST_SEEK_TYPE_SET, static_cast<gint64>(seconds * GST_SECOND),
            GST_SEEK_TYPE_NONE, -1)) {
            return false;
        }
        speed = rate;
        ended = false;
        return true;
    }

    bool canSeekAtStartup() const {
        auto* query = gst_query_new_seeking(GST_FORMAT_TIME);
        gboolean seekable = !live;
        if (gst_element_query(pipeline.get(), query)) {
            gst_query_parse_seeking(query, nullptr, &seekable, nullptr, nullptr);
        }
        gst_query_unref(query);
        return seekable;
    }

    double bufferedAt(gint64 at, gint64 duration) const {
        if (duration > 0) {
            auto* query = gst_query_new_buffering(GST_FORMAT_TIME);
            gint64 bufferedEnd = -1;
            if (gst_element_query(pipeline.get(), query)) {
                const guint ranges = gst_query_get_n_buffering_ranges(query);
                for (guint index = 0; index < ranges; ++index) {
                    gint64 start, end;
                    if (gst_query_parse_nth_buffering_range(query, index, &start, &end) && start <= at && at <= end) {
                        bufferedEnd = std::max(bufferedEnd, end);
                    }
                }
            }
            gst_query_unref(query);
            if (bufferedEnd >= 0) return std::clamp(static_cast<double>(bufferedEnd) / duration, 0.0, 1.0);
        }
        return buffering / 100.0;
    }

    void publishState(GstState state) {
        const gint64 at = queryPosition();
        if (durationNs == 0) {
            gint64 duration = 0;
            if (gst_element_query_duration(pipeline.get(), GST_FORMAT_TIME, &duration) && duration > 0) {
                durationNs = duration;
            }
        }
        const auto playback = !ready ? PlaybackState::Opening :
            !live && !ended && wantsPlay && buffering < 100 ? PlaybackState::Buffering :
            state == GST_STATE_PLAYING && !ended ? PlaybackState::Playing : PlaybackState::Paused;
        PlayerStatus status{ready, 0, ended, playback, static_cast<double>(at) / GST_SECOND,
            static_cast<double>(durationNs) / GST_SECOND, frames.width(),
            frames.height(), bufferedAt(at, durationNs)};
        if (lastStatus && *lastStatus == status) return;
        lastStatus = status;
        std::lock_guard lock(callbackMutex);
        if (stateCallback) stateCallback(requestId, &status);
    }

    void publishFrame(int64_t request, uint8_t const* pixels, int width, int height, int stride) {
        std::lock_guard lock(callbackMutex);
        if (frameCallback) frameCallback(request, pixels, width, height, stride);
    }

    void showSubtitle(int index, int selection, std::shared_ptr<Subtitle> subtitle) {
        frames.setSubtitle(std::move(subtitle), requestId);
        publishSubtitle(index, selection, 0);
    }

    void publishSubtitle(int index, int selection, int result) {
        std::lock_guard lock(callbackMutex);
        if (subtitleCallback) subtitleCallback(requestId, selection, index, result);
    }

    void fail() noexcept {
        if (std::exchange(failed, true)) return;
        try {
            stop();
        } catch (...) {
        }
        try {
            std::lock_guard lock(callbackMutex);
            if (errorCallback) errorCallback(requestId, -1);
        } catch (...) {
        }
    }

    void run() {
        std::unique_lock lock(mutex);
        while (!closing) {
            if (!commands.empty()) {
                auto command = std::move(commands.front());
                commands.pop_front();
                lock.unlock();
                try {
                    if (const auto* resize = std::get_if<Resize>(&command)) {
                        if (frames.resize(resize->width, resize->height, resize->crop) && ready && !wantsPlay && !ended) {
                            seek(position());
                        }
                    } else {
                        std::get<std::function<void()>>(command)();
                    }
                } catch (...) {
                    fail();
                }
                lock.lock();
                continue;
            }
            if (pipeline && !failed) {
                lock.unlock();
                try {
                    tick();
                } catch (...) {
                    fail();
                }
                lock.lock();
                if (!closing && commands.empty()) changed.wait_for(lock, std::chrono::milliseconds(50));
            } else {
                changed.wait(lock, [this] { return closing || !commands.empty(); });
            }
        }
        lock.unlock();
        stop();
    }

    void tick() {
        while (auto* message = gst_bus_pop(bus.get())) {
            const auto type = GST_MESSAGE_TYPE(message);
            if (type == GST_MESSAGE_ERROR) {
                gst_message_unref(message);
                fail();
                return;
            }
            if (type == GST_MESSAGE_EOS) {
                ended = true;
                wantsPlay = false;
                setState(GST_STATE_PAUSED);
            } else if (type == GST_MESSAGE_BUFFERING) {
                const bool wasBuffering = buffering < 100;
                gst_message_parse_buffering(message, &buffering);
                buffering = std::clamp(buffering, 0, 100);
                const bool isBuffering = buffering < 100;
                if (wasBuffering != isBuffering && !live && ready && wantsPlay) {
                    setState(isBuffering ? GST_STATE_PAUSED : GST_STATE_PLAYING);
                }
            } else if (type == GST_MESSAGE_DURATION_CHANGED) {
                durationNs = 0;
            } else if (type == GST_MESSAGE_CLOCK_LOST && ready && wantsPlay && (live || buffering == 100)) {
                setState(GST_STATE_PAUSED);
                setState(GST_STATE_PLAYING);
            }
            gst_message_unref(message);
        }

        GstState state = GST_STATE_NULL;
        GstState pending = GST_STATE_VOID_PENDING;
        const auto transition = gst_element_get_state(pipeline.get(), &state, &pending, 0);
        if (transition == GST_STATE_CHANGE_FAILURE) {
            fail();
            return;
        }
        live = live || transition == GST_STATE_CHANGE_NO_PREROLL;
        if (!ready && (live || (state >= GST_STATE_PAUSED && pending == GST_STATE_VOID_PENDING))) {
            applyAudioTrack();
            if ((pendingPosition >= 0 || pendingSpeed != 1) && canSeekAtStartup() &&
                !seek(std::max(0.0, pendingPosition), pendingSpeed)) {
                fail();
                return;
            }
            // Non-seekable streams start at the position and rate chosen by the pipeline.
            pendingPosition = -1;
            pendingSpeed = 1;
            ready = true;
            frames.updateSourceSize(pipeline.get());
            frames.updateOutputSize();
            if (wantsPlay && (live || buffering == 100) && !setState(GST_STATE_PLAYING)) {
                fail();
                return;
            }
        } else if (ready && frames.updateSourceSize(pipeline.get())) {
            if (frames.updateOutputSize() && !wantsPlay && !ended) seek(position());
        }
        if (!ready && std::chrono::steady_clock::now() >= openDeadline) {
            fail();
            return;
        }
        publishState(state);
    }
};

void ExternalSubtitles::preload(Headers const& headers, std::vector<std::string> urls, int selected, int selection) {
    if (urls.size() <= 1) return;

    job = std::make_shared<Job>(player.generation.load(), headers, std::move(urls));
    tracks.resize(job->urls.size(), Track::Skip);
    for (size_t index = 1; index < tracks.size(); ++index) {
        if (gst_uri_is_valid(job->urls[index].c_str())) tracks[index] = Track::Queued;
    }
    selectedIndex = validTrack(selected) ? selected : 0;
    selectionId = selection;
    awaitingSelection = selectedIndex > 0;
    job->cache.prioritize(static_cast<size_t>(selectedIndex));
    schedule();
}

void ExternalSubtitles::select(int index, int selection) {
    if (!validTrack(index)) {
        player.publishSubtitle(index, selection, -1);
        return;
    }

    if (index != selectedIndex) parser.request_stop();
    selectedIndex = index;
    selectionId = selection;
    awaitingSelection = index > 0 && index != activeIndex;
    if (job) job->cache.prioritize(awaitingSelection ? static_cast<size_t>(index) : 0);

    if (index == activeIndex) {
        player.publishSubtitle(index, selection, 0);
    } else if (index == 0) {
        activeIndex = 0;
        job->cache.setActive(0);
        player.showSubtitle(0, selection, {});
    } else {
        auto& track = tracks[index];
        if (track == Track::Failed) track = Track::Queued;
    }
    schedule();
}

void ExternalSubtitles::schedule() {
    if (!job) return;

    if (awaitingSelection) {
        const auto index = static_cast<size_t>(selectedIndex);
        auto& track = tracks[index];
        if (track == Track::Ready && !job->cache.ready(index)) track = Track::Queued;
        if (track == Track::Ready && !parser.joinable()) {
            startParse(index);
        } else if (track == Track::Queued) {
            if (downloads.size() < maxDownloads) {
                startDownload(index);
            } else if (std::none_of(downloads.begin(), downloads.end(), [](auto& entry) {
                return entry.second.get_stop_token().stop_requested();
            })) {
                downloads.begin()->second.request_stop();
            }
        }
        if (track == Track::Failed) rejectSelection();
    }

    for (size_t index = 1; index < tracks.size() && downloads.size() < maxDownloads - 1; ++index) {
        if (tracks[index] == Track::Queued) startDownload(index);
    }
}

void ExternalSubtitles::startDownload(size_t index) {
    auto current = job;
    const auto key = std::pair{current->generation, index};
    tracks[index] = Track::Downloading;
    try {
        downloads.try_emplace(key, [this, current, key, index](std::stop_token stop) {
            auto& cache = current->cache;
            const auto cancelled = [&] { return stop.stop_requested() || player.generation != key.first; };
            bool ready = false;
            try {
                if (!cancelled() && cache.begin(index)) {
                    const auto interrupted = [&] { return cancelled() || !cache.downloading(index); };
                    ready = downloadSubtitle(current->urls[index], current->headers, cache, index, interrupted);
                }
                ready = cache.finish(index, ready && !cancelled());
            } catch (...) {
                cache.invalidate(index);
                ready = false;
            }
            player.enqueue([this, key, index, stop, ready] {
                const bool preempted = stop.stop_requested();
                downloads.erase(key);
                if (player.generation == key.first) {
                    tracks[index] = ready ? Track::Ready : (preempted ? Track::Queued : Track::Failed);
                }
                schedule();
            });
        });
    } catch (...) {
        tracks[index] = Track::Failed;
    }
}

void ExternalSubtitles::startParse(size_t index) {
    auto current = job;
    try {
        parser = std::jthread([this, current, index](std::stop_token stop) {
            const auto cancelled = [&] { return stop.stop_requested() || player.generation != current->generation; };
            std::shared_ptr<Subtitle> subtitle;
            try {
                if (!cancelled()) subtitle = loadSubtitle(current->cache.read(index), current->urls[index], cancelled);
            } catch (...) {
            }
            player.enqueue([this, generation = current->generation, index, stop, subtitle = std::move(subtitle)]() mutable {
                const bool cancelled = stop.stop_requested();
                parser = std::jthread{};
                if (player.generation == generation && awaitingSelection &&
                    selectedIndex == static_cast<int>(index) && !cancelled) {
                    if (subtitle) {
                        activeIndex = selectedIndex;
                        job->cache.setActive(index);
                        job->cache.prioritize(0);
                        awaitingSelection = false;
                        player.showSubtitle(activeIndex, selectionId, std::move(subtitle));
                    } else {
                        job->cache.invalidate(index);
                        tracks[index] = Track::Failed;
                        rejectSelection();
                    }
                }
                schedule();
            });
        });
    } catch (...) {
        rejectSelection();
    }
}

void ExternalSubtitles::rejectSelection() {
    awaitingSelection = false;
    job->cache.prioritize(0);
    player.publishSubtitle(selectedIndex, selectionId, -1);
}

}

#define API extern "C" __attribute__((visibility("default")))

API Player* create() noexcept {
    try {
        return new Player();
    } catch (...) {
        return nullptr;
    }
}

API void set_callbacks(Player* player, StateCallback state, FrameCallback frame,
                          SubtitleCallback subtitle, ErrorCallback error) noexcept {
    if (player) player->setCallbacks(state, frame, subtitle, error);
}

API void destroy(Player* player) noexcept {
    delete player;
}

API int load(Player* player, char const* uri, char const* headers, char const* subtitles,
                int audio, int selectedSubtitle, int selection, int64_t request,
                double position, double volume, double speed) noexcept {
    if (!player || !uri || !headers || !subtitles || audio < -1 ||
        !std::isfinite(position) || position < 0 || position >= Player::maxPosition() ||
        !std::isfinite(volume) || !std::isfinite(speed) || speed <= 0) {
        return -1;
    }
    try {
        return player->load(uri, headers, subtitles, audio, selectedSubtitle, selection,
            request, position, volume, speed);
    } catch (...) {
        return -1;
    }
}

API int control(Player* player, int command, double value) noexcept {
    if (!player || !std::isfinite(value)) return -1;
    return player->control(static_cast<Command>(command), value);
}

API int resize(Player* player, int width, int height, int zoomed) noexcept {
    if (!player || width <= 0 || height <= 0) return -1;
    return player->resize(width, height, zoomed != 0);
}

API int subtitle_select(Player* player, int index, int selection) noexcept {
    return player ? player->selectSubtitle(index, selection) : -1;
}