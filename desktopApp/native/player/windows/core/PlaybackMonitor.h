#pragma once

#include "PlayerTypes.h"

namespace shiki {

using PlaybackClock = std::chrono::steady_clock;

class PlaybackMonitor {
public:
    enum class Phase { Idle, Loading, Playing };

    void reset() { phase = Phase::Idle; }

    double downloadProgress() const { return downloaded; }

    void loadingProgress() {
        if (phase == Phase::Loading) progress = PlaybackClock::now();
    }

    void updateDownloads(MediaPlaybackSession const &playback) {
        try {
            const double nextBuffering = playback.BufferingProgress();
            const double nextDownload = playback.DownloadProgress();
            if (nextBuffering > buffering || nextDownload > downloaded) loadingProgress();
            buffering = nextBuffering;
            downloaded = nextDownload;
        } catch (hresult_error const &) {
            downloaded = 0;
        }
    }

    bool stalled(Phase next, double at, uint64_t rendered, bool hasVideo) {
        using namespace std::chrono;
        const auto now = PlaybackClock::now();
        if (phase != next) {
            phase = next;
            progress = frame = now;
            position = at;
            frames = rendered;
        }
        if (phase == Phase::Idle) return false;
        if (phase == Phase::Loading) return now - progress >= seconds{30};

        if (position != at) {
            position = at;
            progress = now;
        }
        if (!hasVideo || frames != rendered) {
            frames = rendered;
            frame = now;
        }
        return now - progress >= seconds{20} || now - frame >= seconds{20};
    }

private:
    Phase phase = Phase::Idle;
    PlaybackClock::time_point progress{};
    PlaybackClock::time_point frame{};
    double position = 0;
    double buffering = 0;
    double downloaded = 0;
    uint64_t frames = 0;
};

struct PlaybackBuffer {
    double position = -1;
    double end = 0;
    PlaybackClock::time_point updated{};

    double update(MediaPlaybackSession const &playback, double at, double duration, double downloaded, bool byteStream) {
        position = at;
        const auto now = PlaybackClock::now();
        double next = at;
        try {
            const auto ranges = playback.GetBufferedRanges();
            for (auto const &range : ranges) {
                const double start = range.Start.count() / 10000000.0;
                if (start <= next + 0.25) next = std::max(next, range.End.count() / 10000000.0);
            }
            if (byteStream && next >= duration) next = at;
            if (next > at || (!byteStream && ranges.Size())) downloaded = 0;
        } catch (hresult_error const &) {
        }
        if (downloaded > 0 && downloaded <= 1) next = std::max(next, downloaded * duration);
        if (byteStream && end > at) next = std::max(next, end);
        if (next > at) {
            end = std::min(next, duration);
            updated = now;
        } else if (at >= end || now - updated >= std::chrono::seconds{1}) {
            end = 0;
        }
        return std::clamp(end / duration, 0.0, 1.0);
    }
};

struct PendingSeek {
    int64_t id = 0;
    std::optional<double> target;
    std::optional<double> active;
    PlaybackClock::time_point started{};

    uint64_t frames = 0;
    bool completed = false;
    bool retried = false;

    bool pending() const { return target || active; }

    bool confirm(double position, uint64_t rendered, bool requireFrame) {
        if (!active || !completed || target) return false;
        if (requireFrame && frames == rendered) return false;
        if (!std::isfinite(position) || std::abs(position - *active) > 5.0) return false;
        active.reset();
        completed = false;
        return true;
    }

    bool shouldRetry(uint64_t rendered) const {
        return active && completed && !target && !retried && rendered != frames &&
            PlaybackClock::now() - started >= std::chrono::seconds{3} && !expired();
    }

    bool expired() const {
        if (!pending()) return false;
        const auto limit = active ? std::chrono::seconds{10} : std::chrono::seconds{3};
        return PlaybackClock::now() - started >= limit;
    }

    static double clamp(MediaPlaybackSession const &playback, double seconds) {
        const double duration = playback.NaturalDuration().count() / 10000000.0;
        if (duration > 0) seconds = std::min(seconds, duration);
        double nearest = seconds;
        double distance = std::numeric_limits<double>::max();
        try {
            for (auto const &range : playback.GetSeekableRanges()) {
                const double start = range.Start.count() / 10000000.0;
                const double end = range.End.count() / 10000000.0;
                if (end <= start) continue;
                const double candidate = std::clamp(seconds, start, end);
                if (candidate == seconds) return seconds;
                const double delta = std::abs(candidate - seconds);
                if (delta < distance) {
                    distance = delta;
                    nearest = candidate;
                }
            }
        } catch (hresult_error const &) {
            return seconds;
        }
        return nearest;
    }
};
}