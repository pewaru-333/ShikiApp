#pragma once

#include "MediaSourceLoader.h"
#include "PlaybackMonitor.h"
#include "rendering/FrameOutput.h"
#include "subtitles/ExternalSubtitles.h"

namespace shiki {

struct RetiredMedia;
class RangeCache;

struct PlaybackSubscriptions {
    AdaptiveMediaSource::DownloadRequested_revoker downloadRequested;
    AdaptiveMediaSource::DownloadFailed_revoker downloadFailed;
    AdaptiveMediaSource::DownloadCompleted_revoker downloadCompleted;
    MediaPlayer::VideoFrameAvailable_revoker videoFrameAvailable;
    MediaPlayer::SubtitleFrameChanged_revoker subtitleFrameChanged;
    MediaPlaybackSession::SeekCompleted_revoker seekCompleted;
    MediaPlaybackSession::SeekableRangesChanged_revoker seekableRangesChanged;
    MediaPlaybackSession::PositionChanged_revoker positionChanged;
    MediaPlaybackSession::PlaybackStateChanged_revoker playbackStateChanged;
    MediaPlaybackSession::PlaybackRateChanged_revoker playbackRateChanged;
    MediaPlaybackSession::BufferingStarted_revoker bufferingStarted;
    MediaPlaybackSession::BufferingEnded_revoker bufferingEnded;
    MediaPlaybackSession::BufferingProgressChanged_revoker bufferingProgressChanged;
    MediaPlaybackSession::DownloadProgressChanged_revoker downloadProgressChanged;
    MediaPlaybackSession::BufferedRangesChanged_revoker bufferedRangesChanged;
    MediaPlaybackSession::NaturalDurationChanged_revoker naturalDurationChanged;
    MediaPlaybackSession::NaturalVideoSizeChanged_revoker naturalVideoSizeChanged;
    MediaPlaybackItem::TimedMetadataTracksChanged_revoker timedMetadataTracksChanged;
    MediaPlaybackItem::AudioTracksChanged_revoker audioTracksChanged;
    MediaPlaybackAudioTrackList::SelectedIndexChanged_revoker audioSelection;
    MediaPlaybackItem::VideoTracksChanged_revoker videoTracksChanged;
    MediaPlaybackVideoTrackList::SelectedIndexChanged_revoker videoSelection;
    MediaPlayer::MediaOpened_revoker mediaOpened;
    MediaPlayer::MediaFailed_revoker mediaFailed;
    MediaPlayer::MediaEnded_revoker mediaEnded;
    TimedTextSource::Resolved_revoker subtitleResolved;
};

class Player : public std::enable_shared_from_this<Player> {
public:
    void setCallbacks(StateCallback state, FrameCallback frame, SubtitleCallback subtitle,
                      FailureCallback failure);
    void close() noexcept;
    int load(LoadOptions const &options) noexcept;
    int control(int command, double value) noexcept;
    int resize(int width, int height, bool value) noexcept;
    int subtitle(int index, int selection) noexcept;

private:
    friend class ExternalSubtitles;
    friend class MediaSourceLoader;

    enum class Change { All, Position, State, Duration, Size, Video, Buffer, Progress, Seekable, SeekCompleted, Rate, Audio, AudioSelection, Subtitles };

    bool current(uint64_t expected) const;
    void reportError(HRESULT error, uint64_t expected, MediaPlayerError category = MediaPlayerError::Unknown,
                     int status = 0) noexcept;
    void publishSubtitle(int selection, int index, int result);
    void completeSeek();
    void updateBuffer(MediaPlaybackSession const &playback, PlayerStatus &status, bool refreshBuffer);
    void updatePlaybackState(PlayerStatus &status, Change change);
    void publishState(uint64_t expected, Change change = Change::All) noexcept;
    void detach(RetiredMedia &previous) noexcept;
    void selectAudio();
    void frame(uint64_t expected, bool refresh = false, bool fromResize = false) noexcept;
    void startSeek(MediaPlaybackSession const &playback);
    void seek(double seconds);
    void setRate(double requested);
    void checkPlayback(uint64_t expected) noexcept;
    void applyOptions();
    void observeDownloads(AdaptiveMediaSource const &stream, uint64_t expected);
    void attach(MediaSource const &value, AdaptiveMediaSource const &stream, uint64_t expected);
    static winrt::fire_and_forget redraw(std::shared_ptr<Player> self, uint64_t expected, bool fromResize = false);

    MtaLifetime mta;
    std::recursive_mutex renderMutex;
    std::recursive_mutex mutex;
    FrameOutput frameOutput;
    ExternalSubtitles externalSubtitles{*this};
    StateCallback stateCallback = nullptr;
    FrameCallback frameCallback = nullptr;
    SubtitleCallback subtitleCallback = nullptr;
    FailureCallback failureCallback = nullptr;

    int downloadStatus = 0;
    uint64_t generation = 0;
    int64_t requestId = 0;
    bool closed = false;
    bool opened = false;
    bool resizePending = false;
    bool forceFrame = false;
    bool ended = false;
    HRESULT failed = S_OK;
    bool toPlay = true;
    double volume = 1;
    double pendingSpeed = 1;
    PendingSeek pendingSeek;
    std::shared_ptr<RangeCache> rangeCache;
    PlaybackBuffer buffer;
    PlaybackMonitor monitor;
    std::atomic<uint64_t> renderedFrames{0};
    int requestedAudioIndex = -1;
    hstring requestedAudioName;
    hstring requestedAudioLanguage;
    std::optional<PlayerStatus> lastStatus;
    MediaPlayer media{nullptr};
    MediaPlayer idleMedia{nullptr};
    bool sourceAssigned = false;
    MediaPlaybackItem item{nullptr};
    MediaSource source{nullptr};
    AdaptiveMediaSource adaptive{nullptr};
    PlaybackSubscriptions subscriptions;
    Uri failedUri{nullptr};
    AdaptiveMediaSourceResourceType failedResource{};
    HRESULT downloadError = S_OK;
    IAsyncInfo loading{nullptr};
    winrt::Windows::Web::Http::HttpClient mediaClient{nullptr};
    ThreadPoolTimer watchdog{nullptr};
};
}