#include <algorithm>
#include <ass.h>
#include <atomic>
#include <chrono>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <d3d11_4.h>
#include <dxgi.h>
#include <filesystem>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <windows.h>
#include <combaseapi.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Media.Core.h>
#include <winrt/Windows.Media.Playback.h>
#include <winrt/Windows.Media.Streaming.Adaptive.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.System.Threading.h>
#include <winrt/Windows.Web.Http.Headers.h>
#include <winrt/Windows.Web.Http.h>
#include <winrt/base.h>

using namespace winrt;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Media::Core;
using namespace winrt::Windows::Media::Playback;
using namespace winrt::Windows::Media::Streaming::Adaptive;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;
using namespace winrt::Windows::Storage::Streams;

class AssRenderer {
    struct Api {
        HMODULE module = nullptr;
        decltype(&ass_library_init) libraryInit = nullptr;
        decltype(&ass_library_done) libraryDone = nullptr;
        decltype(&ass_set_message_cb) setMessageCallback = nullptr;
        decltype(&ass_set_extract_fonts) setExtractFonts = nullptr;
        decltype(&ass_renderer_init) rendererInit = nullptr;
        decltype(&ass_renderer_done) rendererDone = nullptr;
        decltype(&ass_read_memory) readMemory = nullptr;
        decltype(&ass_free_track) freeTrack = nullptr;
        decltype(&ass_set_fonts) setFonts = nullptr;
        decltype(&ass_set_frame_size) setFrameSize = nullptr;
        decltype(&ass_set_storage_size) setStorageSize = nullptr;
        decltype(&ass_render_frame) renderFrame = nullptr;

        template <typename T> T function(char const *name) {
            auto address = GetProcAddress(module, name);
            if (!address) {
                throw std::runtime_error("Missing libass function!");
            }
            return reinterpret_cast<T>(address);
        }

        static void quiet(int, char const *, va_list, void *) {}

        Api() {
            HMODULE owner = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(&quiet), &owner)) {
                throw std::runtime_error("Player module unavailable!");
            }
            std::vector<wchar_t> path(32768);
            const auto length =
                GetModuleFileNameW(owner, path.data(), static_cast<DWORD>(path.size()));
            if (length == 0 || length >= path.size()) {
                throw std::runtime_error("Player module path unavailable!");
            }
            const auto library = std::filesystem::path(path.data()).parent_path() / L"libass" / L"libass-9.dll";
            module = LoadLibraryExW(library.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);

            if (!module) {
                throw std::runtime_error("libass unavailable!");
            }

            try {
                libraryInit = function<decltype(libraryInit)>("ass_library_init");
                libraryDone = function<decltype(libraryDone)>("ass_library_done");
                setMessageCallback = function<decltype(setMessageCallback)>("ass_set_message_cb");
                setExtractFonts = function<decltype(setExtractFonts)>("ass_set_extract_fonts");
                rendererInit = function<decltype(rendererInit)>("ass_renderer_init");
                rendererDone = function<decltype(rendererDone)>("ass_renderer_done");
                readMemory = function<decltype(readMemory)>("ass_read_memory");
                freeTrack = function<decltype(freeTrack)>("ass_free_track");
                setFonts = function<decltype(setFonts)>("ass_set_fonts");
                setFrameSize = function<decltype(setFrameSize)>("ass_set_frame_size");
                setStorageSize = function<decltype(setStorageSize)>("ass_set_storage_size");
                renderFrame = function<decltype(renderFrame)>("ass_render_frame");
            } catch (...) {
                FreeLibrary(module);
                throw;
            }
        }

        ~Api() {
            FreeLibrary(module);
        }

        Api(Api const &) = delete;
        Api &operator=(Api const &) = delete;
    };

    Api api;
    ASS_Library *library = nullptr;
    ASS_Renderer *renderer = nullptr;
    ASS_Track *track = nullptr;

    void reset() noexcept {
        if (track) {
            api.freeTrack(track);
            track = nullptr;
        }
        if (renderer) {
            api.rendererDone(renderer);
            renderer = nullptr;
        }
        if (library) {
            api.libraryDone(library);
            library = nullptr;
        }
    }

public:
    explicit AssRenderer(std::string content) {
        try {
            library = api.libraryInit();
            if (!library) {
                throw std::runtime_error("libass initialization failed!");
            }
            api.setMessageCallback(library, &Api::quiet, nullptr);
            api.setExtractFonts(library, 1);
            renderer = api.rendererInit(library);
            if (!renderer) {
                throw std::runtime_error("libass renderer initialization failed!");
            }
            char encoding[] = "UTF-8";
            track = api.readMemory(library, content.data(), content.size(), encoding);
            if (!track) {
                throw hresult_invalid_argument();
            }

            char fontFamily[] = "Arial";
            api.setFonts(renderer, nullptr, fontFamily, ASS_FONTPROVIDER_DIRECTWRITE, nullptr, 1);
        } catch (...) {
            reset();
            throw;
        }
    }

    ~AssRenderer() {
        reset();
    }

    AssRenderer(AssRenderer const &) = delete;
    AssRenderer &operator=(AssRenderer const &) = delete;

    void render(uint8_t *pixels, int width, int height, int sourceWidth, int sourceHeight, int64_t time) {
        api.setFrameSize(renderer, width, height);
        api.setStorageSize(renderer, sourceWidth, sourceHeight);

        int changed = 0;
        for (auto image = api.renderFrame(renderer, track, time, &changed); image; image = image->next) {
            if (!image->bitmap || image->w <= 0 || image->h <= 0 || image->stride < image->w) {
                continue;
            }
            const auto opacity = 255 - (image->color & 255);
            const uint32_t color[] = {(image->color >> 8) & 255, (image->color >> 16) & 255,
                                      (image->color >> 24) & 255};
            const int left = std::max(0, -image->dst_x);
            const int top = std::max(0, -image->dst_y);
            const int right = std::min(image->w, width - image->dst_x);
            const int bottom = std::min(image->h, height - image->dst_y);
            if (right <= left || bottom <= top) {
                continue;
            }
            for (int y = top; y < bottom; ++y) {
                auto mask = image->bitmap + static_cast<size_t>(y) * image->stride;
                auto row =
                    pixels +
                    (static_cast<size_t>(y + image->dst_y) * width + image->dst_x + left) * 4;
                for (int x = left; x < right; ++x, row += 4) {
                    const auto alpha = (mask[x] * opacity + 127) / 255;
                    for (int channel = 0; channel < 3; ++channel) {
                        row[channel] = static_cast<uint8_t>(
                            (color[channel] * alpha + row[channel] * (255 - alpha) + 127) / 255);
                    }
                }
            }
        }
    }
};

struct PlayerStatus {
    int32_t opened;
    int32_t error;
    int32_t ended;
    int32_t playbackState;
    double position;
    double duration;
    int32_t width;
    int32_t height;
    double buffered;
};

static_assert(sizeof(PlayerStatus) == 48 && alignof(PlayerStatus) == 8);
static_assert(offsetof(PlayerStatus, opened) == 0);
static_assert(offsetof(PlayerStatus, error) == 4);
static_assert(offsetof(PlayerStatus, ended) == 8);
static_assert(offsetof(PlayerStatus, playbackState) == 12);
static_assert(offsetof(PlayerStatus, position) == 16);
static_assert(offsetof(PlayerStatus, duration) == 24);
static_assert(offsetof(PlayerStatus, width) == 32);
static_assert(offsetof(PlayerStatus, height) == 36);
static_assert(offsetof(PlayerStatus, buffered) == 40);
constexpr uint32_t maxSubtitleBytes = 32 * 1024 * 1024;
constexpr uint32_t maxSubtitleCacheBytes = 128 * 1024 * 1024;
constexpr HRESULT subtitleQuotaExceeded = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);

template <typename T>
static void cancel(T &operation) noexcept {
    auto previous = std::exchange(operation, nullptr);
    if (previous) {
        try {
            previous.Cancel();
        } catch (...) {
        }
    }
}

class MtaLifetime {
public:
    MtaLifetime() {
        check_hresult(CoIncrementMTAUsage(&cookie));
    }

    ~MtaLifetime() {
        CoDecrementMTAUsage(cookie);
    }

    MtaLifetime(MtaLifetime const &) = delete;
    MtaLifetime &operator=(MtaLifetime const &) = delete;

private:
    CO_MTA_USAGE_COOKIE cookie = nullptr;
};

using SubtitleTimer = winrt::Windows::System::Threading::ThreadPoolTimer;
using SubtitleHeaders = std::vector<std::pair<hstring, hstring>>;

static bool equalsIgnoreCase(std::wstring_view left, std::wstring_view right) noexcept {
    return left.size() == right.size() &&
        CompareStringOrdinal(left.data(), static_cast<int>(left.size()),
            right.data(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

static winrt::fire_and_forget cancelLater(IAsyncInfo operation, SubtitleTimer timer) {
    try {
        MtaLifetime mta;
        co_await winrt::resume_background();
        cancel(timer);
        cancel(operation);
    } catch (...) {
        cancel(timer);
        cancel(operation);
    }
}

class SubtitleDownload : public std::enable_shared_from_this<SubtitleDownload> {
public:
    ~SubtitleDownload() {
        finish(E_ABORT);
    }

    void start() {
        check();
        const auto weak = weak_from_this();
        SubtitleTimer next{nullptr};
        try {
            next = SubtitleTimer::CreateTimer([weak](auto const &) noexcept {
                if (auto self = weak.lock()) {
                    self->finish(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
                }
            }, std::chrono::seconds(15));
            {
                std::lock_guard guard(mutex);
                if (!finished) {
                    timer = std::exchange(next, nullptr);
                }
            }
        } catch (...) {
            cancel(next);
            throw;
        }
        cancel(next);
        check();
    }

    void watch(IAsyncInfo value) {
        IAsyncInfo previous{nullptr};
        HRESULT error;
        {
            std::lock_guard guard(mutex);
            error = finished ? (FAILED(result) ? result : E_ABORT) : S_OK;
            if (SUCCEEDED(error)) {
                previous = std::exchange(operation, value);
            }
        }
        if (FAILED(error)) {
            cancel(value);
            throw hresult_error(error);
        }
    }

    void check() {
        HRESULT error;
        {
            std::lock_guard guard(mutex);
            error = result;
            if (!finished && std::chrono::steady_clock::now() >= deadline) {
                error = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            }
        }
        if (FAILED(error)) {
            finish(error);
            throw hresult_error(error);
        }
    }

    HRESULT finish(HRESULT error) noexcept {
        IAsyncInfo pending{nullptr};
        SubtitleTimer timeout{nullptr};
        try {
            {
                std::lock_guard guard(mutex);
                if (finished) {
                    return result;
                }
                if (SUCCEEDED(error) && std::chrono::steady_clock::now() >= deadline) {
                    error = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
                }
                finished = true;
                result = error;
                pending = std::exchange(operation, nullptr);
                timeout = std::exchange(timer, nullptr);
            }
            if (SUCCEEDED(error)) {
                pending = nullptr;
            }
            if (pending || timeout) {
                cancelLater(pending, timeout);
            }
        } catch (...) {
            cancel(timeout);
            cancel(pending);
            return E_FAIL;
        }
        return error;
    }

private:
    std::mutex mutex;
    IAsyncInfo operation{nullptr};
    SubtitleTimer timer{nullptr};
    std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(15);
    HRESULT result = S_OK;
    bool finished = false;
};

class SubtitleCache {
public:
    explicit SubtitleCache(size_t count) : entries(count) {}

    void prioritize(size_t index) noexcept { selected.store(index); }
    void setActive(size_t index) noexcept { active.store(index); }

    void begin(size_t index, std::shared_ptr<SubtitleDownload> const &download, uint32_t announced) {
        std::lock_guard guard(mutex);
        download->check();
        makeSpace(index, announced);
        auto &entry = entries[index];
        entry.file = createFile();
        entry.download = download;
    }

    void write(size_t index, std::shared_ptr<SubtitleDownload> const &download, uint8_t const *data, uint32_t size) {
        std::lock_guard guard(mutex);
        download->check();
        auto &entry = entries[index];
        if (!entry.file || entry.download.lock() != download) {
            throw hresult_error(subtitleQuotaExceeded);
        }
        if (size > maxSubtitleBytes - entry.bytes) {
            throw hresult_invalid_argument();
        }
        makeSpace(index, size);
        entry.bytes += size;
        used += size;
        DWORD written = 0;
        check_bool(WriteFile(entry.file.get(), data, size, &written, nullptr));
        if (written != size) {
            throw hresult_error(HRESULT_FROM_WIN32(ERROR_WRITE_FAULT));
        }
    }

    HRESULT complete(size_t index, std::shared_ptr<SubtitleDownload> const &download, HRESULT result) noexcept {
        try {
            std::lock_guard guard(mutex);
            auto &entry = entries[index];
            if (!entry.file || entry.download.lock() != download) {
                return FAILED(result) ? result : subtitleQuotaExceeded;
            }
            if (FAILED(result)) {
                discard(entry);
            } else {
                entry.download.reset();
                entry.ready = true;
                entry.lastUsed = ++clock;
            }
            return result;
        } catch (...) {
            return to_hresult();
        }
    }

    IBuffer read(size_t index) {
        std::lock_guard guard(mutex);
        auto &entry = entries[index];
        if (!entry.ready) {
            return nullptr;
        }
        check_bool(SetFilePointerEx(entry.file.get(), LARGE_INTEGER{}, nullptr, FILE_BEGIN));
        Buffer bytes(entry.bytes);
        uint32_t offset = 0;
        while (offset < entry.bytes) {
            DWORD size = 0;
            check_bool(ReadFile(entry.file.get(), bytes.data() + offset, entry.bytes - offset, &size, nullptr));
            if (size == 0) {
                throw hresult_error(HRESULT_FROM_WIN32(ERROR_HANDLE_EOF));
            }
            offset += size;
        }
        bytes.Length(offset);
        entry.lastUsed = ++clock;
        return bytes;
    }

private:
    struct Entry {
        winrt::handle file;
        std::weak_ptr<SubtitleDownload> download;
        uint32_t bytes = 0;
        uint64_t lastUsed = 0;
        bool ready = false;
    };

    static winrt::handle createFile() {
        wchar_t directory[MAX_PATH + 1]{};
        const auto length = GetTempPathW(static_cast<DWORD>(std::size(directory)), directory);
        if (length == 0) {
            throw_last_error();
        }
        if (length >= std::size(directory)) {
            throw hresult_error(HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE));
        }
        GUID id{};
        check_hresult(CoCreateGuid(&id));
        wchar_t name[39]{};
        if (!StringFromGUID2(id, name, static_cast<int>(std::size(name)))) {
            throw hresult_error(E_FAIL);
        }
        const auto path = std::wstring(directory, length) + L"shiki-subtitle-" + name + L".tmp";
        const auto file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            throw_last_error();
        }
        return winrt::handle(file);
    }

    void discard(Entry &entry) noexcept {
        const auto bytes = entry.bytes;
        entry = {};
        used -= bytes;
    }

    void makeSpace(size_t index, uint32_t size) {
        if (size == 0) {
            return;
        }
        const auto priority = selected.load();
        if (index != priority) {
            uint32_t reserve = 0;
            if (priority > 0 && !entries[priority].ready) {
                reserve = maxSubtitleBytes - entries[priority].bytes;
            }
            if (size + reserve > maxSubtitleCacheBytes - used) {
                throw hresult_error(subtitleQuotaExceeded);
            }
            return;
        }

        while (size > maxSubtitleCacheBytes - used) {
            const auto displayed = active.load();
            const auto requested = selected.load();
            Entry *ready = nullptr;
            Entry *partial = nullptr;
            for (size_t i = 1; i < entries.size(); ++i) {
                auto &entry = entries[i];
                if (i == index || i == displayed || i == requested || !entry.file || entry.bytes == 0) {
                    continue;
                }
                if (entry.ready) {
                    if (!ready || entry.lastUsed < ready->lastUsed) {
                        ready = &entry;
                    }
                } else if (!partial) {
                    partial = &entry;
                }
            }
            if (ready) {
                discard(*ready);
            } else if (partial) {
                if (auto download = partial->download.lock()) {
                    download->finish(subtitleQuotaExceeded);
                }
                discard(*partial);
            } else {
                throw hresult_error(subtitleQuotaExceeded);
            }
        }
    }

    std::mutex mutex;
    std::vector<Entry> entries;
    std::atomic<size_t> selected{0};
    std::atomic<size_t> active{0};
    uint32_t used = 0;
    uint64_t clock = 0;
};

struct SubtitleResponse {
    winrt::Windows::Web::Http::HttpResponseMessage response{nullptr};
    IInputStream stream{nullptr};

    ~SubtitleResponse() {
        try {
            if (stream) {
                stream.Close();
            }
        } catch (...) {
        }
        try {
            if (response) {
                response.Close();
            }
        } catch (...) {
        }
    }
};

class FrameOutput {
public:
    FrameOutput() {
        auto result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
            nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put());
        if (FAILED(result)) {
            device = nullptr;
            context = nullptr;
            check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                device.put(), nullptr, context.put()));
        }
        context.as<ID3D11Multithread>()->SetMultithreadProtected(TRUE);
    }

    bool resize(int newWidth, int newHeight, bool zoom) noexcept {
        newWidth = std::min(newWidth, 8192);
        newHeight = std::min(newHeight, 8192);
        if (viewportWidth == newWidth && viewportHeight == newHeight && zoomed == zoom) {
            return false;
        }
        viewportWidth = newWidth;
        viewportHeight = newHeight;
        zoomed = zoom;
        return true;
    }

    void reset() noexcept {
        std::vector<uint8_t>().swap(subtitlePixels);
        surface = nullptr;
        texture = nullptr;
        staging = nullptr;
        width = height = 0;
    }

    void copyFrame(MediaPlayer const &sender, bool platformSubtitles, std::shared_ptr<AssRenderer> const &ass, auto const &emit) {
        if (rendering) {
            return;
        }
        rendering = true;
        const RenderScope scope{rendering};

        const auto playback = sender.PlaybackSession();
        const int naturalWidth = static_cast<int>(playback.NaturalVideoWidth());
        const int naturalHeight = static_cast<int>(playback.NaturalVideoHeight());
        if (naturalWidth <= 0 || naturalHeight <= 0 || naturalWidth > 8192 || naturalHeight > 8192) {
            return;
        }
        const double horizontal = static_cast<double>(viewportWidth) / naturalWidth;
        const double vertical = static_cast<double>(viewportHeight) / naturalHeight;
        const double scale = std::min(1.0, zoomed ? std::max(horizontal, vertical) : std::min(horizontal, vertical));
        ensureTextures(std::max(1, static_cast<int>(std::round(naturalWidth * scale))),
            std::max(1, static_cast<int>(std::round(naturalHeight * scale))));

        sender.CopyFrameToVideoSurface(surface);
        if (platformSubtitles) {
            sender.RenderSubtitlesToSurface(surface, Rect{0, 0, static_cast<float>(width), static_cast<float>(height)});
        }
        context->CopyResource(staging.get(), texture.get());
        if (!ass) {
            if (!subtitlePixels.empty()) {
                std::vector<uint8_t>().swap(subtitlePixels);
            }
            const MappedFrame frame{*context.get(), *staging.get()};
            emit(static_cast<uint8_t const *>(frame.data.pData), width, height, static_cast<int>(frame.data.RowPitch));
            return;
        }

        const int rowBytes = width * 4;
        subtitlePixels.resize(static_cast<size_t>(rowBytes) * height);
        {
            const MappedFrame frame{*context.get(), *staging.get()};
            const auto pixels = static_cast<uint8_t const *>(frame.data.pData);
            for (int row = 0; row < height; ++row) {
                std::memcpy(subtitlePixels.data() + static_cast<size_t>(row) * rowBytes,
                    pixels + static_cast<size_t>(row) * frame.data.RowPitch, rowBytes);
            }
        }
        ass->render(subtitlePixels.data(), width, height, naturalWidth, naturalHeight, playback.Position().count() / 10000);
        emit(subtitlePixels.data(), width, height, rowBytes);
    }

private:
    struct RenderScope {
        bool &rendering;
        ~RenderScope() { rendering = false; }
    };

    struct MappedFrame {
        ID3D11DeviceContext &context;
        ID3D11Texture2D &texture;
        D3D11_MAPPED_SUBRESOURCE data{};

        MappedFrame(ID3D11DeviceContext &deviceContext, ID3D11Texture2D &stagingTexture)
            : context(deviceContext), texture(stagingTexture) {
            check_hresult(context.Map(&texture, 0, D3D11_MAP_READ, 0, &data));
        }

        ~MappedFrame() { context.Unmap(&texture, 0); }
        MappedFrame(MappedFrame const &) = delete;
        MappedFrame &operator=(MappedFrame const &) = delete;
    };

    void ensureTextures(int w, int h) {
        if (texture && width == w && height == h) {
            return;
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        com_ptr<ID3D11Texture2D> nextTexture, nextStaging;
        check_hresult(device->CreateTexture2D(&desc, nullptr, nextTexture.put()));
        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check_hresult(device->CreateTexture2D(&desc, nullptr, nextStaging.put()));
        com_ptr<::IInspectable> inspectable;
        check_hresult(::CreateDirect3D11SurfaceFromDXGISurface(nextTexture.as<IDXGISurface>().get(), inspectable.put()));
        auto nextSurface = inspectable.as<IDirect3DSurface>();
        surface = std::move(nextSurface);
        texture = std::move(nextTexture);
        staging = std::move(nextStaging);
        width = w;
        height = h;
    }

    int viewportWidth = 1920;
    int viewportHeight = 1080;
    int width = 0;
    int height = 0;
    bool zoomed = false;
    bool rendering = false;
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11Texture2D> texture;
    com_ptr<ID3D11Texture2D> staging;
    IDirect3DSurface surface{nullptr};
    std::vector<uint8_t> subtitlePixels;
};

struct RetiredMedia {
    MediaPlayer value{nullptr};

    RetiredMedia() = default;
    RetiredMedia(RetiredMedia const &) = delete;
    RetiredMedia &operator=(RetiredMedia const &) = delete;

    ~RetiredMedia() {
        try {
            if (value) {
                value.Close();
            }
        } catch (...) {
        }
    }
};

class Player;

class ExternalSubtitles {
    struct Track {
        hstring url;
        HRESULT error = E_PENDING;
        std::shared_ptr<SubtitleDownload> download;
    };

public:
    explicit ExternalSubtitles(Player &player) : owner(player) {}

    static std::vector<Track> readTracks(char const *json);
    static std::shared_ptr<SubtitleHeaders const> readHeaders(char const *json);
    void reset() noexcept;
    void cancelPending() noexcept;
    void setTracks(std::vector<Track> tracks, int index, int selection) noexcept;
    void preload(std::shared_ptr<SubtitleHeaders const> const &headers, uint64_t expected) noexcept;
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
        std::shared_ptr<SubtitleHeaders const> headers, uint64_t expected);
    void completeDownload(uint64_t expected, size_t index, std::shared_ptr<SubtitleDownload> const &download,
        HRESULT error) noexcept;
    static winrt::fire_and_forget download(std::shared_ptr<Player> self, size_t index, hstring url,
        std::shared_ptr<SubtitleHeaders const> headers, uint64_t expected);
    static winrt::fire_and_forget prepare(std::shared_ptr<Player> self, size_t index, hstring url,
        std::shared_ptr<SubtitleCache> cache, uint64_t expected, int selection);
    static winrt::fire_and_forget resolve(std::shared_ptr<Player> self,
        TimedTextSourceResolveResultEventArgs result, uint64_t expected, int selection);

    Player &owner;
    const winrt::Windows::Web::Http::HttpClient client;
    std::vector<Track> tracks;
    std::shared_ptr<SubtitleCache> cache;
    std::shared_ptr<SubtitleHeaders const> requestHeaders;
    int selectedIndex = 0;
    int selectionId = 0;
    int preparingSelection = -1;
    int finishedSelection = -1;
    bool platformEnabled = false;
    SubtitleTimer timer{nullptr};
    TimedTextSource activeSource{nullptr};
    TimedTextSource pendingSource{nullptr};
    std::vector<TimedMetadataTrack> resolvedTracks;
    std::shared_ptr<AssRenderer> ass;
};

class Player : public std::enable_shared_from_this<Player> {
public:
    using StateCallback = void (*)(int64_t, PlayerStatus const *);
    using FrameCallback = void (*)(int64_t, uint8_t const *, int, int, int);
    using SubtitleCallback = void (*)(int64_t, int, int, int);
    using ErrorCallback = void (*)(int64_t, int);

    void setCallbacks(StateCallback state, FrameCallback frame, SubtitleCallback subtitle, ErrorCallback error);
    void close() noexcept;
    int load(char const *url, char const *headers, char const *tracks, int audio,
        int selectedIndex, int selection, int64_t request, double initialPosition,
        double initialVolume, double initialSpeed) noexcept;
    int control(int command, double value) noexcept;
    int resize(int width, int height, bool value) noexcept;
    int subtitle(int index, int selection) noexcept;

private:
    friend class ExternalSubtitles;

    enum class Command {
        Play = 0,
        Pause = 1,
        SetVolume = 2,
        SetSpeed = 3,
        Seek = 4,
        SelectAudio = 5
    };

    using Timer = winrt::Windows::System::Threading::ThreadPoolTimer;

    MtaLifetime mta;
    std::recursive_mutex mutex;
    FrameOutput frameOutput;
    ExternalSubtitles externalSubtitles{*this};
    StateCallback stateCallback = nullptr;
    FrameCallback frameCallback = nullptr;
    SubtitleCallback subtitleCallback = nullptr;
    ErrorCallback errorCallback = nullptr;
    uint64_t generation = 0;
    int64_t requestId = 0;
    bool closed = false;
    bool opened = false;
    bool ended = false;
    HRESULT failed = S_OK;
    bool toPlay = true;
    double volume = 1;
    double speed = 1;
    std::optional<double> position;
    int requestedAudioIndex = -1;
    MediaPlayer media{nullptr};
    MediaPlaybackItem item{nullptr};
    MediaSource source{nullptr};
    IAsyncOperation<AdaptiveMediaSourceCreationResult> loading{nullptr};
    Timer loadTimer{nullptr};

    bool current(uint64_t expected) const {
        return !closed && generation == expected;
    }

    void reportError(HRESULT error, uint64_t expected) noexcept {
        try {
            std::lock_guard guard(mutex);
            if (!current(expected) || FAILED(failed)) {
                return;
            }
            failed = error;
            cancel(loadTimer);
            cancel(loading);
            externalSubtitles.cancelPending();
            if (errorCallback) {
                errorCallback(requestId, error);
            }
        } catch (...) {
        }
    }

    void publishSubtitle(int selection, int index, int result) {
        if (!closed && subtitleCallback) {
            subtitleCallback(requestId, selection, index, result);
        }
    }

    void publishState(uint64_t expected) noexcept {
        try {
            if (!current(expected)) {
                return;
            }
            PlayerStatus status{};
            status.opened = opened;
            status.error = failed;
            status.ended = ended;
            status.playbackState = opened ? 0 : 1;
            if (media) {
                auto playback = media.PlaybackSession();
                const auto at = playback.Position();
                const auto duration = playback.NaturalDuration();
                status.playbackState = static_cast<int32_t>(playback.PlaybackState());
                status.position = at.count() / 10000000.0;
                status.duration = duration.count() / 10000000.0;
                status.width = static_cast<int32_t>(playback.NaturalVideoWidth());
                status.height = static_cast<int32_t>(playback.NaturalVideoHeight());
                if (opened && duration.count() > 0) {
                    int64_t end = 0;
                    for (auto const &range : playback.GetBufferedRanges()) {
                        if (range.Start <= at && at <= range.End) {
                            end = std::max(end, range.End.count());
                        }
                    }
                    status.buffered = std::clamp(static_cast<double>(end) / duration.count(), 0.0, 1.0);
                }
            }
            if (current(expected) && stateCallback) {
                stateCallback(requestId, &status);
            }
        } catch (...) {
            reportError(to_hresult(), expected);
        }
    }

    MediaPlayer detach() noexcept {
        cancel(loading);
        cancel(loadTimer);
        externalSubtitles.reset();
        frameOutput.reset();
        opened = ended = false;
        failed = S_OK;
        item = nullptr;
        source = nullptr;
        return std::exchange(media, nullptr);
    }

    void selectAudio() {
        if (!opened || !item || requestedAudioIndex < 0) {
            return;
        }
        const auto tracks = item.AudioTracks();
        if (static_cast<uint32_t>(requestedAudioIndex) < tracks.Size() && tracks.SelectedIndex() != requestedAudioIndex) {
            tracks.SelectedIndex(requestedAudioIndex);
        }
    }

    static winrt::fire_and_forget loadSource(std::shared_ptr<Player> self, std::string url, std::string headers, uint64_t expected);
    static winrt::fire_and_forget redraw(std::shared_ptr<Player> self, uint64_t expected);

    void frame(MediaPlayer const &sender, uint64_t expected) noexcept {
        try {
            std::lock_guard guard(mutex);
            if (!current(expected) || FAILED(failed)) {
                return;
            }
            frameOutput.copyFrame(sender, externalSubtitles.platformPresented(), externalSubtitles.assRenderer(),
                [&](uint8_t const *pixels, int width, int height, int stride) {
                    if (current(expected) && SUCCEEDED(failed) && frameCallback) {
                        frameCallback(requestId, pixels, width, height, stride);
                    }
                });
        } catch (...) {
            reportError(to_hresult(), expected);
        }
    }




    void seek(double seconds) {
        position = seconds;
        if (!opened) {
            return;
        }

        const auto playback = media.PlaybackSession();
        if (playback.CanSeek()) {
            position.reset();
            ended = false;
            playback.Position(TimeSpan{static_cast<int64_t>(seconds * 10000000.0)});
        }
    }

    void applyOptions() {
        media.Volume(volume);
        media.PlaybackSession().PlaybackRate(speed);
        selectAudio();
        if (position) {
            seek(*position);
        }
        if (toPlay) {
            media.Play();
        } else {
            media.Pause();
        }
    }

    void attach(MediaSource const &value, uint64_t expected) {
        source = value;
        item = MediaPlaybackItem(source);
        media = MediaPlayer();
        media.AutoPlay(false);
        media.IsVideoFrameServerEnabled(true);
        media.CommandManager().IsEnabled(false);
        const auto weak = weak_from_this();
        const auto changed = [weak, expected](auto const &, auto const &) {
            if (auto self = weak.lock()) {
                std::lock_guard guard(self->mutex);
                if (!self->current(expected) || FAILED(self->failed)) {
                    return;
                }
                try {
                    self->selectAudio();
                    if (self->position) {
                        self->seek(*self->position);
                    }
                    self->externalSubtitles.commit();
                    self->publishState(expected);
                } catch (...) {
                    self->reportError(to_hresult(), expected);
                }
            }
        };
        const auto refresh = [weak, expected](auto const &, auto const &) {
            if (auto self = weak.lock()) {
                redraw(std::move(self), expected);
            }
        };
        media.VideoFrameAvailable([weak, expected](auto const &sender, auto const &) {
            if (auto self = weak.lock()) {
                self->frame(sender, expected);
            }
        });
        media.SubtitleFrameChanged(refresh);
        const auto playback = media.PlaybackSession();
        playback.SeekCompleted(refresh);
        playback.PositionChanged(changed);
        playback.PlaybackStateChanged(changed);
        playback.BufferedRangesChanged(changed);
        playback.BufferingProgressChanged(changed);
        playback.NaturalDurationChanged(changed);
        playback.NaturalVideoSizeChanged(changed);
        item.TimedMetadataTracksChanged(changed);
        item.AudioTracksChanged(changed);
        media.MediaOpened([weak, expected](auto const &, auto const &) {
            if (auto self = weak.lock()) {
                std::lock_guard guard(self->mutex);
                if (!self->current(expected) || FAILED(self->failed)) {
                    return;
                }
                try {
                    self->opened = true;
                    cancel(self->loadTimer);
                    self->applyOptions();
                    self->externalSubtitles.mediaOpened();
                    self->publishState(expected);
                } catch (...) {
                    self->reportError(to_hresult(), expected);
                }
            }
        });
        media.MediaFailed([weak, expected](auto const &, auto const &args) {
            if (auto self = weak.lock()) {
                const auto error = args.ExtendedErrorCode();
                self->reportError(error.value < 0 ? error.value : E_FAIL, expected);
            }
        });
        media.MediaEnded([weak, expected](auto const &, auto const &) {
            if (auto self = weak.lock()) {
                std::lock_guard guard(self->mutex);
                if (!self->current(expected) || FAILED(self->failed)) {
                    return;
                }
                self->ended = true;
                self->toPlay = false;
                self->publishState(expected);
            }
        });
        media.Source(item);
    }
};

std::vector<ExternalSubtitles::Track> ExternalSubtitles::readTracks(char const *json) {
    const auto urls = winrt::Windows::Data::Json::JsonArray::Parse(to_hstring(json));
    std::vector<Track> result;
    result.reserve(urls.Size());
    for (auto const &value : urls) {
        Track track;
        track.url = value.GetString();
        result.push_back(std::move(track));
    }
    return result;
}

std::shared_ptr<SubtitleHeaders const> ExternalSubtitles::readHeaders(char const *json) {
    const auto values = winrt::Windows::Data::Json::JsonObject::Parse(to_hstring(json));
    auto result = std::make_shared<SubtitleHeaders>();
    for (auto const &entry : values) {
        const auto key = entry.Key();
        const std::wstring_view name(key.c_str(), key.size());
        if (equalsIgnoreCase(name, L"origin") || equalsIgnoreCase(name, L"referer") ||
            equalsIgnoreCase(name, L"user-agent")) {
            result->emplace_back(key, entry.Value().GetString());
        }
    }
    return result;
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
    preparingSelection = -1;
    finishedSelection = -1;
    platformEnabled = false;
}

void ExternalSubtitles::setTracks(std::vector<Track> prepared, int index, int selection) noexcept {
    tracks = std::move(prepared);
    selectedIndex = index > 0 && static_cast<size_t>(index) < tracks.size() ? index : 0;
    selectionId = selection;
}

void ExternalSubtitles::preload(std::shared_ptr<SubtitleHeaders const> const &headers, uint64_t expected) noexcept {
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
    std::shared_ptr<SubtitleHeaders const> headers, uint64_t expected) {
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
    return current(expected) && preparingSelection == selection && selectionId == selection;
}

HRESULT ExternalSubtitles::selectTrack(int index, int selection) noexcept {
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
        finishedSelection = selectionId;
        preparingSelection = -1;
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
            finishedSelection == selection || (!timer && preparingSelection != selection)) {
            return;
        }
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
    if (!owner.opened || selectedIndex <= 0 || preparingSelection == selectionId || finishedSelection == selectionId) {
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
    if (track.error == E_PENDING) {
        return;
    }
    if (track.error == subtitleQuotaExceeded) {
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
    preparingSelection = selectionId;
    prepare(owner.shared_from_this(), index, track.url, cache, owner.generation, selectionId);
}

void ExternalSubtitles::select(int index, int selection) {
    cancelTimer();
    selectedIndex = index > 0 && static_cast<size_t>(index) < tracks.size() ? index : 0;
    selectionId = selection;
    if (cache) {
        cache->prioritize(static_cast<size_t>(selectedIndex));
    }
    preparingSelection = -1;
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
    timer = SubtitleTimer::CreateTimer([weak, expected, selection](auto const &expired) noexcept {
        if (auto self = weak.lock()) {
            auto &subtitles = self->externalSubtitles;
            try {
                std::lock_guard guard(self->mutex);
                if (subtitles.current(expected) && subtitles.timer == expired &&
                    subtitles.selectionId == selection && subtitles.finishedSelection != selection) {
                    subtitles.fail(expected, selection, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
                }
            } catch (...) {
                subtitles.fail(expected, selection, to_hresult());
            }
        }
    }, std::chrono::seconds(15));
    start();
}

void Player::setCallbacks(StateCallback state, FrameCallback frame, SubtitleCallback subtitle, ErrorCallback error) {
    std::lock_guard guard(mutex);
    if (closed) {
        return;
    }
    stateCallback = state;
    frameCallback = frame;
    subtitleCallback = subtitle;
    errorCallback = error;
}

winrt::fire_and_forget Player::redraw(std::shared_ptr<Player> self, uint64_t expected) {
    try {
        co_await winrt::resume_background();
        std::lock_guard guard(self->mutex);
        if (self->current(expected) && self->opened && self->media) {
            self->frame(self->media, expected);
            self->publishState(expected);
        }
    } catch (...) {
        self->reportError(to_hresult(), expected);
    }
}

winrt::fire_and_forget Player::loadSource(std::shared_ptr<Player> self, std::string url, std::string headers, uint64_t expected) {
    try {
        co_await winrt::resume_background();
        {
            std::lock_guard guard(self->mutex);
            if (!self->current(expected) || FAILED(self->failed)) {
                co_return;
            }
        }
        const Uri uri(to_hstring(url));
        const auto values = winrt::Windows::Data::Json::JsonObject::Parse(to_hstring(headers));
        std::string path = to_string(uri.Path());
        std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool isHls = path.ends_with(".m3u8");
        const bool dashWithHeaders = path.ends_with(".mpd") && values.Size() > 0;
        MediaSource source{nullptr};
        if (isHls || dashWithHeaders) {
            winrt::Windows::Web::Http::HttpClient client{nullptr};
            if (dashWithHeaders) {
                client = winrt::Windows::Web::Http::HttpClient();
                const auto defaults = client.DefaultRequestHeaders();
                for (auto const &entry : values) {
                    defaults.TryAppendWithoutValidation(entry.Key(), entry.Value().GetString());
                }
            }

            const auto operation = isHls ? AdaptiveMediaSource::CreateFromUriAsync(uri) : AdaptiveMediaSource::CreateFromUriAsync(uri, client);
            {
                std::lock_guard guard(self->mutex);
                if (!self->current(expected) || FAILED(self->failed)) {
                    operation.Cancel();
                    co_return;
                }
                self->loading = operation;
            }
            const auto result = co_await operation;
            if (result.Status() == AdaptiveMediaSourceCreationStatus::Success) {
                const auto adaptive = result.MediaSource();
                uint32_t initialBitrate = 0;
                for (const uint32_t bitrate : adaptive.AvailableBitrates()) {
                    initialBitrate = std::max(initialBitrate, bitrate);
                }
                if (initialBitrate != 0) {
                    adaptive.InitialBitrate(initialBitrate);
                }
                source = MediaSource::CreateFromAdaptiveMediaSource(adaptive);
            } else if (dashWithHeaders) {
                const auto extended = result.ExtendedError();
                const HRESULT error = extended.value < 0 ? extended.value : E_FAIL;
                throw hresult_error(error);
            }
        }
        if (!source) {
            source = MediaSource::CreateFromUri(uri);
        }
        std::lock_guard guard(self->mutex);
        if (!self->current(expected) || FAILED(self->failed)) {
            co_return;
        }
        self->loading = nullptr;
        self->attach(source, expected);
    } catch (...) {
        self->reportError(to_hresult(), expected);
    }
}

static std::string_view subtitleText(IBuffer const &buffer, std::string &converted) {
    const auto data = buffer.data();
    const auto size = buffer.Length();
    if (size >= 2 && ((data[0] == 0xff && data[1] == 0xfe) || (data[0] == 0xfe && data[1] == 0xff))) {
        const bool bigEndian = data[0] == 0xfe;
        std::wstring text;
        text.reserve((size - 2) / 2);
        for (uint32_t index = 2; index + 1 < size; index += 2) {
            const auto value = bigEndian ? (data[index] << 8) | data[index + 1] : data[index] | (data[index + 1] << 8);
            text.push_back(static_cast<wchar_t>(value));
        }
        converted = to_string(hstring(text));
        return converted;
    }
    const auto offset = size >= 3 && data[0] == 0xef && data[1] == 0xbb && data[2] == 0xbf ? 3u : 0u;
    return {reinterpret_cast<char const *>(data + offset), size - offset};
}

static bool containsIgnoreCase(std::string_view text, std::string_view value) {
    return std::search(text.begin(), text.end(), value.begin(), value.end(),
        [](unsigned char left, unsigned char right) {
            return std::tolower(left) == std::tolower(right);
        }) != text.end();
}

winrt::fire_and_forget ExternalSubtitles::prepare(std::shared_ptr<Player> self, size_t index, hstring url,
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
                subtitles.preparingSelection = -1;
                subtitles.tracks[index].error = subtitleQuotaExceeded;
                subtitles.start();
            }
            co_return;
        }
        std::string converted;
        const auto text = subtitleText(bytes, converted);
        const auto path = Uri(url).Path();
        const std::wstring_view pathView(path.c_str(), path.size());
        const auto extension = pathView.size() >= 4 ? pathView.substr(pathView.size() - 4) : std::wstring_view{};
        const bool isAss = equalsIgnoreCase(extension, L".ass") || equalsIgnoreCase(extension, L".ssa") ||
            (containsIgnoreCase(text, "[script info]") && containsIgnoreCase(text, "[events]"));
        if (isAss) {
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
        co_await stream.WriteAsync(bytes);
        stream.Seek(0);
        {
            std::lock_guard guard(self->mutex);
            if (!subtitles.preparing(expected, selection)) {
                co_return;
            }
        }
        auto candidate = TimedTextSource::CreateFromStream(stream);
        const std::weak_ptr<Player> weak = self;
        candidate.Resolved([weak, expected, selection](auto const &, auto const &args) noexcept {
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
            subtitles.fail(expected, selection, E_FAIL);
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
        if (tracks.empty()) {
            subtitles.fail(expected, selection, E_FAIL);
            co_return;
        }
        std::lock_guard guard(self->mutex);
        if (!subtitles.preparing(expected, selection)) {
            co_return;
        }
        subtitles.resolvedTracks = std::move(tracks);
        subtitles.commit();
    } catch (...) {
        subtitles.fail(expected, selection, to_hresult());
    }
}

winrt::fire_and_forget ExternalSubtitles::download(std::shared_ptr<Player> self, size_t index,
    hstring url, std::shared_ptr<SubtitleHeaders const> headers, uint64_t expected) {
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
        HttpRequestMessage request(HttpMethod::Get(), Uri(url));
        const auto requestHeaders = request.Headers();
        for (auto const &[name, value] : *headers) {
            requestHeaders.TryAppendWithoutValidation(name, value);
        }

        download->check();
        const auto responseOperation = subtitles.client.SendRequestAsync(request, HttpCompletionOption::ResponseHeadersRead);
        download->watch(responseOperation.as<IAsyncInfo>());
        co_await winrt::resume_background();
        download->check();
        SubtitleResponse connection;
        connection.response = co_await responseOperation;
        download->check();
        connection.response.EnsureSuccessStatusCode();

        const auto content = connection.response.Content();
        const auto length = content.Headers().ContentLength();
        const auto announced = length ? length.Value() : 0;
        if (announced > maxSubtitleBytes) {
            throw hresult_invalid_argument();
        }

        const auto streamOperation = content.ReadAsInputStreamAsync();
        download->watch(streamOperation.as<IAsyncInfo>());
        connection.stream = co_await streamOperation;
        download->check();

        cache->begin(index, download, static_cast<uint32_t>(announced));
        constexpr uint32_t chunkSize = 64 * 1024;
        Buffer scratch(chunkSize);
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
                throw hresult_invalid_argument();
            }
            if (size == 0) {
                break;
            }
            cache->write(index, download, chunk.data(), size);
            used += size;
        }
        if (used == 0) {
            throw hresult_invalid_argument();
        }
        error = download->finish(S_OK);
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
        track.download.reset();
        track.error = error;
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

void Player::close() noexcept {
    RetiredMedia previous;
    try {
        std::lock_guard guard(mutex);
        if (closed) {
            return;
        }
        closed = true;
        ++generation;
        stateCallback = nullptr;
        frameCallback = nullptr;
        subtitleCallback = nullptr;
        errorCallback = nullptr;
        previous.value = detach();
    } catch (...) {
    }
}

int Player::load(char const *url, char const *headers, char const *tracks,
    int audio, int selectedIndex, int selection, int64_t request,
    double initialPosition, double initialVolume, double initialSpeed) noexcept {
    RetiredMedia previous;
    std::optional<uint64_t> installed;
    try {
        auto preparedTracks = ExternalSubtitles::readTracks(tracks);
        const auto requestHeaders = ExternalSubtitles::readHeaders(headers);
        std::string nextUrl(url);
        std::string nextHeaders(headers);

        std::lock_guard guard(mutex);
        if (closed) {
            return E_ABORT;
        }
        const auto expected = ++generation;
        installed = expected;
        previous.value = detach();
        requestId = request;
        toPlay = true;
        volume = std::clamp(initialVolume, 0.0, 1.0);
        speed = initialSpeed;
        position = initialPosition > 0 ? std::optional<double>(initialPosition) : std::nullopt;
        requestedAudioIndex = audio;
        externalSubtitles.setTracks(std::move(preparedTracks), selectedIndex, selection);

        const auto weak = weak_from_this();
        loadTimer = Timer::CreateTimer([weak, expected](auto const &) {
            if (auto owner = weak.lock()) {
                std::lock_guard guard(owner->mutex);
                if (owner->current(expected) && !owner->opened) {
                    owner->reportError(HRESULT_FROM_WIN32(ERROR_TIMEOUT), expected);
                }
            }
        }, std::chrono::seconds(30));
        publishState(expected);
        const auto self = shared_from_this();
        loadSource(self, std::move(nextUrl), std::move(nextHeaders), expected);
        externalSubtitles.preload(requestHeaders, expected);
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
    std::optional<uint64_t> expected;
    try {
        std::lock_guard guard(mutex);
        if (closed) {
            return E_ABORT;
        }
        expected = generation;
        switch (static_cast<Command>(command)) {
        case Command::Play:
            toPlay = true;
            if (opened) {
                if (ended) {
                    seek(0);
                }
                media.Play();
            }
            break;
        case Command::Pause:
            toPlay = false;
            if (opened) {
                media.Pause();
            }
            break;
        case Command::SetVolume:
            volume = std::clamp(value, 0.0, 1.0);
            if (opened) {
                media.Volume(volume);
            }
            break;
        case Command::SetSpeed:
            if (value <= 0) {
                return E_INVALIDARG;
            }
            speed = value;
            if (opened) {
                media.PlaybackSession().PlaybackRate(value);
            }
            break;
        case Command::Seek:
            if (value < 0 || value >= static_cast<double>(std::numeric_limits<int64_t>::max()) / 10000000.0) {
                return E_INVALIDARG;
            }
            seek(value);
            break;
        case Command::SelectAudio:
            if (value < -1 || value > std::numeric_limits<int>::max()) {
                return E_INVALIDARG;
            }
            requestedAudioIndex = static_cast<int>(value);
            selectAudio();
            break;
        default:
            return E_INVALIDARG;
        }
        publishState(*expected);
        return 0;
    } catch (...) {
        const auto error = to_hresult();
        if (expected && (command == static_cast<int>(Command::Play) || command == static_cast<int>(Command::Pause))) {
            reportError(error, *expected);
        }
        return error;
    }
}

int Player::resize(int width, int height, bool value) noexcept {
    if (width <= 0 || height <= 0) {
        return E_INVALIDARG;
    }
    try {
        std::lock_guard guard(mutex);
        if (closed) {
            return E_ABORT;
        }
        if (frameOutput.resize(width, height, value) && opened) {
            redraw(shared_from_this(), generation);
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

using Handle = std::shared_ptr<Player> *;

#define API extern "C" __declspec(dllexport)

API void *create() noexcept {
    try {
        return new std::shared_ptr<Player>(std::make_shared<Player>());
    } catch (...) {
        return nullptr;
    }
}

API void set_callbacks(Handle handle, Player::StateCallback state, Player::FrameCallback frame,
    Player::SubtitleCallback subtitle, Player::ErrorCallback error) noexcept {
    if (!handle || !*handle) {
        return;
    }
    try {
        (*handle)->setCallbacks(state, frame, subtitle, error);
    } catch (...) {
    }
}

API void destroy(Handle handle) noexcept {
    if (!handle) {
        return;
    }
    if (*handle) {
        (*handle)->close();
    }
    delete handle;
}

API int load(Handle handle, char const *url, char const *headers, char const *tracks,
    int audio, int selectedSubtitle, int selection, int64_t request,
    double position, double volume, double speed) noexcept {
    if (!handle || !*handle || !url || !headers || !tracks) {
        return E_INVALIDARG;
    }
    if (!std::isfinite(position) || position < 0 ||
        position >= static_cast<double>(std::numeric_limits<int64_t>::max()) / 10000000.0 ||
        !std::isfinite(volume) || !std::isfinite(speed) || speed <= 0) {
        return E_INVALIDARG;
    }
    return (*handle)->load(url, headers, tracks, audio, selectedSubtitle, selection,
        request, position, volume, speed);
}

API int control(Handle handle, int command, double value) noexcept {
    if (!handle || !*handle) {
        return E_INVALIDARG;
    }
    return (*handle)->control(command, value);
}

API int resize(Handle handle, int width, int height, int zoomed) noexcept {
    if (!handle || !*handle) {
        return E_INVALIDARG;
    }
    return (*handle)->resize(width, height, zoomed != 0);
}

API int subtitle_select(Handle handle, int index, int selection) noexcept {
    if (!handle || !*handle) {
        return E_INVALIDARG;
    }
    return (*handle)->subtitle(index, selection);
}