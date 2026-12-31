#pragma once

#include "SubtitleCache.h"
#include "SubtitleProbe.h"

namespace shiki {

class Player;

class ExternalSubtitles {
    static constexpr size_t maxDownloads = 3;

    struct Job {
        uint64_t generation;
        Headers headers;
        std::vector<std::string> urls;
        std::vector<SubtitleFormat> formats;
        SubtitleCache cache;

        Job(uint64_t generation, Headers const& headers, std::vector<std::string> urls)
            : generation(generation), headers(headers), urls(std::move(urls)), formats(this->urls.size()), cache(this->urls.size()) {}
    };

    enum class Track { Skip, Queued, Downloading, Ready, Empty, Failed };

    Player& player;
    std::shared_ptr<Job> job;
    std::vector<Track> tracks;
    int selectedIndex = 0;
    int activeIndex = 0;
    int selectionId = 0;
    std::map<std::pair<uint64_t, size_t>, std::jthread> downloads;
    std::jthread parser;

public:
    explicit ExternalSubtitles(Player& player) : player(player) {}

    void preload(Headers const& headers, std::vector<std::string> urls, int selected, int selection);
    void select(int index, int selection);

    void cancel() {
        for (auto& entry : downloads) entry.second.request_stop();
        parser.request_stop();
        job.reset();
        tracks.clear();
        selectedIndex = activeIndex = selectionId = 0;
    }

private:
    bool validTrack(int index) const {
        return index == 0 || (index > 0 && job && static_cast<size_t>(index) < tracks.size() &&
            tracks[index] != Track::Skip);
    }

    void schedule();
    void checkEmpty();
    void startDownload(size_t index);
    void startParse(size_t index);
    void rejectSelection();
};
}
