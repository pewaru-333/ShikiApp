#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace shiki {

enum class StreamFormat : int32_t { Auto = 0, Hls = 1, Dash = 2, File = 3 };

struct Header {
    const char* name;
    const char* value;

    [[nodiscard]] bool valid() const noexcept {
        if (!name || !*name || !value) return false;

        constexpr auto allowed =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
            "abcdefghijklmnopqrstuvwxyz"
            "0123456789!#$%&'*+-.^_`|~";

        if (name[std::strspn(name, allowed)] != '\0') return false;

        for (auto p = value; *p; ++p) {
            const auto c = static_cast<unsigned char>(*p);
            if ((c < 32 && c != '\t') || c == 127) return false;
        }

        return true;
    }
};

struct LoadOptions {
    int32_t size;
    StreamFormat format;
    const char* url;
    const Header* headers;
    const char* const* subtitles;
    const char* audioName;
    const char* audioLanguage;
    double position;
    double volume;
    double speed;
    int64_t request;
    int32_t headerCount;
    int32_t subtitleCount;
    int32_t audioIndex;
    int32_t subtitleIndex;
    int32_t selection;
    int32_t playWhenReady;

    [[nodiscard]] bool valid(double maxPosition) const noexcept {
        if (size != sizeof(LoadOptions)) return false;
        if (format < StreamFormat::Auto || format > StreamFormat::File) return false;
        if (!url || !*url) return false;
        if (playWhenReady != 0 && playWhenReady != 1) return false;

        if (headerCount < 0 || (headerCount > 0 && !headers)) return false;
        if (subtitleCount < 0 || (subtitleCount > 0 && !subtitles)) return false;

        if (audioIndex < -1 || subtitleIndex < 0) return false;
        if (subtitleIndex > 0 && subtitleIndex >= subtitleCount) return false;

        if (!std::isfinite(position) || position < 0 || position >= maxPosition) return false;
        if (!std::isfinite(volume)) return false;
        if (!std::isfinite(speed) || speed <= 0) return false;

        for (int32_t i = 0; i < headerCount; ++i) {
            if (!headers[i].valid()) return false;
        }

        return true;
    }
};

static_assert(std::is_standard_layout_v<Header>);
static_assert(std::is_standard_layout_v<LoadOptions>);
static_assert(std::is_trivially_copyable_v<Header>);
static_assert(std::is_trivially_copyable_v<LoadOptions>);

static_assert(sizeof(void*) == 8);
static_assert(alignof(Header) == 8);
static_assert(alignof(LoadOptions) == 8);
static_assert(sizeof(Header) == 16 && offsetof(Header, value) == 8);
static_assert(sizeof(LoadOptions) == 104);
static_assert(offsetof(LoadOptions, url) == 8);
static_assert(offsetof(LoadOptions, position) == 48);
static_assert(offsetof(LoadOptions, request) == 72);
static_assert(offsetof(LoadOptions, headerCount) == 80);
static_assert(offsetof(LoadOptions, playWhenReady) == 100);

}
