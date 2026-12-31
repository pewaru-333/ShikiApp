#include "../core/Player.h"

namespace shiki {
namespace {
GstMessageType subtitlePipelineResult(GstBus* bus) {
    constexpr auto messages = static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS);
    auto* message = gst_bus_timed_pop_filtered(bus, 10 * GST_MSECOND, messages);
    if (!message) return GST_MESSAGE_UNKNOWN;
    const auto type = GST_MESSAGE_TYPE(message);
    gst_message_unref(message);
    return type;
}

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
                      size_t index, bool& empty, auto cancelled) {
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
            if (result == GST_MESSAGE_EOS) {
                empty = first;
                return true;
            }
            continue;
        }
        auto* buffer = gst_sample_get_buffer(sample.get());
        if (!buffer || !gst_buffer_get_size(buffer)) continue;
        if (first) {
            first = false;
            if (const auto size = subtitleContentLength(pad.get()); size && !cache.canFit(index, *size)) return false;
        }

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

std::vector<TextCue> loadTextCues(std::string const& bytes, char const* decoder,
                                 auto cancelled, char const* inputCaps = nullptr) {
    struct DecodeOutput {
        GstElement* sink = nullptr;
        std::atomic<bool> noTextPad{false};
    } decoded;

    const auto description = std::string("appsrc name=input format=bytes ! ") +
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
    gst_app_src_set_size(source, static_cast<gint64>(bytes.size()));
    if (inputCaps) {
        auto* caps = gst_caps_new_empty_simple(inputCaps);
        gst_app_src_set_caps(source, caps);
        gst_caps_unref(caps);
    }
    if (gst_element_set_state(pipeline.get(), GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) return {};

    auto* buffer = subtitleBuffer(bytes);
    if (!buffer || gst_app_src_push_buffer(source, buffer) != GST_FLOW_OK) return {};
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

std::shared_ptr<Subtitle> loadSubtitle(std::string bytes, std::string const& uri,
                                      SubtitleFormat format, auto cancelled) {
    if (cancelled() || bytes.empty() || !normalizeSubtitleEncoding(bytes)) return {};
    if (format == SubtitleFormat::Unknown) {
        const auto path = std::string_view(uri).substr(0, uri.find_first_of("?#"));
        if (path.size() >= 4) {
            const auto extension = path.substr(path.size() - 4).data();
            if (g_ascii_strncasecmp(extension, ".ssa", 4) == 0 || g_ascii_strncasecmp(extension, ".ass", 4) == 0) {
                format = SubtitleFormat::Ass;
            }
        }
    }
    auto result = std::make_shared<Subtitle>();
    if (format != SubtitleFormat::Ass) {
        if (format == SubtitleFormat::WebVtt) {
            normalizeWebVttTimestamps(bytes);
            result->cues = loadTextCues(bytes, "subparse", cancelled, "application/x-subtitle-vtt");
        } else {
            result->cues = loadTextCues(bytes, "decodebin name=subtitle_decoder caps=text/x-raw expose-all-streams=false", cancelled);
            if (result->cues.empty() && !cancelled()) {
                result->cues = loadTextCues(bytes, "subparse", cancelled);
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
}

void ExternalSubtitles::preload(Headers const& headers, std::vector<std::string> urls, int selected, int selection) {
    if (urls.size() <= 1) return;

    job = std::make_shared<Job>(player.generation.load(), headers, std::move(urls));
    tracks.resize(job->urls.size(), Track::Skip);
    for (size_t index = 1; index < tracks.size(); ++index) {
        if (gst_uri_is_valid(job->urls[index].c_str())) tracks[index] = Track::Queued;
    }
    selectedIndex = validTrack(selected) ? selected : 0;
    if (selectedIndex != selected) player.publishSubtitle(selected, selection, -1);
    selectionId = selection;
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
    if (job) job->cache.prioritize(index != activeIndex ? static_cast<size_t>(index) : 0);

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

    if (selectedIndex != activeIndex) {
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
        if (track == Track::Failed || track == Track::Empty) rejectSelection();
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
            bool empty = false;
            try {
                if (!cancelled() && cache.begin(index)) {
                    const auto interrupted = [&] { return cancelled() || !cache.downloading(index); };
                    ready = downloadSubtitle(current->urls[index], current->headers, cache, index, empty, interrupted);
                }
                ready = cache.finish(index, ready && !cancelled());
                if (ready && !cancelled()) {
                    auto bytes = cache.read(index);
                    if (bytes.empty() || !normalizeSubtitleEncoding(bytes)) {
                        ready = false;
                    } else {
                        SubtitleProbe probe;
                        probe.append(bytes);
                        const auto result = probe.finish();
                        current->formats[index] = probe.format();
                        empty = result == ProbeResult::Empty;
                        ready = !empty && result != ProbeResult::Invalid;
                    }
                    if (!ready) cache.invalidate(index);
                }
            } catch (...) {
                cache.invalidate(index);
                ready = false;
            }
            player.enqueue([this, key, index, stop, ready, empty] {
                const bool preempted = stop.stop_requested();
                downloads.erase(key);
                if (player.generation == key.first) {
                    tracks[index] = preempted ? Track::Queued : empty ? Track::Empty : ready ? Track::Ready : Track::Failed;
                    checkEmpty();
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
                if (!cancelled()) subtitle = loadSubtitle(current->cache.read(index), current->urls[index], current->formats[index], cancelled);
            } catch (...) {
            }
            player.enqueue([this, generation = current->generation, index, stop, subtitle = std::move(subtitle)]() mutable {
                const bool cancelled = stop.stop_requested();
                parser = std::jthread{};
                if (player.generation == generation && selectedIndex != activeIndex &&
                    selectedIndex == static_cast<int>(index) && !cancelled) {
                    if (subtitle) {
                        activeIndex = selectedIndex;
                        job->cache.setActive(index);
                        job->cache.prioritize(0);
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

void ExternalSubtitles::checkEmpty() {
    if (std::all_of(tracks.begin() + 1, tracks.end(), [](Track track) { return track == Track::Empty; })) {
        selectedIndex = activeIndex = 0;
        player.publishSubtitle(0, 0, 1);
    }
}

void ExternalSubtitles::rejectSelection() {
    const int rejected = std::exchange(selectedIndex, activeIndex);
    job->cache.prioritize(0);
    player.publishSubtitle(rejected, selectionId, -1);
}
}
