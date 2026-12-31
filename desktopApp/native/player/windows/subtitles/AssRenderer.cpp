#include "AssRenderer.h"
#include <algorithm>
#include <stdexcept>
#include <limits>
#include <vector>
#include <winrt/base.h>
#include <filesystem>

namespace shiki {

template <typename T> T AssRenderer::Api::function(char const *name) {
    auto address = GetProcAddress(module, name);
    if (!address) {
        throw std::runtime_error("Missing libass function!");
    }
    return reinterpret_cast<T>(address);
}

AssRenderer::Api::Api() {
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
    const auto libraryPath = std::filesystem::path(path.data()).parent_path() / L"libass" / L"libass-9.dll";
    module = LoadLibraryExW(libraryPath.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);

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

AssRenderer::Api::~Api() {
    FreeLibrary(module);
}

void AssRenderer::reset() noexcept {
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

AssRenderer::AssRenderer(std::string content) {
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
        if (!track || track->n_events == 0) {
            throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_INVALID_DATA));
        }

        intervals.reserve(track->n_events);
        for (int i = 0; i < track->n_events; ++i) {
            const auto &event = track->events[i];
            if (event.Duration <= 0) continue;
            const auto limit = std::numeric_limits<int64_t>::max();
            const auto end = event.Start > limit - event.Duration ? limit : event.Start + event.Duration;
            intervals.push_back({event.Start, end});
        }
        std::sort(intervals.begin(), intervals.end(), [](Interval const &a, Interval const &b) {
            return a.start < b.start;
        });
        size_t count = 0;
        for (const auto interval : intervals) {
            if (count && interval.start <= intervals[count - 1].end) {
                intervals[count - 1].end = std::max(intervals[count - 1].end, interval.end);
            } else {
                intervals[count++] = interval;
            }
        }
        intervals.resize(count);

        char fontFamily[] = "Arial";
        api.setFonts(renderer, nullptr, fontFamily, ASS_FONTPROVIDER_DIRECTWRITE, nullptr, 1);
    } catch (...) {
        reset();
        throw;
    }
}

AssRenderer::~AssRenderer() {
    reset();
}

ASS_Image const *AssRenderer::render(int width, int height, int sourceWidth, int sourceHeight, int64_t time) {
    const auto next = std::upper_bound(intervals.begin(), intervals.end(), time,
        [](int64_t at, Interval const &interval) { return at < interval.start; });
    if (next == intervals.begin() || time >= (next - 1)->end) return nullptr;

    api.setFrameSize(renderer, width, height);
    api.setStorageSize(renderer, sourceWidth, sourceHeight);

    int changed = 0;
    return api.renderFrame(renderer, track, time, &changed);
}

void AssRenderer::blend(uint8_t *pixels, int width, int height, int stride, ASS_Image const *images) {
    constexpr int BytesPerPixel = 4;
    for (auto image = images; image; image = image->next) {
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
            auto row = pixels + static_cast<size_t>(y + image->dst_y) * stride +
                static_cast<size_t>(image->dst_x + left) * BytesPerPixel;
            for (int x = left; x < right; ++x, row += BytesPerPixel) {
                const auto alpha = (mask[x] * opacity + 127) / 255;
                for (int channel = 0; channel < 3; ++channel) {
                    row[channel] = static_cast<uint8_t>(
                        (color[channel] * alpha + row[channel] * (255 - alpha) + 127) / 255);
                }
            }
        }
    }
}
}