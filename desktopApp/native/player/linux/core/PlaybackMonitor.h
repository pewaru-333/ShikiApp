#pragma once

#include "PlayerTypes.h"

namespace shiki {

using Clock = std::chrono::steady_clock;

struct PlaybackMonitor {
    Clock::time_point progress = Clock::now();
    Clock::time_point rendered = progress;
    gint64 position = -1;
    uint64_t frames = 0;
    PlaybackState phase = PlaybackState::Opening;

    bool stalled(PlaybackState next, gint64 at, uint64_t count, bool video) {
        const auto now = Clock::now();
        if (phase != next) {
            phase = next;
            progress = rendered = now;
        }
        if (phase == PlaybackState::Paused) return false;
        if (phase != PlaybackState::Playing) return now - progress >= std::chrono::seconds(30);
        if (at != position) {
            position = at;
            progress = now;
        }
        if (!video || count != frames) {
            frames = count;
            rendered = now;
        }
        return now - progress >= std::chrono::seconds(20) || now - rendered >= std::chrono::seconds(20);
    }
};

struct PendingSeek {
    int64_t id = 0;
    std::optional<double> target;
    Clock::time_point started{};
    uint64_t frames = 0;
    bool completed = false;

    bool confirm(double position, uint64_t count, bool video) const {
        return completed && target && std::abs(position - *target) <= 5 && (!video || count != frames);
    }
};

class PlaybackBuffer {
    gint64 end = 0;
    Clock::time_point updated{};

public:
    double fraction(GstElement* pipeline, gint64 at, gint64 duration, StreamFormat format) {
        if (duration <= 0) return 0;
        const auto now = Clock::now();
        if (now - updated >= std::chrono::milliseconds(500)) {
            updated = now;
            end = std::max(at, range(pipeline, GST_FORMAT_TIME, at));
            if (end == at && format == StreamFormat::File) {
                gint64 bytes = 0;
                if (gst_element_query_duration(pipeline, GST_FORMAT_BYTES, &bytes) && bytes > 0) {
                    const auto offset = static_cast<gint64>(static_cast<double>(at) / duration * bytes);
                    const auto limit = range(pipeline, GST_FORMAT_BYTES, offset);
                    if (limit > offset && limit <= bytes) end = static_cast<gint64>(static_cast<double>(limit) / bytes * duration);
                }
            }
        }
        return std::clamp(static_cast<double>(std::max(at, end)) / duration, 0.0, 1.0);
    }

private:
    static gint64 range(GstElement* pipeline, GstFormat format, gint64 at) {
        std::unique_ptr<GstQuery, decltype(&gst_query_unref)> query(gst_query_new_buffering(format), gst_query_unref);
        if (!gst_element_query(pipeline, query.get())) return at;
        GstFormat actual;
        gint64 start, end;
        gst_query_parse_buffering_range(query.get(), &actual, &start, &end, nullptr);
        if (actual != format) return at;
        const guint count = gst_query_get_n_buffering_ranges(query.get());
        if (!count && start >= 0 && start <= at && end > at) return end;
        for (guint i = 0; i < count; ++i) {
            if (gst_query_parse_nth_buffering_range(query.get(), i, &start, &end) && start <= at && end > at) at = end;
        }
        return at;
    }
};
}
