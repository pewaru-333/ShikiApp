#include "Player.h"
#include "TrackSelector.h"
#include "HttpRangeStream.h"

namespace shiki {

struct RetiredMedia {
    PlaybackSubscriptions subscriptions;
    MediaPlayer value{nullptr};
    MediaPlaybackItem item{nullptr};
    MediaSource source{nullptr};
    AdaptiveMediaSource adaptive{nullptr};
    IAsyncInfo loading{nullptr};
    winrt::Windows::Web::Http::HttpClient mediaClient{nullptr};
    ThreadPoolTimer watchdog{nullptr};

    RetiredMedia() = default;
    RetiredMedia(RetiredMedia const &) = delete;
    RetiredMedia &operator=(RetiredMedia const &) = delete;

    bool reusable = false;

    void recycle(MediaPlayer &idle) noexcept {
        if (!reusable || !value) return;
        subscriptions = {};
        try {
            value.Source(nullptr);
            idle = std::exchange(value, nullptr);
        } catch (...) {
        }
    }

    ~RetiredMedia() {
        cancel(watchdog);
        cancel(loading);
        subscriptions = {};
        try {
            if (value) value.Source(nullptr);
        } catch (...) {
        }
        close(value);
        item = nullptr;
        close(source);
        close(adaptive);
        close(mediaClient);
    }

private:
    template <typename T>
    static void close(T &object) noexcept {
        if (!object) return;
        try {
            if (auto resource = object.template try_as<IClosable>()) resource.Close();
        } catch (...) {
        }
        object = nullptr;
    }
};

bool Player::current(uint64_t expected) const {
    return !closed && generation == expected;
}

void Player::reportError(HRESULT error, uint64_t expected, MediaPlayerError category,
                 int status) noexcept {
    try {
        std::lock_guard guard(mutex);
        if (!current(expected) || FAILED(failed)) {
            return;
        }
        if (status < 400) status = httpStatus(error);
        if (category == MediaPlayerError::NetworkError && !status && downloadStatus >= 400) status = downloadStatus;
        failed = FAILED(error) ? error : E_FAIL;
        cancel(watchdog);
        cancel(loading);
        externalSubtitles.cancelPending();
        if (failureCallback) {
            failureCallback(requestId, failed, static_cast<int>(category), status);
        }
    } catch (...) {
    }
}

void Player::publishSubtitle(int selection, int index, int result) {
    if (!closed && subtitleCallback) {
        subtitleCallback(requestId, selection, index, result);
    }
}

void Player::completeSeek() {
    pendingSeek.completed = true;
    if (pendingSeek.target) {
        pendingSeek.active.reset();
        startSeek(media.PlaybackSession());
        if (pendingSeek.pending()) return;
    }
    forceFrame = true;
    redraw(shared_from_this(), generation);
}

void Player::updateBuffer(MediaPlaybackSession const &playback, PlayerStatus &status, bool refreshBuffer) {
    if (!opened || status.duration <= 0) {
        status.buffered = 0;
    } else if (!pendingSeek.pending() && (refreshBuffer || std::abs(status.position - buffer.position) >= 0.5)) {
        const double previousEnd = buffer.end;
        const double downloaded = rangeCache ? rangeCache->buffered(status.position / status.duration)
                                             : adaptive ? 0.0 : monitor.downloadProgress();
        status.buffered = buffer.update(playback, status.position, status.duration, downloaded, rangeCache != nullptr);
        if (buffer.end > previousEnd) monitor.loadingProgress();
    }
}

void Player::updatePlaybackState(PlayerStatus &status, Change change) {
    if (!media) {
        status.playbackState = PlaybackState::Opening;
    } else {
        const auto playback = media.PlaybackSession();
        const bool all = change == Change::All || !lastStatus;
        if (opened && (all || change == Change::AudioSelection)) {
            const auto tracks = item.AudioTracks();
            const auto index = tracks.SelectedIndex();
            status.audioIndex = static_cast<uint32_t>(index) < tracks.Size() ? index : -1;
        }
        if (all || change == Change::State) {
            status.playbackState = static_cast<PlaybackState>(playback.PlaybackState());
        }
        if (opened && (all || change == Change::Rate || change == Change::State)) {
            const double rate = playback.PlaybackRate();
            if (std::isfinite(rate) && rate > 0) status.speed = rate;
        }
        if (all || change == Change::Progress || change == Change::State) {
            monitor.updateDownloads(playback);
        }
        const bool refreshBuffer = all || change == Change::Buffer || change == Change::State ||
                                   change == Change::Duration || change == Change::Progress;
        if (!pendingSeek.pending() && (refreshBuffer || change == Change::Position)) {
            status.position = playback.Position().count() / 10000000.0;
        }
        if (all || change == Change::Duration) {
            status.duration = playback.NaturalDuration().count() / 10000000.0;
        }
        if (all || change == Change::Size) {
            status.width = static_cast<int32_t>(playback.NaturalVideoWidth());
            status.height = static_cast<int32_t>(playback.NaturalVideoHeight());
            if (opened && (!status.width || !status.height)) {
                TrackSelector::videoSize(item, status);
            }
        }
        updateBuffer(playback, status, refreshBuffer);
    }
}

void Player::publishState(uint64_t expected, Change change) noexcept {
    try {
        if (!current(expected) || FAILED(failed)) {
            return;
        }
        if (change == Change::Progress && (adaptive || !opened)) {
            if (media) monitor.updateDownloads(media.PlaybackSession());
            return;
        }
        if (change == Change::Audio) {
            if (!opened) return;
            selectAudio();
            change = Change::AudioSelection;
        }
        if (change == Change::Subtitles) {
            externalSubtitles.commit();
            return;
        }
        if (change == Change::Video) {
            if (!opened) return;
            TrackSelector::video(item);
            change = Change::Size;
        }
        if (change == Change::SeekCompleted) {
            if (!opened || !pendingSeek.active) return;
            completeSeek();
            change = Change::State;
        } else if (change == Change::Seekable) {
            if (!opened || !pendingSeek.target) return;
            startSeek(media.PlaybackSession());
            change = Change::State;
        }

        if (pendingSeek.completed && pendingSeek.active && !pendingSeek.target) {
            const double actual = media.PlaybackSession().Position().count() / 10000000.0;
            const bool requireFrame = toPlay && lastStatus && lastStatus->height > 0;
            if (pendingSeek.confirm(actual, renderedFrames.load(std::memory_order_relaxed), requireFrame)) {
                change = Change::State;
            }
        }

        auto status = lastStatus.value_or(PlayerStatus{});
        status.opened = opened;
        status.ended = ended;
        status.seekId = pendingSeek.id;
        if (pendingSeek.pending()) {
            status.position = pendingSeek.target.value_or(pendingSeek.active.value_or(0.0));
            status.buffered = 0;
        }
        updatePlaybackState(status, change);
        if (current(expected) && stateCallback && (change == Change::Rate || lastStatus != status)) {
            lastStatus = status;
            stateCallback(requestId, &status);
        }
    } catch (...) {
        reportError(to_hresult(), expected);
    }
}

void Player::detach(RetiredMedia &previous) noexcept {
    previous.subscriptions = std::move(subscriptions);
    failedUri = nullptr;
    previous.loading = std::exchange(loading, nullptr);
    previous.mediaClient = std::exchange(mediaClient, nullptr);
    previous.watchdog = std::exchange(watchdog, nullptr);
    externalSubtitles.reset();
    rangeCache.reset();
    lastStatus.reset();
    monitor = {};
    buffer = {};
    pendingSeek = {};
    opened = ended = false;
    resizePending = false;
    failed = S_OK;
    previous.item = std::exchange(item, nullptr);
    previous.source = std::exchange(source, nullptr);
    previous.adaptive = std::exchange(adaptive, nullptr);
    downloadError = S_OK;
    downloadStatus = 0;
    forceFrame = false;
    previous.reusable = std::exchange(sourceAssigned, false);
    previous.value = std::exchange(media, nullptr);
    if (!previous.value && idleMedia) {
        previous.value = std::exchange(idleMedia, nullptr);
        previous.reusable = true;
    }
}

void Player::selectAudio() {
    if (opened && item) {
        TrackSelector::audio(item, requestedAudioIndex, requestedAudioName, requestedAudioLanguage);
    }
}

void Player::frame(uint64_t expected, bool refresh, bool fromResize) noexcept {
    try {
        std::unique_lock render(renderMutex, std::defer_lock);
        if (refresh) {
            render.lock();
        } else if (!render.try_lock()) {
            return;
        }

        MediaPlayer sender{nullptr};
        std::shared_ptr<AssRenderer> ass;
        bool platformSubtitles, immediate, finished;
        FrameCallback callback;
        int64_t request;
        int videoWidth = 0, videoHeight = 0;
        {
            std::lock_guard guard(mutex);
            if (!current(expected) || FAILED(failed)) return;
            if (fromResize) resizePending = false;
            if (!media || !frameCallback || (refresh && !opened)) return;
            sender = media;
            if (lastStatus) {
                videoWidth = lastStatus->width;
                videoHeight = lastStatus->height;
            }
            ass = externalSubtitles.assRenderer();
            platformSubtitles = externalSubtitles.platformPresented();
            finished = ended;
            immediate = refresh || !toPlay || !opened || pendingSeek.pending() || forceFrame;
            forceFrame = false;
            callback = frameCallback;
            request = requestId;
        }

        const FrameOutput::Sink emit{callback, request, refresh ? nullptr : &renderedFrames};
        try {
            if (finished) {
                frameOutput.flush(emit);
                return;
            }
            frameOutput.copyFrame(sender, platformSubtitles, ass, videoWidth, videoHeight, immediate, emit);
        } catch (hresult_error const &error) {
            if (!frameOutput.recover(error.code().value)) throw;
            frameOutput.copyFrame(sender, platformSubtitles, ass, videoWidth, videoHeight, true, emit);
        }
    } catch (...) {
        reportError(to_hresult(), expected);
    }
}

void Player::startSeek(MediaPlaybackSession const &playback) {
    if (!pendingSeek.target || pendingSeek.active || !playback.CanSeek()) return;
    const double seconds = PendingSeek::clamp(playback, *pendingSeek.target);
    pendingSeek.target.reset();
    pendingSeek.completed = false;
    pendingSeek.frames = renderedFrames.load(std::memory_order_relaxed);
    const auto ticks = static_cast<int64_t>(seconds * 10000000.0);
    if (playback.Position().count() == ticks && !ended) return;
    pendingSeek.active = seconds;
    pendingSeek.started = PlaybackClock::now();
    ended = false;
    playback.Position(TimeSpan{ticks});
}

void Player::seek(double seconds) {
    if (pendingSeek.completed) pendingSeek.active.reset();
    pendingSeek.retried = false;
    pendingSeek.target = seconds;
    buffer = {};
    monitor.reset();
    if (!pendingSeek.active) pendingSeek.started = PlaybackClock::now();
    if (opened) startSeek(media.PlaybackSession());
}

void Player::setRate(double requested) {
    if (!opened) {
        pendingSpeed = requested;
        return;
    }
    const auto playback = media.PlaybackSession();
    try {
        if (requested == 1 || playback.IsSupportedPlaybackRateRange(requested, requested)) {
            playback.PlaybackRate(requested);
        }
    } catch (hresult_error const &) {
    }
}

void Player::checkPlayback(uint64_t expected) noexcept {
    using Phase = PlaybackMonitor::Phase;
    try {
        std::lock_guard guard(mutex);
        if (!current(expected) || FAILED(failed)) return;
        if (!pendingSeek.pending() && (ended || (opened && !toPlay))) {
            monitor.reset();
            return;
        }

        auto phase = Phase::Loading;
        double at = 0;
        if (opened) {
            const auto playback = media.PlaybackSession();
            if (pendingSeek.target && !pendingSeek.active) startSeek(playback);
            publishState(expected, Change::State);
            if (!current(expected) || FAILED(failed)) return;
            if (pendingSeek.shouldRetry(renderedFrames.load(std::memory_order_relaxed)) && playback.CanSeek()) {
                pendingSeek.retried = true;
                pendingSeek.target = pendingSeek.active;
                pendingSeek.active.reset();
                startSeek(playback);
                return;
            }
            if (pendingSeek.expired()) {
                reportError(HRESULT_FROM_WIN32(ERROR_TIMEOUT), expected);
                return;
            }
            if (!lastStatus) return;
            if (!pendingSeek.pending() && lastStatus->playbackState == PlaybackState::Playing) {
                phase = Phase::Playing;
                at = lastStatus->position;
            }
        }

        const bool video = lastStatus && lastStatus->height > 0;
        if (monitor.stalled(phase, at, renderedFrames.load(std::memory_order_relaxed), video)) {
            const auto category = phase == Phase::Loading ? MediaPlayerError::NetworkError : MediaPlayerError::Unknown;
            reportError(HRESULT_FROM_WIN32(ERROR_TIMEOUT), expected, category);
        }
    } catch (...) {
        reportError(to_hresult(), expected);
    }
}

void Player::applyOptions() {
    media.Volume(volume);
    setRate(pendingSpeed);
    TrackSelector::video(item);
    selectAudio();
    if (pendingSeek.target) {
        pendingSeek.started = PlaybackClock::now();
        startSeek(media.PlaybackSession());
    }
    if (toPlay) {
        media.Play();
    } else {
        media.Pause();
    }
}

void Player::observeDownloads(AdaptiveMediaSource const &stream, uint64_t expected) {
    if (!stream) return;
    adaptive = stream;
    const auto weak = weak_from_this();
    const auto clearFailure = [weak, expected](auto const &, auto const &args) {
        if (auto self = weak.lock()) {
            const auto resource = args.ResourceType();
            const auto uri = args.ResourceUri();
            std::lock_guard guard(self->mutex);
            if (!self->current(expected) || !self->failedUri || !uri) return;
            if (self->failedResource == resource && self->failedUri.Equals(uri)) {
                self->failedUri = nullptr;
                self->downloadError = S_OK;
                self->downloadStatus = 0;
            }
        }
    };
    subscriptions.downloadRequested = adaptive.DownloadRequested(winrt::auto_revoke, clearFailure);
    subscriptions.downloadFailed = adaptive.DownloadFailed(winrt::auto_revoke, [weak, expected](auto const &, auto const &args) {
        if (auto self = weak.lock()) {
            const auto error = args.ExtendedError();
            const auto resource = args.ResourceType();
            const auto response = args.HttpResponseMessage();
            const int status = response ? static_cast<int>(response.StatusCode()) : 0;
            std::lock_guard guard(self->mutex);
            if (!self->current(expected)) return;
            self->failedUri = args.ResourceUri();
            self->failedResource = resource;
            self->downloadError = error.value;
            self->downloadStatus = status;
        }
    });
    subscriptions.downloadCompleted = adaptive.DownloadCompleted(winrt::auto_revoke, [weak, expected, clearFailure](auto const &sender, auto const &args) {
        clearFailure(sender, args);
        if (args.ResourceType() != AdaptiveMediaSourceResourceType::MediaSegment) return;
        if (auto self = weak.lock()) {
            std::lock_guard guard(self->mutex);
            if (self->current(expected)) self->monitor.loadingProgress();
        }
    });
}

void Player::attach(MediaSource const &value, AdaptiveMediaSource const &stream, uint64_t expected) {
    source = value;
    observeDownloads(stream, expected);
    item = MediaPlaybackItem(source);
    media = std::exchange(idleMedia, nullptr);
    if (!media) {
        media = MediaPlayer();
        media.AutoPlay(false);
        media.IsVideoFrameServerEnabled(true);
        media.CommandManager().IsEnabled(false);
    }
    const auto weak = weak_from_this();
    const auto changed = [weak, expected](Change change) {
        return [weak, expected, change](auto const &, auto const &) {
            if (auto self = weak.lock()) {
                std::lock_guard guard(self->mutex);
                self->publishState(expected, change);
            }
        };
    };
    const auto refresh = [weak, expected](auto const &, auto const &) {
        if (auto self = weak.lock()) {
            redraw(std::move(self), expected);
        }
    };
    subscriptions.videoFrameAvailable = media.VideoFrameAvailable(winrt::auto_revoke, [weak, expected](auto const &, auto const &) {
        if (auto self = weak.lock()) {
            self->frame(expected);
        }
    });
    subscriptions.subtitleFrameChanged = media.SubtitleFrameChanged(winrt::auto_revoke, refresh);
    const auto playback = media.PlaybackSession();
    subscriptions.seekCompleted = playback.SeekCompleted(winrt::auto_revoke, changed(Change::SeekCompleted));
    subscriptions.seekableRangesChanged = playback.SeekableRangesChanged(winrt::auto_revoke, changed(Change::Seekable));
    subscriptions.positionChanged = playback.PositionChanged(winrt::auto_revoke, changed(Change::Position));
    subscriptions.playbackStateChanged = playback.PlaybackStateChanged(winrt::auto_revoke, changed(Change::State));
    subscriptions.playbackRateChanged = playback.PlaybackRateChanged(winrt::auto_revoke, changed(Change::Rate));
    subscriptions.bufferingStarted = playback.BufferingStarted(winrt::auto_revoke, changed(Change::State));
    subscriptions.bufferingEnded = playback.BufferingEnded(winrt::auto_revoke, changed(Change::State));
    subscriptions.bufferingProgressChanged = playback.BufferingProgressChanged(winrt::auto_revoke, changed(Change::Progress));
    subscriptions.downloadProgressChanged = playback.DownloadProgressChanged(winrt::auto_revoke, changed(Change::Progress));
    subscriptions.bufferedRangesChanged = playback.BufferedRangesChanged(winrt::auto_revoke, changed(Change::Buffer));
    subscriptions.naturalDurationChanged = playback.NaturalDurationChanged(winrt::auto_revoke, changed(Change::Duration));
    subscriptions.naturalVideoSizeChanged = playback.NaturalVideoSizeChanged(winrt::auto_revoke, changed(Change::Size));
    subscriptions.timedMetadataTracksChanged = item.TimedMetadataTracksChanged(winrt::auto_revoke, changed(Change::Subtitles));
    subscriptions.audioTracksChanged = item.AudioTracksChanged(winrt::auto_revoke, changed(Change::Audio));
    subscriptions.audioSelection = item.AudioTracks().SelectedIndexChanged(winrt::auto_revoke, changed(Change::AudioSelection));
    subscriptions.videoTracksChanged = item.VideoTracksChanged(winrt::auto_revoke, changed(Change::Video));
    subscriptions.videoSelection = item.VideoTracks().SelectedIndexChanged(winrt::auto_revoke, changed(Change::Video));
    subscriptions.mediaOpened = media.MediaOpened(winrt::auto_revoke, [weak, expected](auto const &, auto const &) {
        if (auto self = weak.lock()) {
            std::lock_guard guard(self->mutex);
            if (!self->current(expected) || FAILED(self->failed)) {
                return;
            }
            try {
                self->opened = true;
                self->monitor.reset();
                if (!self->adaptive) {
                    try {
                        self->observeDownloads(self->source.AdaptiveMediaSource(), expected);
                    } catch (hresult_error const &) {
                    }
                }
                self->applyOptions();
                self->externalSubtitles.mediaOpened();
                self->publishState(expected);
            } catch (...) {
                self->reportError(to_hresult(), expected);
            }
        }
    });
    subscriptions.mediaFailed = media.MediaFailed(winrt::auto_revoke, [weak, expected](auto const &, auto const &args) {
        if (auto self = weak.lock()) {
            const auto error = args.ExtendedErrorCode();
            const auto category = args.Error();
            std::lock_guard guard(self->mutex);
            if (!self->current(expected)) return;
            HRESULT result = FAILED(error.value) ? error.value : E_FAIL;
            int status = httpStatus(result);
            if (category == MediaPlayerError::NetworkError && result == E_FAIL && FAILED(self->downloadError)) {
                result = self->downloadError;
            }
            if (!status && self->downloadStatus >= 400) status = self->downloadStatus;
            self->reportError(result, expected, category, status);
        }
    });
    subscriptions.mediaEnded = media.MediaEnded(winrt::auto_revoke, [weak, expected](auto const &, auto const &) {
        if (auto self = weak.lock()) {
            std::lock_guard guard(self->mutex);
            if (!self->current(expected) || FAILED(self->failed)) {
                return;
            }
            if (self->pendingSeek.target) return;
            self->pendingSeek.active.reset();
            self->ended = true;
            self->toPlay = false;
            self->publishState(expected, Change::State);
            redraw(self, expected);
        }
    });
}

void Player::setCallbacks(StateCallback state, FrameCallback frame, SubtitleCallback subtitle,
                          FailureCallback failure) {
    std::lock_guard render(renderMutex);
    std::lock_guard guard(mutex);
    if (closed) {
        return;
    }
    stateCallback = state;
    frameCallback = frame;
    subtitleCallback = subtitle;
    failureCallback = failure;
}

winrt::fire_and_forget Player::redraw(std::shared_ptr<Player> self, uint64_t expected, bool fromResize) {
    try {
        if (fromResize) {
            self->resizePending = true;
        }
        const auto weak = self->weak_from_this();
        self.reset();
        co_await winrt::resume_background();
        self = weak.lock();
        if (!self) co_return;
        self->frame(expected, true, fromResize);
        if (!fromResize) {
            std::lock_guard guard(self->mutex);
            self->publishState(expected, Change::Position);
        }
    } catch (...) {
        if (self) self->reportError(to_hresult(), expected);
    }
}

void Player::close() noexcept {
    RetiredMedia previous;
    try {
        std::lock_guard render(renderMutex);
        std::unique_lock guard(mutex);
        if (closed) {
            return;
        }
        closed = true;
        ++generation;
        stateCallback = nullptr;
        frameCallback = nullptr;
        subtitleCallback = nullptr;
        failureCallback = nullptr;
        detach(previous);
        guard.unlock();
        frameOutput.releaseDevice();
    } catch (...) {
    }
}

int Player::load(LoadOptions const &options) noexcept {
    RetiredMedia previous;
    std::optional<uint64_t> installed;
    try {
        auto preparedTracks = ExternalSubtitles::readTracks(options);
        MediaSourceLoader loader(options);

        std::lock_guard render(renderMutex);
        std::unique_lock guard(mutex);
        if (closed) {
            return E_ABORT;
        }
        const auto expected = ++generation;
        installed = expected;
        detach(previous);
        requestId = options.request;

        toPlay = options.playWhenReady != 0;
        volume = std::clamp(options.volume, 0.0, 1.0);
        pendingSpeed = options.speed;
        if (options.position > 0) pendingSeek.target = options.position;
        requestedAudioIndex = options.audioIndex;
        requestedAudioName = to_hstring(options.audioName ? options.audioName : "");
        requestedAudioLanguage = to_hstring(options.audioLanguage ? options.audioLanguage : "");
        externalSubtitles.setTracks(std::move(preparedTracks), options.subtitleIndex, options.selection);

        const auto weak = weak_from_this();
        watchdog = ThreadPoolTimer::CreatePeriodicTimer([weak, expected](auto const &) {
            if (auto owner = weak.lock()) owner->checkPlayback(expected);
        }, std::chrono::seconds{1});
        publishState(expected);
        guard.unlock();
        frameOutput.reset();
        previous.recycle(idleMedia);
        MediaSourceLoader::load(weak, std::move(loader), expected);
        return 0;
    } catch (...) {
        const auto error = to_hresult();
        if (installed) {
            reportError(error, *installed);
        }
        return error;
    }
}

int Player::control(int command, double value) noexcept {
    if (!std::isfinite(value)) {
        return E_INVALIDARG;
    }
    try {
        if (command == static_cast<int>(Command::Stop)) {
            RetiredMedia previous;
            std::lock_guard render(renderMutex);
            std::unique_lock guard(mutex);
            if (closed) return E_ABORT;
            ++generation;
            toPlay = false;
            detach(previous);
            guard.unlock();
            frameOutput.reset();
            return S_OK;
        }
        std::unique_lock guard(mutex);
        if (closed) {
            return E_ABORT;
        }
        const auto expected = generation;
        switch (static_cast<Command>(command)) {
        case Command::Play:
            if (!toPlay) monitor.reset();
            toPlay = true;
            if (opened) {
                if (ended) {
                    seek(0);
                }
                const auto player = media;
                guard.unlock();
                player.Play();
                guard.lock();
                if (!current(expected)) return S_OK;
            }
            break;
        case Command::Pause:
            toPlay = false;
            monitor.reset();
            if (opened) {
                const auto player = media;
                guard.unlock();
                player.Pause();
                guard.lock();
                if (!current(expected)) return S_OK;
                redraw(shared_from_this(), expected);
            }
            break;
        case Command::SetVolume:
            volume = std::clamp(value, 0.0, 1.0);
            if (opened) {
                const auto player = media;
                const auto level = volume;
                guard.unlock();
                player.Volume(level);
            }
            return 0;
        case Command::SetSpeed:
            if (value <= 0) {
                return E_INVALIDARG;
            }
            setRate(value);
            publishState(expected, Change::Rate);
            return 0;
        case Command::Seek:
            if (value < 0 || value >= static_cast<double>(std::numeric_limits<int64_t>::max()) / 10000000.0) {
                return E_INVALIDARG;
            }
            ++pendingSeek.id;
            seek(value);
            break;
        case Command::SelectAudio:
            if (value < -1 || value > std::numeric_limits<int>::max()) {
                return E_INVALIDARG;
            }
            requestedAudioIndex = static_cast<int>(value);
            requestedAudioName.clear();
            requestedAudioLanguage.clear();
            selectAudio();
            publishState(expected, Change::AudioSelection);
            return 0;
        default:
            return E_INVALIDARG;
        }
        publishState(expected, Change::State);
        return 0;
    } catch (...) {
        return to_hresult();
    }
}

int Player::resize(int width, int height, bool value) noexcept {
    if (width <= 0 || height <= 0) {
        return E_INVALIDARG;
    }
    try {
        std::lock_guard render(renderMutex);
        if (!frameOutput.resize(width, height, value)) return 0;
        std::lock_guard guard(mutex);
        if (closed) return E_ABORT;
        if (opened && !resizePending) {
            redraw(shared_from_this(), generation, true);
        }
        return 0;
    } catch (...) {
        return to_hresult();
    }
}

int Player::subtitle(int index, int selection) noexcept {
    try {
        std::lock_guard guard(mutex);
        if (closed) {
            return E_ABORT;
        }
        return externalSubtitles.selectTrack(index, selection);
    } catch (...) {
        return to_hresult();
    }
}
}