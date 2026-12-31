#include "Player.h"
#include <cerrno>

namespace shiki {

Player::Player()
    : frames(generation, [this](int64_t request, uint8_t const* pixels, int width, int height, int stride) {
        publishFrame(request, pixels, width, height, stride);
    }),
      subtitles(*this),
      worker([this] { run(); }) {}

Player::~Player() {
    {
        std::lock_guard lock(mutex);
        closing = true;
    }
    changed.notify_one();
    worker.join();
}

void Player::setCallbacks(StateCallback state, FrameCallback frame, SubtitleCallback subtitle, FailureCallback error) {
    std::lock_guard lock(callbackMutex);
    stateCallback = state;
    frameCallback = frame;
    subtitleCallback = subtitle;
    failureCallback = error;
}

int Player::load(const LoadOptions& options) {
    auto newHeaders = readHeaders(options);
    std::vector<std::string> newSubtitles;
    newSubtitles.reserve(options.subtitleCount);
    for (int i = 0; i < options.subtitleCount; ++i) {
        const char* url = options.subtitles[i];
        newSubtitles.emplace_back(url ? url : "");
    }
    TrackSelector audioTrack{options.audioIndex, options.audioName ? options.audioName : "",
                             options.audioLanguage ? options.audioLanguage : ""};

    return enqueue([this, newUri = std::string(options.url), newHeaders = std::move(newHeaders),
                    newSubtitles = std::move(newSubtitles), track = std::move(audioTrack),
                    selected = options.subtitleIndex, selection = options.selection, request = options.request,
                    at = options.position, level = options.volume, rate = options.speed,
                    autoPlay = options.playWhenReady != 0, type = options.format]() mutable {
        stop();
        uri = std::move(newUri);
        requestId = request;
        failed = false;
        if (!gst_uri_is_valid(uri.c_str())) {
            fail();
            return;
        }

        pendingPosition = at > 0 ? at : -1;
        volume = std::clamp(level, 0.0, 1.0);
        speed = 1;
        pendingSpeed = rate;
        audio = std::move(track);
        wantsPlay = autoPlay;
        format = type;
        seekState = {};
        buffer = {};
        monitor = {};
        requestedRate = 1;

        subtitles.preload(newHeaders, std::move(newSubtitles), selected, selection);
        if (!open(std::move(newHeaders))) fail();
    });
}

int Player::control(Command command, double value) noexcept {
    if (command < Command::Play || command > Command::Stop ||
        (command == Command::SetSpeed && value <= 0) ||
        (command == Command::Seek && (value < 0 || value >= maxPosition())) ||
        (command == Command::SelectAudio && (value < -1 || value > std::numeric_limits<int>::max()))) {
        return -1;
    }
    return enqueue([this, command, value] {
        if (command == Command::Stop) {
            stop();
            return;
        }
        if (pipeline && !failed && applyControl(command, value) < 0 && command != Command::SetSpeed) {
            fail();
        }
    });
}

int Player::resize(int width, int height, bool crop) noexcept {
    return enqueue(Resize{width, height, crop});
}

int Player::selectSubtitle(int index, int selection) noexcept {
    return enqueue([this, index, selection] {
        if (pipeline && !failed) subtitles.select(index, selection);
    });
}

double Player::maxPosition() {
    return static_cast<double>(std::numeric_limits<gint64>::max()) / GST_SECOND;
}

int Player::applyControl(Command command, double value) {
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
            } else if (requestedRate != value && !seek(seekState.target ? *seekState.target : position(), value)) {
                return -1;
            }
            break;
        }
        case Command::Seek:
            ++seekState.id;
            pendingPosition = value;
            break;
        case Command::SelectAudio:
            audio = TrackSelector{static_cast<int>(value), {}, {}};
            if (ready) audio.apply(pipeline.get());
            break;
        default:
            return -1;
    }
    return 0;
}

void Player::stop() {
    ++generation;
    subtitles.cancel();
    pipeline.reset();
    bus.reset();
    frames.reset();
    ready = false;
    durationNs = 0;
}

bool Player::open(Headers headers) {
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
    g_signal_connect_data(pipeline.get(), "deep-element-added",
        G_CALLBACK(+[](GstBin*, GstBin*, GstElement* element, gpointer data) {
            setSourceHeaders(element, *static_cast<const Headers*>(data));
        }), new Headers(std::move(headers)),
        [](gpointer data, GClosure*) { delete static_cast<Headers*>(data); }, GConnectFlags{});
    bus.reset(gst_element_get_bus(pipeline.get()));
    return bus && startPlayback();
}

bool Player::startPlayback() {
    ready = false;
    ended = false;
    buffering = 100;
    durationNs = 0;
    guint flags = 0;
    g_object_get(pipeline.get(), "flags", &flags, nullptr);
    constexpr guint bufferingFlag = 1u << 8;
    g_object_set(pipeline.get(), "uri", uri.c_str(), "flags", (flags & ~textFlag) | bufferingFlag, nullptr);
    const auto result = gst_element_set_state(pipeline.get(), GST_STATE_PAUSED);
    live = result == GST_STATE_CHANGE_NO_PREROLL;
    return result != GST_STATE_CHANGE_FAILURE;
}

bool Player::setState(GstState state) const {
    return gst_element_set_state(pipeline.get(), state) != GST_STATE_CHANGE_FAILURE;
}

gint64 Player::queryPosition() const {
    gint64 value = 0;
    if (gst_element_query_position(pipeline.get(), GST_FORMAT_TIME, &value) && value >= 0) return value;
    return lastStatus ? static_cast<gint64>(lastStatus->position * GST_SECOND) : 0;
}

double Player::position() const {
    return static_cast<double>(queryPosition()) / GST_SECOND;
}

bool Player::seek(double seconds) {
    return seek(seconds, requestedRate);
}

bool Player::seek(double seconds, double rate) {
    if (seconds >= maxPosition()) return false;
    if (durationNs > 0) seconds = std::min(seconds, static_cast<double>(durationNs) / GST_SECOND);
    const auto count = frames.count();
    if (!gst_element_seek(pipeline.get(), rate, GST_FORMAT_TIME,
        static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE),
        GST_SEEK_TYPE_SET, static_cast<gint64>(seconds * GST_SECOND),
        GST_SEEK_TYPE_NONE, -1)) {
        return false;
    }
    requestedRate = rate;
    seekState.target = seconds;
    seekState.started = Clock::now();
    seekState.frames = count;
    seekState.completed = false;
    buffer = {};
    monitor = {};
    ended = false;
    return true;
}

bool Player::canSeekAtStartup() const {
    auto* query = gst_query_new_seeking(GST_FORMAT_TIME);
    gboolean seekable = !live;
    if (gst_element_query(pipeline.get(), query)) {
        gst_query_parse_seeking(query, nullptr, &seekable, nullptr, nullptr);
    }
    gst_query_unref(query);
    return seekable;
}

void Player::publishState(GstState state) {
    gint64 at = 0;
    const bool valid = gst_element_query_position(pipeline.get(), GST_FORMAT_TIME, &at) && at >= 0;
    if (!valid) at = lastStatus ? static_cast<gint64>(lastStatus->position * GST_SECOND) : 0;
    const auto count = frames.count();
    if (seekState.target && !ended) {
        if (valid && seekState.confirm(static_cast<double>(at) / GST_SECOND, count, wantsPlay && frames.height() > 0)) {
            seekState.target.reset();
            speed = count != seekState.frames ? frames.speed() : requestedRate;
            requestedRate = speed;
        } else if (Clock::now() - seekState.started >= std::chrono::seconds(10)) {
            fail(-ETIMEDOUT, 1);
            return;
        } else {
            at = static_cast<gint64>(*seekState.target * GST_SECOND);
        }
    }
    if (pendingPosition >= 0) at = static_cast<gint64>(pendingPosition * GST_SECOND);
    if (ready && durationNs == 0) {
        gint64 duration = 0;
        if (gst_element_query_duration(pipeline.get(), GST_FORMAT_TIME, &duration) && duration > 0) {
            durationNs = duration;
        }
    }
    const auto playback = !ready ? PlaybackState::Opening :
        !live && !ended && wantsPlay && buffering < 100 ? PlaybackState::Buffering :
        state == GST_STATE_PLAYING && !ended ? PlaybackState::Playing :
        wantsPlay && !ended ? PlaybackState::Buffering : PlaybackState::Paused;
    if (!seekState.target && monitor.stalled(playback, at, count, frames.height() > 0)) {
        fail(-ETIMEDOUT, 1);
        return;
    }
    PlayerStatus status{ready, 0, ended, playback, static_cast<double>(at) / GST_SECOND,
        static_cast<double>(durationNs) / GST_SECOND, frames.width(),
        frames.height(), seekState.target ? 0.0 : buffer.fraction(pipeline.get(), at, durationNs, format),
        ready && !seekState.target ? speed : 0.0, seekState.id, ready ? TrackSelector::current(pipeline.get()) : -1};
    if (lastStatus && *lastStatus == status) return;
    lastStatus = status;
    std::lock_guard lock(callbackMutex);
    if (stateCallback) stateCallback(requestId, &status);
}

void Player::publishFrame(int64_t request, uint8_t const* pixels, int width, int height, int stride) {
    std::lock_guard lock(callbackMutex);
    if (frameCallback) frameCallback(request, pixels, width, height, stride);
}

void Player::showSubtitle(int index, int selection, std::shared_ptr<Subtitle> subtitle) {
    frames.setSubtitle(std::move(subtitle), requestId);
    publishSubtitle(index, selection, 0);
}

void Player::publishSubtitle(int index, int selection, int result) {
    std::lock_guard lock(callbackMutex);
    if (subtitleCallback) subtitleCallback(requestId, selection, index, result);
}

void Player::fail(int result, int category, int httpStatus) noexcept {
    if (std::exchange(failed, true)) return;
    try {
        stop();
    } catch (...) {
    }
    try {
        std::lock_guard lock(callbackMutex);
        if (failureCallback) failureCallback(requestId, result, category, httpStatus);
    } catch (...) {
    }
}

void Player::run() {
    std::unique_lock lock(mutex);
    while (!closing) {
        if (!commands.empty()) {
            auto command = std::move(commands.front());
            commands.pop_front();
            lock.unlock();
            try {
                if (const auto* resize = std::get_if<Resize>(&command)) {
                    if (frames.resize(resize->width, resize->height, resize->crop) && ready && !wantsPlay && !ended && !seekState.target && pendingPosition < 0) {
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

void Player::tick() {
    while (auto* message = gst_bus_pop(bus.get())) {
        const auto type = GST_MESSAGE_TYPE(message);
        if (type == GST_MESSAGE_ERROR) {
            GError* error = nullptr;
            gst_message_parse_error(message, &error, nullptr);
            const GstStructure* details = nullptr;
            gst_message_parse_error_details(message, &details);
            guint http = 0;
            if (details) gst_structure_get_uint(details, "http-status-code", &http);
            const int code = error ? -std::max(1, error->code) : -1;
            const int category = error && error->domain == GST_RESOURCE_ERROR ? 2 :
                error && error->domain == GST_STREAM_ERROR ? 3 : 0;
            g_clear_error(&error);
            gst_message_unref(message);
            fail(code, category, static_cast<int>(http));
            return;
        }
        if (type == GST_MESSAGE_ASYNC_DONE && GST_MESSAGE_SRC(message) == GST_OBJECT(pipeline.get())) {
            if (seekState.target) seekState.completed = true;
        } else if (type == GST_MESSAGE_EOS) {
            seekState.target.reset();
            ended = true;
            wantsPlay = false;
            setState(GST_STATE_PAUSED);
        } else if (type == GST_MESSAGE_BUFFERING) {
            const int previous = buffering;
            const bool wasBuffering = buffering < 100;
            gst_message_parse_buffering(message, &buffering);
            buffering = std::clamp(buffering, 0, 100);
            if (buffering > previous && monitor.phase != PlaybackState::Playing) monitor.progress = Clock::now();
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
        audio.apply(pipeline.get());
        if ((pendingPosition >= 0 || pendingSpeed != 1) && canSeekAtStartup()) {
            const double target = std::max(0.0, pendingPosition);
            bool accepted = seek(target, pendingSpeed);
            if (!accepted && pendingSpeed != 1 && target > 0) accepted = seek(target, 1);
            if (!accepted && target > 0) {
                fail();
                return;
            }
        }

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
        if (frames.updateOutputSize() && !wantsPlay && !ended && !seekState.target && pendingPosition < 0) seek(position());
    }
    if (ready && pendingPosition >= 0 && (!seekState.target || seekState.completed)) {
        const double target = std::exchange(pendingPosition, -1.0);
        if (!seek(target)) {
            fail();
            return;
        }
    }
    publishState(state);
}
}
