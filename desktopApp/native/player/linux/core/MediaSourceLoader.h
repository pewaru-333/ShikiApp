#pragma once

#include "PlayerTypes.h"

namespace shiki {

inline Headers readHeaders(const LoadOptions& options) {
    Headers headers;
    headers.reserve(options.headerCount);
    for (int i = 0; i < options.headerCount; ++i) {
        const auto& [name, value] = options.headers[i];
        if (g_ascii_strcasecmp(name, "Origin") == 0 ||
            g_ascii_strcasecmp(name, "Referer") == 0 ||
            g_ascii_strcasecmp(name, "User-Agent") == 0) {
            headers.emplace_back(name, value);
        }
    }
    return headers;
}

inline void setSourceHeaders(GstElement* element, Headers const& headers) {
    auto* factory = gst_element_get_factory(element);
    if (factory && g_strcmp0(GST_OBJECT_NAME(factory), "souphttpsrc") == 0) {
        g_object_set(element, "compress", FALSE, "timeout", 20u, "retries", 2, nullptr);
    }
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
}
