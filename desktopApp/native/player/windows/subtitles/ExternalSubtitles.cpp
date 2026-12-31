#include "ExternalSubtitles.h"
#include "AssRenderer.h"
#include "SubtitleEncoding.h"
#include "SubtitleCache.h"
#include "core/HttpResponse.h"
#include "core/Player.h"
#include <winrt/Windows.UI.h>

namespace shiki {

std::vector<ExternalSubtitles::Track> ExternalSubtitles::readTracks(LoadOptions const &options) {
    std::vector<Track> result;
    result.reserve(options.subtitleCount);
    for (int i = 0; i < options.subtitleCount; ++i) {
        const auto url = options.subtitles[i];
        auto &track = result.emplace_back();
        if (url) track.url = to_hstring(url);
    }
    return result;
}

ExternalSubtitles::~ExternalSubtitles() {
    try {
        if (client) client.Close();
    } catch (...) {
    }
}

void ExternalSubtitles::cancelPending() noexcept {
    cancelTimer();
    for (auto &track : tracks) {
        if (track.download) {
            track.download->finish(E_ABORT);
        }
    }
}

void ExternalSubtitles::reset() noexcept {
    cancelPending();
    tracks.clear();
    resolvedTracks.clear();
    pendingSource = nullptr;
    activeSource = nullptr;
    ass.reset();
    cache.reset();
    requestHeaders.reset();
    selectedIndex = 0;
    selectionId = 0;
    phase = Phase::Waiting;
    platformEnabled = false;
}

void ExternalSubtitles::setTracks(std::vector<Track> prepared, int index, int selection) noexcept {
    tracks = std::move(prepared);
    selectedIndex = index > 0 && static_cast<size_t>(index) < tracks.size() ? index : 0;
    selectionId = selection;
}

void ExternalSubtitles::preload(std::shared_ptr<RequestHeaders const> const &headers, uint64_t expected) noexcept {
    try {
        TrackRequests requests;
        const auto add = [&](size_t index) {
            if (!tracks[index].url.empty()) {
                requests.emplace_back(index, tracks[index].url);
            }
        };
        if (selectedIndex > 0) {
            add(static_cast<size_t>(selectedIndex));
        }
        for (size_t index = 1; index < tracks.size(); ++index) {
            if (index != static_cast<size_t>(selectedIndex)) {
                add(index);
            }
        }
        if (!requests.empty()) {
            if (!client) client = winrt::Windows::Web::Http::HttpClient();
            cache = std::make_shared<SubtitleCache>(tracks.size());
            cache->prioritize(static_cast<size_t>(selectedIndex));
            requestHeaders = headers;
            launchDownloads(owner.shared_from_this(), std::move(requests), headers, expected);
        }
    } catch (...) {
        const auto error = to_hresult();
        for (auto &track : tracks) {
            if (!track.url.empty()) {
                track.error = error;
            }
        }
    }
}

winrt::fire_and_forget ExternalSubtitles::launchDownloads(std::shared_ptr<Player> self, TrackRequests requests,
    std::shared_ptr<RequestHeaders const> headers, uint64_t expected) {
    auto &subtitles = self->externalSubtitles;
    try {
        co_await winrt::resume_background();
    } catch (...) {
        const auto error = to_hresult();
        for (auto const &request : requests) {
            subtitles.completeDownload(expected, request.first, nullptr, error);
        }
        co_return;
    }
    for (auto &[index, url] : requests) {
        try {
            download(self, index, std::move(url), headers, expected);
        } catch (...) {
            subtitles.completeDownload(expected, index, nullptr, to_hresult());
        }
    }
}

bool ExternalSubtitles::current(uint64_t expected) const {
    return owner.current(expected) && SUCCEEDED(owner.failed);
}

bool ExternalSubtitles::preparing(uint64_t expected, int selection) const {
    return current(expected) && selectionId == selection && phase == Phase::Preparing;
}

HRESULT ExternalSubtitles::selectTrack(int index, int selection) noexcept {
    if (index < 0) return E_INVALIDARG;
    try {
        select(index, selection);
        return S_OK;
    } catch (...) {
        const auto error = to_hresult();
        finish(error);
        return error;
    }
}

void ExternalSubtitles::remove(TimedTextSource &value) {
    auto previous = std::exchange(value, nullptr);
    if (!previous || !owner.source) {
        return;
    }
    const auto sources = owner.source.ExternalTimedTextSources();
    uint32_t index;
    if (sources.IndexOf(previous, index)) {
        sources.RemoveAt(index);
    }
}

void ExternalSubtitles::setModes(std::vector<uint32_t> const &enabled) {
    const auto metadata = owner.item.TimedMetadataTracks();
    for (uint32_t i = 0; i < metadata.Size(); ++i) {
        const auto kind = metadata.GetAt(i).TimedMetadataKind();
        if (kind == TimedMetadataKind::Subtitle || kind == TimedMetadataKind::Caption || kind == TimedMetadataKind::ImageSubtitle) {
            metadata.SetPresentationMode(i, std::find(enabled.begin(), enabled.end(), i) != enabled.end()
                ? TimedMetadataTrackPresentationMode::PlatformPresented : TimedMetadataTrackPresentationMode::Disabled);
        }
    }
    if (!enabled.empty()) {
        ass.reset();
    }
    platformEnabled = !enabled.empty();
}
static TimedTextStyle createDefaultSubtitleStyle(TimedTextStyle const &original = nullptr) {
    auto style = TimedTextStyle();

    style.FontFamily(L"Arial");
    style.FontStyle(original ? original.FontStyle() : TimedTextFontStyle::Normal);
    style.FontSize(TimedTextDouble{100, TimedTextUnit::Percentage});
    style.FontWeight(original ? original.FontWeight() : TimedTextWeight::Normal);

    style.Foreground(winrt::Windows::UI::Colors::White());

    style.OutlineColor(winrt::Windows::UI::Color{0, 0, 0, 0});
    style.OutlineThickness(TimedTextDouble{0, TimedTextUnit::Percentage});

    style.Background(winrt::Windows::UI::Color{89, 0, 0, 0});
    style.IsBackgroundAlwaysShown(false);

    style.LineAlignment(TimedTextLineAlignment::Center);
    style.FlowDirection(original ? original.FlowDirection() : TimedTextFlowDirection::LeftToRight);

    if (original) {
        style.IsUnderlineEnabled(original.IsUnderlineEnabled());
        style.IsLineThroughEnabled(original.IsLineThroughEnabled());
        style.IsOverlineEnabled(original.IsOverlineEnabled());
    }

    return style;
}

static TimedTextRegion createDefaultSubtitleRegion() {
    auto region = TimedTextRegion();

    TimedTextSize extent{};
    extent.Unit = TimedTextUnit::Percentage;
    extent.Width = 90;
    extent.Height = 95;

    region.Extent(extent);

    TimedTextPoint position{};
    position.Unit = TimedTextUnit::Percentage;
    position.X = 5;
    position.Y = 0;

    region.Position(position);
    region.DisplayAlignment(TimedTextDisplayAlignment::After);
    region.Background(winrt::Windows::UI::Colors::Transparent());
    region.TextWrapping(TimedTextWrapping::Wrap);
    region.IsOverflowClipped(false);
    region.LineHeight(TimedTextDouble{115, TimedTextUnit::Percentage});

    return region;
}

static void styleSubtitles(TimedMetadataTrack const &track) {
    const auto region = createDefaultSubtitleRegion();
    for (auto const &value : track.Cues()) {
        auto cue = value.try_as<TimedTextCue>();
        if (!cue) {
            continue;
        }
        cue.CueStyle(createDefaultSubtitleStyle(cue.CueStyle()));
        cue.CueRegion(region);
        for (auto const &line : cue.Lines()) {
            for (auto const &format : line.Subformats()) {
                format.SubformatStyle(createDefaultSubtitleStyle(format.SubformatStyle()));
            }
        }
    }
}

void ExternalSubtitles::cancelTimer() noexcept {
    auto previous = std::exchange(timer, nullptr);
    try {
        if (previous) {
            cancelLater(nullptr, previous);
        }
    } catch (...) {
        cancel(previous);
    }
}

void ExternalSubtitles::finish(int result) noexcept {
    try {
        cancelTimer();
        phase = Phase::Finished;
        if (cache) {
            if (SUCCEEDED(result)) {
                cache->setActive(static_cast<size_t>(selectedIndex));
            }
            cache->prioritize(0);
        }
        owner.publishSubtitle(selectionId, selectedIndex, result);
    } catch (...) {
    }
}

void ExternalSubtitles::fail(uint64_t expected, int selection, HRESULT error) noexcept {
    try {
        std::lock_guard guard(owner.mutex);
        if (!current(expected) || selectionId != selection ||
            phase == Phase::Finished || (!timer && phase != Phase::Preparing)) {
            return;
        }
        owner.subscriptions.subtitleResolved.revoke();
        resolvedTracks.clear();
        try {
            remove(pendingSource);
        } catch (...) {
        }
        finish(error);
    } catch (...) {
    }
}

void ExternalSubtitles::commit() noexcept {
    try {
        if (resolvedTracks.empty() || !owner.item || !pendingSource) {
            return;
        }
        const auto metadata = owner.item.TimedMetadataTracks();
        std::vector<uint32_t> indices;
        for (auto const &track : resolvedTracks) {
            uint32_t index;
            if (!metadata.IndexOf(track, index)) {
                return;
            }
            indices.push_back(index);
        }
        resolvedTracks.clear();
        setModes(indices);
        remove(activeSource);
        activeSource = std::exchange(pendingSource, nullptr);
        finish(S_OK);
        Player::redraw(owner.shared_from_this(), owner.generation);
    } catch (...) {
        fail(owner.generation, selectionId, to_hresult());
    }
}

void ExternalSubtitles::start() {
    if (!owner.opened || selectedIndex <= 0 || phase != Phase::Waiting) {
        return;
    }
    if (static_cast<size_t>(selectedIndex) >= tracks.size()) {
        finish(E_INVALIDARG);
        return;
    }
    const auto index = static_cast<size_t>(selectedIndex);
    auto &track = tracks[index];
    if (track.url.empty()) {
        finish(E_INVALIDARG);
        return;
    }
    if (track.error == S_FALSE) {
        finish(subtitleEmpty);
        return;
    }
    if (track.error == E_PENDING) {
        return;
    }
    if (FAILED(track.error) && !retried && cache && requestHeaders && track.error != E_INVALIDARG &&
        track.error != subtitleInvalid && track.error != HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) && !httpStatus(track.error)) {
        retried = true;
        track.error = E_PENDING;
        try {
            launchDownloads(owner.shared_from_this(), {{index, track.url}}, requestHeaders, owner.generation);
        } catch (...) {
            track.error = to_hresult();
            finish(track.error);
        }
        return;
    }
    if (FAILED(track.error)) {
        finish(track.error);
        return;
    }
    phase = Phase::Preparing;
    prepare(owner.shared_from_this(), index, track.url, track.codePage, track.format, cache, owner.generation, selectionId);
}

void ExternalSubtitles::select(int index, int selection) {
    cancelTimer();
    selectedIndex = index;
    selectionId = selection;
    retried = false;
    if (cache) {
        cache->prioritize(static_cast<size_t>(selectedIndex));
    }
    phase = Phase::Waiting;
    owner.subscriptions.subtitleResolved.revoke();
    resolvedTracks.clear();
    remove(pendingSource);
    if (!owner.opened || !owner.item) {
        return;
    }
    if (selectedIndex == 0) {
        setModes({});
        remove(activeSource);
        ass.reset();
        finish(S_OK);
        Player::redraw(owner.shared_from_this(), owner.generation);
        return;
    }
    const auto weak = owner.weak_from_this();
    const auto expected = owner.generation;
    timer = ThreadPoolTimer::CreateTimer([weak, expected, selection](auto const &expired) noexcept {
        if (auto self = weak.lock()) {
            auto &subtitles = self->externalSubtitles;
            try {
                std::lock_guard guard(self->mutex);
                if (subtitles.current(expected) && subtitles.timer == expired &&
                    subtitles.selectionId == selection && subtitles.phase != Phase::Finished) {
                    subtitles.fail(expected, selection, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
                }
            } catch (...) {
                subtitles.fail(expected, selection, to_hresult());
            }
        }
    }, std::chrono::seconds(15));
    start();
}

winrt::fire_and_forget ExternalSubtitles::prepare(std::shared_ptr<Player> self, size_t index, hstring url, UINT codePage, SubtitleFormat format,
    std::shared_ptr<SubtitleCache> cache, uint64_t expected, int selection) {
    auto &subtitles = self->externalSubtitles;
    try {
        co_await winrt::resume_background();
        {
            std::lock_guard guard(self->mutex);
            if (!subtitles.preparing(expected, selection)) {
                co_return;
            }
        }
        const auto bytes = cache->read(index);
        cache.reset();
        if (!bytes) {
            std::lock_guard guard(self->mutex);
            if (subtitles.preparing(expected, selection)) {
                subtitles.phase = Phase::Waiting;
                subtitles.tracks[index].error = subtitleQuotaExceeded;
                subtitles.start();
            }
            co_return;
        }
        std::string converted;
        const auto text = subtitleText(bytes, codePage, converted);
        if (format == SubtitleFormat::Unknown) {
            const auto path = Uri(url).Path();
            const std::wstring_view name(path.c_str(), path.size());
            if (name.size() >= 4) {
                const auto extension = name.substr(name.size() - 4);
                if (equalsIgnoreCase(extension, L".ass") || equalsIgnoreCase(extension, L".ssa")) {
                    format = SubtitleFormat::Ass;
                }
            }
        }
        if (format == SubtitleFormat::Ass) {
            if (converted.empty()) {
                converted.assign(text);
            }
            auto renderer = std::make_shared<AssRenderer>(std::move(converted));
            std::lock_guard guard(self->mutex);
            if (!subtitles.preparing(expected, selection)) {
                co_return;
            }
            subtitles.setModes({});
            subtitles.remove(subtitles.activeSource);
            subtitles.ass = std::move(renderer);
            subtitles.finish(S_OK);
            Player::redraw(self, expected);
            co_return;
        }
        InMemoryRandomAccessStream stream;
        if (!converted.empty() && (format == SubtitleFormat::WebVtt || format == SubtitleFormat::Srt)) {
            const auto size = static_cast<uint32_t>(converted.size());
            Buffer utf8(size);
            std::memcpy(utf8.data(), converted.data(), size);
            utf8.Length(size);
            co_await stream.WriteAsync(utf8);
        } else {
            co_await stream.WriteAsync(bytes);
        }
        stream.Seek(0);
        {
            std::lock_guard guard(self->mutex);
            if (!subtitles.preparing(expected, selection)) {
                co_return;
            }
        }
        auto candidate = TimedTextSource::CreateFromStream(stream);
        const std::weak_ptr<Player> weak = self;
        auto resolved = candidate.Resolved(winrt::auto_revoke, [weak, expected, selection](auto const &, auto const &args) noexcept {
            if (auto owner = weak.lock()) {
                try {
                    resolve(owner, args, expected, selection);
                } catch (...) {
                    owner->externalSubtitles.fail(expected, selection, to_hresult());
                }
            }
        });
        std::lock_guard guard(self->mutex);
        if (!subtitles.preparing(expected, selection)) {
            co_return;
        }
        self->subscriptions.subtitleResolved = std::move(resolved);
        subtitles.pendingSource = candidate;
        self->source.ExternalTimedTextSources().Append(candidate);
    } catch (...) {
        subtitles.fail(expected, selection, to_hresult());
    }
}

winrt::fire_and_forget ExternalSubtitles::resolve(std::shared_ptr<Player> self,
    TimedTextSourceResolveResultEventArgs result, uint64_t expected, int selection) {
    auto &subtitles = self->externalSubtitles;
    try {
        co_await winrt::resume_background();
        {
            std::lock_guard guard(self->mutex);
            if (!subtitles.preparing(expected, selection)) {
                co_return;
            }
        }
        if (result.Error()) {
            subtitles.fail(expected, selection, subtitleInvalid);
            co_return;
        }
        std::vector<TimedMetadataTrack> tracks;
        for (auto const &track : result.Tracks()) {
            const auto kind = track.TimedMetadataKind();
            if (kind == TimedMetadataKind::Subtitle || kind == TimedMetadataKind::Caption || kind == TimedMetadataKind::ImageSubtitle) {
                styleSubtitles(track);
                tracks.push_back(track);
            }
        }
        std::lock_guard guard(self->mutex);
        if (!subtitles.preparing(expected, selection)) {
            co_return;
        }
        self->subscriptions.subtitleResolved.revoke();
        if (tracks.empty()) {
            subtitles.fail(expected, selection, subtitleInvalid);
            co_return;
        }
        subtitles.resolvedTracks = std::move(tracks);
        subtitles.commit();
    } catch (...) {
        subtitles.fail(expected, selection, to_hresult());
    }
}

winrt::fire_and_forget ExternalSubtitles::download(std::shared_ptr<Player> self, size_t index,
    hstring url, std::shared_ptr<RequestHeaders const> headers, uint64_t expected) {
    auto &subtitles = self->externalSubtitles;
    std::shared_ptr<SubtitleDownload> download;
    std::shared_ptr<SubtitleCache> cache;
    HRESULT error = S_OK;
    try {
        download = std::make_shared<SubtitleDownload>();
        {
            std::lock_guard guard(self->mutex);
            if (!subtitles.current(expected) || index >= subtitles.tracks.size()) {
                co_return;
            }
            auto &track = subtitles.tracks[index];
            if (track.download || track.error != E_PENDING || !subtitles.cache) {
                co_return;
            }
            cache = subtitles.cache;
            track.download = download;
        }
        download->start();

        using namespace winrt::Windows::Web::Http;
        HttpResponseScope connection;
        co_await winrt::resume_background();
        for (unsigned attempt = 0;; ++attempt) {
            HttpRequestMessage request(HttpMethod::Get(), Uri(url));
            const auto requestHeaders = request.Headers();
            for (auto const &[name, value] : *headers) {
                requestHeaders.TryAppendWithoutValidation(name, value);
            }

            download->check();
            const auto responseOperation = subtitles.client.SendRequestAsync(request, HttpCompletionOption::ResponseHeadersRead);
            download->watch(responseOperation.as<IAsyncInfo>());
            connection.response = co_await responseOperation;
            download->check();
            const auto delay = retryDelay(connection.response, attempt);
            if (!delay.count()) break;
            connection.response.Close();
            connection.response = nullptr;
            co_await winrt::resume_after(delay);
        }
        connection.response.EnsureSuccessStatusCode();

        const auto content = connection.response.Content();
        const auto type = content.Headers().ContentType();
        if (type) download->codePage = subtitleCodePage(type.CharSet());
        const auto length = content.Headers().ContentLength();
        const auto announced = length ? length.Value() : 0;
        if (announced > maxSubtitleBytes) {
            throw hresult_error(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
        }

        const auto streamOperation = content.ReadAsInputStreamAsync();
        download->watch(streamOperation.as<IAsyncInfo>());
        connection.stream = co_await streamOperation;
        download->check();

        cache->begin(index, download, static_cast<uint32_t>(announced));
        constexpr uint32_t chunkSize = 64 * 1024;
        Buffer scratch(chunkSize);
        SubtitleReader reader(download->codePage);
        uint32_t used = 0;
        while (true) {
            download->check();
            const auto count = std::min(chunkSize, maxSubtitleBytes - used + 1);
            scratch.Length(0);
            const auto read = connection.stream.ReadAsync(scratch, count, InputStreamOptions::Partial);
            download->watch(read.as<IAsyncInfo>());
            const auto chunk = co_await read;
            download->check();
            const auto size = chunk.Length();
            if (size > count || size > maxSubtitleBytes - used) {
                throw hresult_error(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
            }
            if (size == 0) {
                break;
            }
            cache->write(index, download, chunk.data(), size);
            reader.append(chunk.data(), size);
            used += size;
        }
        error = download->finish(reader.finish());
        download->format = reader.format();
    } catch (...) {
        error = to_hresult();
        if (download) {
            error = download->finish(error);
        }
    }

    if (cache) {
        error = cache->complete(index, download, error);
    }
    subtitles.completeDownload(expected, index, download, error);
}

void ExternalSubtitles::completeDownload(uint64_t expected, size_t index,
    std::shared_ptr<SubtitleDownload> const &download, HRESULT error) noexcept {
    int selection = -1;
    try {
        std::lock_guard guard(owner.mutex);
        if (!current(expected) || index >= tracks.size()) {
            return;
        }
        auto &track = tracks[index];
        if (track.download != download || (!download && track.error != E_PENDING)) {
            return;
        }
        if (download) {
            track.codePage = download->codePage;
            track.format = download->format;
        }
        track.download.reset();
        track.error = error;
        if (error == S_FALSE && std::all_of(tracks.begin() + 1, tracks.end(), [](Track const &entry) {
                return entry.error == S_FALSE;
            })) {
            owner.publishSubtitle(0, 0, S_FALSE);
        }
        if (owner.opened && static_cast<size_t>(selectedIndex) == index) {
            selection = selectionId;
            if (FAILED(error) && error != subtitleQuotaExceeded) {
                fail(expected, selection, error);
            } else {
                start();
            }
        }
    } catch (...) {
        if (selection >= 0) {
            fail(expected, selection, to_hresult());
        }
    }
}
}