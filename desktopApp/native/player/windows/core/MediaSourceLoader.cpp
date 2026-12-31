#include "MediaSourceLoader.h"
#include "HttpRangeStream.h"
#include "Player.h"
#include <winrt/Windows.Web.Http.Filters.h>

namespace shiki {

namespace {
using namespace winrt::Windows::Web::Http;
using namespace winrt::Windows::Web::Http::Filters;

struct OriginFilter : winrt::implements<OriginFilter, IHttpFilter, IClosable> {
    OriginFilter(Uri const &originUri, RequestHeaders const &values) : origin(originUri), headers(values) {
        inner.AllowAutoRedirect(false);
        inner.CookieUsageBehavior(HttpCookieUsageBehavior::NoCookies);
    }

    IAsyncOperationWithProgress<HttpResponseMessage, HttpProgress> SendRequestAsync(HttpRequestMessage const &request) {
        const auto target = request.RequestUri();
        if (target.SchemeName() == origin.SchemeName() && target.Host() == origin.Host() && target.Port() == origin.Port()) {
            const auto fields = request.Headers();
            for (auto const &[name, value] : headers) {
                if (!fields.TryAppendWithoutValidation(name, value)) throw hresult_invalid_argument();
            }
        }
        return inner.SendRequestAsync(request);
    }

    void Close() { inner.Close(); }

private:
    Uri origin;
    RequestHeaders headers;
    HttpBaseProtocolFilter inner;
};
}

MediaSourceLoader::MediaSourceLoader(LoadOptions const &options)
    : uri(to_hstring(options.url)), format(options.format) {
    if (format == StreamFormat::Auto) detect();
    for (int i = 0; i < options.headerCount; ++i) {
        const auto &entry = options.headers[i];
        const auto key = to_hstring(entry.name);
        const std::wstring_view name(key.c_str(), key.size());
        if (equalsIgnoreCase(name, L"host") || equalsIgnoreCase(name, L"connection") ||
            equalsIgnoreCase(name, L"range") || equalsIgnoreCase(name, L"content-length") ||
            equalsIgnoreCase(name, L"accept-encoding") || equalsIgnoreCase(name, L"proxy-authorization")) continue;
        if (equalsIgnoreCase(name, L"origin") || equalsIgnoreCase(name, L"referer") ||
            equalsIgnoreCase(name, L"user-agent")) {
            headers->emplace_back(key, to_hstring(entry.value));
        } else {
            scoped.emplace_back(key, to_hstring(entry.value));
        }
    }
}

bool MediaSourceLoader::adaptive() const {
    return format == StreamFormat::Hls || format == StreamFormat::Dash ||
        (format == StreamFormat::Auto && (!headers->empty() || !scoped.empty()));
}

winrt::Windows::Web::Http::HttpClient MediaSourceLoader::client() const {
    using winrt::Windows::Web::Http::HttpClient;
    HttpClient result = scoped.empty() ? HttpClient{} : HttpClient{winrt::make<OriginFilter>(uri, scoped)};
    const auto defaults = result.DefaultRequestHeaders();
    if (!defaults.TryAppendWithoutValidation(L"Accept-Encoding", L"identity")) throw hresult_invalid_argument();
    for (auto const &[name, value] : *headers) {
        if (!defaults.TryAppendWithoutValidation(name, value)) throw hresult_invalid_argument();
    }
    return result;
}

void MediaSourceLoader::detect() {
    const auto path = uri.Path();
    const std::wstring_view value(path.c_str(), path.size());
    const auto dot = value.rfind(L'.');
    if (dot == std::wstring_view::npos) return;
    const auto extension = value.substr(dot);
    if (equalsIgnoreCase(extension, L".mpd")) format = StreamFormat::Dash;
    else if (equalsIgnoreCase(extension, L".m3u8") || equalsIgnoreCase(extension, L".m3u")) format = StreamFormat::Hls;
    else {
        if (equalsIgnoreCase(extension, L".webm")) mime = L"video/webm";
        else if (equalsIgnoreCase(extension, L".mkv")) mime = L"video/x-matroska";
        else if (equalsIgnoreCase(extension, L".mov")) mime = L"video/quicktime";
        else if (!equalsIgnoreCase(extension, L".mp4")) return;
        format = StreamFormat::File;
    }
}

winrt::fire_and_forget MediaSourceLoader::load(std::weak_ptr<Player> owner, MediaSourceLoader request, uint64_t expected) {
    bool openingNetwork = false;
    try {
        MtaLifetime lifetime;
        co_await winrt::resume_background();
        const auto update = [&owner, expected](IAsyncInfo const &operation) -> std::shared_ptr<Player> {
            if (auto player = owner.lock()) {
                std::lock_guard guard(player->mutex);
                if (player->current(expected) && SUCCEEDED(player->failed)) {
                    player->loading = operation;
                    return player;
                }
            }
            if (operation) operation.Cancel();
            return {};
        };
        auto self = update(nullptr);
        if (!self) co_return;
        const auto &uri = request.uri;
        AdaptiveMediaSource stream{nullptr};
        const bool adaptive = request.adaptive();
        const bool withHeaders = !request.headers->empty() || !request.scoped.empty();
        const auto scheme = uri.SchemeName();
        const bool remote = scheme == L"https" || scheme == L"http";
        winrt::Windows::Web::Http::HttpClient client{nullptr};
        if (adaptive || (remote && withHeaders)) {
            openingNetwork = true;
            client = request.client();
            std::lock_guard guard(self->mutex);
            if (!self->current(expected) || FAILED(self->failed)) co_return;
            self->mediaClient = client;
        }
        if (adaptive) {
            AdaptiveMediaSourceCreationResult result{nullptr};
            for (unsigned attempt = 0;; ++attempt) {
                if (attempt && !update(nullptr)) co_return;
                const auto operation = AdaptiveMediaSource::CreateFromUriAsync(uri, client);
                if (!update(operation.as<IAsyncInfo>())) co_return;
                self.reset();
                result = co_await operation;
                self = update(nullptr);
                if (!self) co_return;
                if (result.Status() != AdaptiveMediaSourceCreationStatus::ManifestDownloadFailure) break;
                const auto delay = retryDelay(result.HttpResponseMessage(), attempt);
                if (!delay.count()) break;
                result = nullptr;
                self.reset();
                co_await winrt::resume_after(delay);
            }
            if (result.Status() == AdaptiveMediaSourceCreationStatus::Success) {
                stream = result.MediaSource();
            } else {
                const auto response = result.HttpResponseMessage();
                const int status = response ? static_cast<int>(response.StatusCode()) : 0;
                const auto error = result.ExtendedError();
                const bool network = status >= 400 || result.Status() == AdaptiveMediaSourceCreationStatus::ManifestDownloadFailure;
                const bool file = result.Status() == AdaptiveMediaSourceCreationStatus::UnsupportedManifestContentType ||
                    result.Status() == AdaptiveMediaSourceCreationStatus::ManifestParseFailure;
                if (network || request.format != StreamFormat::Auto || !file) {
                    const auto category = network ? MediaPlayerError::NetworkError : MediaPlayerError::SourceNotSupported;
                    self->reportError(error.value, expected, category, status);
                    co_return;
                }
            }
        }

        std::shared_ptr<RangeCache> cache;
        MediaSource source{nullptr};
        if (stream) {
            source = MediaSource::CreateFromAdaptiveMediaSource(stream);
        } else if (remote && withHeaders) {
            cache = std::make_shared<RangeCache>();
            const auto operation = HttpRangeStream::open(uri, client, cache);
            if (!update(operation.as<IAsyncInfo>())) co_return;
            self.reset();
            const auto input = co_await operation;
            self = update(nullptr);
            if (!self) co_return;
            const std::wstring_view type(cache->mime.c_str(), cache->mime.size());
            if (type.size() > 6 && equalsIgnoreCase(type.substr(0, 6), L"video/")) request.mime = cache->mime;
            source = MediaSource::CreateFromStream(input, request.mime);
        } else {
            source = MediaSource::CreateFromUri(uri);
        }
        openingNetwork = false;
        std::unique_lock guard(self->mutex);
        if (!self->current(expected) || FAILED(self->failed)) {
            guard.unlock();
            source.Close();
            co_return;
        }
        self->rangeCache = std::move(cache);
        self->externalSubtitles.preload(request.headers, expected);
        self->attach(source, stream, expected);
        const auto player = self->media;
        const auto item = self->item;
        guard.unlock();
        player.Source(item);
        guard.lock();
        if (self->current(expected)) self->sourceAssigned = true;
    } catch (...) {
        const auto category = openingNetwork ? MediaPlayerError::NetworkError : MediaPlayerError::Unknown;
        if (auto self = owner.lock()) self->reportError(to_hresult(), expected, category);
    }
}
}