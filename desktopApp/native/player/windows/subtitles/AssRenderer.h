#pragma once

#include <ass.h>
#include <cstdint>
#include <string>
#include <vector>
#include <windows.h>

namespace shiki {

class AssRenderer {
public:
    explicit AssRenderer(std::string content);
    ~AssRenderer();
    ASS_Image const *render(int width, int height, int sourceWidth, int sourceHeight, int64_t time);
    static void blend(uint8_t *pixels, int width, int height, int stride, ASS_Image const *images);

    AssRenderer(AssRenderer const &) = delete;
    AssRenderer &operator=(AssRenderer const &) = delete;

private:
    void reset() noexcept;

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

        Api();
        ~Api();
        Api(Api const &) = delete;
        Api &operator=(Api const &) = delete;

        template <typename T> T function(char const *name);
        static void quiet(int, char const *, va_list, void *) {}
    };

    Api api;
    ASS_Library *library = nullptr;
    ASS_Renderer *renderer = nullptr;
    ASS_Track *track = nullptr;

    struct Interval {
        int64_t start;
        int64_t end;
    };
    std::vector<Interval> intervals;
};
}