#pragma once

#include "MediaSourceLoader.h"
#include "PlaybackMonitor.h"
#include "TrackSelector.h"
#include "../rendering/FrameOutput.h"
#include "../subtitles/ExternalSubtitles.h"

namespace shiki {

class Player {
    friend class ExternalSubtitles;

    struct Resize {
        int width;
        int height;
        bool crop;
    };

    using QueuedCommand = std::variant<std::function<void()>, Resize>;

    std::mutex mutex;
    std::condition_variable changed;
    std::deque<QueuedCommand> commands;
    std::mutex callbackMutex;
    StateCallback stateCallback = nullptr;
    FrameCallback frameCallback = nullptr;
    SubtitleCallback subtitleCallback = nullptr;
    FailureCallback failureCallback = nullptr;
    std::atomic<uint64_t> generation{0};
    Pipeline pipeline{nullptr, releasePipeline};
    GstObjectPtr<GstBus> bus{nullptr, gst_object_unref};
    std::string uri;
    bool closing = false;
    bool failed = false;
    bool ended = false;
    bool ready = false;
    bool wantsPlay = false;
    bool live = false;
    int buffering = 100;
    TrackSelector audio;
    StreamFormat format = StreamFormat::Auto;
    PendingSeek seekState;
    PlaybackBuffer buffer;
    PlaybackMonitor monitor;
    double requestedRate = 1;
    double speed = 1;
    double volume = 1;
    double pendingPosition = -1;
    double pendingSpeed = 1;
    gint64 durationNs = 0;
    int64_t requestId = 0;
    std::optional<PlayerStatus> lastStatus;
    FrameOutput frames;
    ExternalSubtitles subtitles;
    std::thread worker;

public:
    Player();
    ~Player();
    void setCallbacks(StateCallback state, FrameCallback frame, SubtitleCallback subtitle, FailureCallback error);
    int load(const LoadOptions& options);
    int control(Command command, double value) noexcept;
    int resize(int width, int height, bool crop) noexcept;
    int selectSubtitle(int index, int selection) noexcept;
    static double maxPosition();

private:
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

    int applyControl(Command command, double value);
    void stop();
    bool open(Headers headers);
    bool startPlayback();
    bool setState(GstState state) const;
    gint64 queryPosition() const;
    double position() const;
    bool seek(double seconds);
    bool seek(double seconds, double rate);
    bool canSeekAtStartup() const;
    void publishState(GstState state);
    void publishFrame(int64_t request, uint8_t const* pixels, int width, int height, int stride);
    void showSubtitle(int index, int selection, std::shared_ptr<Subtitle> subtitle);
    void publishSubtitle(int index, int selection, int result);
    void fail(int result = -1, int category = 0, int httpStatus = 0) noexcept;
    void run();
    void tick();
};
}
