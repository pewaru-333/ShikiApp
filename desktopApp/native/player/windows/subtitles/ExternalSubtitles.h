#pragma once

#include "core/PlayerTypes.h"
#include "SubtitleProbe.h"

namespace shiki {

class Player;
class AssRenderer;
class SubtitleCache;
class SubtitleDownload;

class ExternalSubtitles {
    struct Track {
        hstring url;
        UINT codePage = CP_UTF8;
        SubtitleFormat format = SubtitleFormat::Unknown;
        HRESULT error = E_PENDING;
        std::shared_ptr<SubtitleDownload> download;
    };

public:
    explicit ExternalSubtitles(Player &player) : owner(player) {}
    ~ExternalSubtitles();

    static std::vector<Track> readTracks(LoadOptions const &options);

    void reset() noexcept;
    void cancelPending() noexcept;
    void setTracks(std::vector<Track> tracks, int index, int selection) noexcept;
    void preload(std::shared_ptr<RequestHeaders const> const &headers, uint64_t expected) noexcept;
    void mediaOpened() noexcept { selectTrack(selectedIndex, selectionId); }
    void commit() noexcept;
    HRESULT selectTrack(int index, int selection) noexcept;

    bool platformPresented() const noexcept { return platformEnabled; }
    std::shared_ptr<AssRenderer> assRenderer() const noexcept { return ass; }

private:
    bool current(uint64_t expected) const;
    bool preparing(uint64_t expected, int selection) const;
    void select(int index, int selection);
    void start();
    void finish(int result) noexcept;
    void fail(uint64_t expected, int selection, HRESULT error) noexcept;
    void cancelTimer() noexcept;
    void remove(TimedTextSource &value);
    void setModes(std::vector<uint32_t> const &enabled);

    using TrackRequests = std::vector<std::pair<size_t, hstring>>;

    static winrt::fire_and_forget launchDownloads(std::shared_ptr<Player> self, TrackRequests requests,
        std::shared_ptr<RequestHeaders const> headers, uint64_t expected);
    void completeDownload(uint64_t expected, size_t index, std::shared_ptr<SubtitleDownload> const &download,
        HRESULT error) noexcept;
    static winrt::fire_and_forget download(std::shared_ptr<Player> self, size_t index, hstring url,
        std::shared_ptr<RequestHeaders const> headers, uint64_t expected);
    static winrt::fire_and_forget prepare(std::shared_ptr<Player> self, size_t index, hstring url, UINT codePage, SubtitleFormat format,
        std::shared_ptr<SubtitleCache> cache, uint64_t expected, int selection);
    static winrt::fire_and_forget resolve(std::shared_ptr<Player> self,
        TimedTextSourceResolveResultEventArgs result, uint64_t expected, int selection);

    Player &owner;
    winrt::Windows::Web::Http::HttpClient client{nullptr};
    std::vector<Track> tracks;
    std::shared_ptr<SubtitleCache> cache;
    std::shared_ptr<RequestHeaders const> requestHeaders;
    int selectedIndex = 0;
    int selectionId = 0;
    enum class Phase { Waiting, Preparing, Finished };
    Phase phase = Phase::Waiting;
    bool retried = false;
    bool platformEnabled = false;
    ThreadPoolTimer timer{nullptr};
    TimedTextSource activeSource{nullptr};
    TimedTextSource pendingSource{nullptr};
    std::vector<TimedMetadataTrack> resolvedTracks;
    std::shared_ptr<AssRenderer> ass;
};
}