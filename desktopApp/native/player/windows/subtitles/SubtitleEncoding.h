#pragma once

#include "core/PlayerTypes.h"
#include "SubtitleProbe.h"

namespace shiki {

UINT subtitleCodePage(std::wstring_view charset);
std::string_view subtitleText(IBuffer const &buffer, UINT codePage, std::string &converted);

class SubtitleReader {
public:
    explicit SubtitleReader(UINT page) : codePage(page) {}

    void append(uint8_t const *data, size_t size);
    HRESULT finish();
    SubtitleFormat format() const noexcept { return probe.format(); }

private:
    void decode(std::string_view bytes);

    SubtitleProbe probe;
    UINT codePage;
    char prefix[3]{};
    size_t received = 0;
    int pendingByte = -1;
};
}
