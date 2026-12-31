#pragma once

#include "PlayerTypes.h"

namespace shiki {

struct TrackSelector {
    int index = -1;
    std::string name;
    std::string language;

    static int current(GstElement* pipeline) {
        gint value = -1;
        g_object_get(pipeline, "current-audio", &value, nullptr);
        return value;
    }

    void apply(GstElement* pipeline) const {
        if (index < 0 && name.empty() && language.empty()) return;
        gint count = 0;
        g_object_get(pipeline, "n-audio", &count, nullptr);
        const int active = current(pipeline);
        const auto requested = normalize(language);
        const auto title = fold(name.c_str());
        int selected = active;
        int best = 0;
        for (int i = 0; i < count; ++i) {
            int score = (i == index ? 2 : 0) + (i == active ? 1 : 0);
            GstTagList* tags = nullptr;
            g_signal_emit_by_name(pipeline, "get-audio-tags", i, &tags);
            if (tags) {
                std::unique_ptr<GstTagList, decltype(&gst_tag_list_unref)> owned(tags, gst_tag_list_unref);
                const gchar* value = nullptr;
                if (!title.empty() && gst_tag_list_peek_string_index(tags, GST_TAG_TITLE, 0, &value) &&
                    title == fold(value)) score += 16;
                if (!requested.empty() && gst_tag_list_peek_string_index(tags, GST_TAG_LANGUAGE_CODE, 0, &value)) {
                    const auto code = normalize(value);
                    if (code == requested) score += 8;
                    else if (code.substr(0, code.find('-')) == requested.substr(0, requested.find('-'))) score += 4;
                }
            }
            if (score > best) {
                best = score;
                selected = i;
            }
        }
        if (selected >= 0 && selected != active) g_object_set(pipeline, "current-audio", selected, nullptr);
    }

private:
    static std::string fold(char const* name) {
        std::unique_ptr<gchar, decltype(&g_free)> text(g_utf8_casefold(name, -1), g_free);
        return text ? g_strstrip(text.get()) : "";
    }

    static std::string normalize(std::string code) {
        std::transform(code.begin(), code.end(), code.begin(), [](char c) {
            return c == '_' ? '-' : g_ascii_tolower(c);
        });
        const auto primary = code.substr(0, code.find('-'));
        if (primary.empty() || primary == "und") return {};
        if (primary.size() == 3) {
            if (const auto* iso = gst_tag_get_language_code_iso_639_1(primary.c_str())) code.replace(0, 3, iso);
        }
        return code;
    }
};
}
