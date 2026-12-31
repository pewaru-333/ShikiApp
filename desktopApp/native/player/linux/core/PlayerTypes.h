#pragma once

#include <gst/gst.h>
#include <gst/tag/tag.h>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/video/video.h>
#include "LoadOptions.h"
#include "PlayerApi.h"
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

namespace shiki {

using Headers = std::vector<std::pair<std::string, std::string>>;
constexpr guint textFlag = 1u << 2;

inline void releasePipeline(GstElement* pipeline) {
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
}

template<typename T>
using GstObjectPtr = std::unique_ptr<T, decltype(&gst_object_unref)>;
using Pipeline = std::unique_ptr<GstElement, decltype(&releasePipeline)>;
using Sample = std::unique_ptr<GstSample, decltype(&gst_sample_unref)>;
}
