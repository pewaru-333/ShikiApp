#include "SubtitleEncoding.h"
#include <cstring>

#include "SubtitleCache.h"

namespace shiki {

namespace {
constexpr UINT utf16LE = 1200;
constexpr UINT utf16BE = 1201;
constexpr UINT latin1 = 28591;
constexpr UINT firstWindowsPage = 1250;
constexpr UINT lastWindowsPage = 1258;

void stripBom(std::string_view &raw, UINT &page) {
    if (raw.starts_with("\xEF\xBB\xBF")) {
        raw.remove_prefix(3);
        page = CP_UTF8;
    } else if (raw.starts_with("\xFF\xFE") || raw.starts_with("\xFE\xFF")) {
        page = raw.front() == '\xff' ? utf16LE : utf16BE;
        raw.remove_prefix(2);
    }
}
}

UINT subtitleCodePage(std::wstring_view charset) {
    if (charset.size() >= 2 && charset.front() == L'"' && charset.back() == L'"') {
        charset = charset.substr(1, charset.size() - 2);
    }
    if (equalsIgnoreCase(charset, L"utf-16") || equalsIgnoreCase(charset, L"utf-16le")) return utf16LE;
    if (equalsIgnoreCase(charset, L"utf-16be")) return utf16BE;
    if (equalsIgnoreCase(charset, L"iso-8859-1")) return latin1;
    if (equalsIgnoreCase(charset.substr(0, 8), L"windows-")) charset.remove_prefix(8);
    else if (equalsIgnoreCase(charset.substr(0, 2), L"cp")) charset.remove_prefix(2);
    else return CP_UTF8;

    if (charset.size() != 4) return CP_UTF8;
    UINT page = 0;
    for (wchar_t c : charset) {
        if (c < L'0' || c > L'9') return CP_UTF8;
        page = page * 10 + (c - L'0');
    }
    return page >= firstWindowsPage && page <= lastWindowsPage ? page : CP_UTF8;
}

std::string_view subtitleText(IBuffer const &buffer, UINT codePage, std::string &converted) {
    const auto data = buffer.data();
    const auto size = buffer.Length();
    std::string_view raw(reinterpret_cast<char const *>(data), size);
    stripBom(raw, codePage);
    if (raw.empty()) throw hresult_error(subtitleInvalid);

    std::wstring text;
    if (codePage == utf16LE || codePage == utf16BE) {
        static_assert(sizeof(wchar_t) == 2);
        if (raw.size() % sizeof(wchar_t)) throw hresult_error(subtitleInvalid);
        text.resize(raw.size() / sizeof(wchar_t));
        std::memcpy(text.data(), raw.data(), raw.size());
        if (codePage == utf16BE) {
            for (auto &unit : text) unit = static_cast<wchar_t>((unit >> 8) | (unit << 8));
        }
    } else {
        const auto length = static_cast<int>(raw.size());
        const int count = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, raw.data(), length, nullptr, 0);
        if (!count) throw hresult_error(subtitleInvalid);
        if (codePage == CP_UTF8) return raw;
        text.resize(count);
        if (!MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, raw.data(), length, text.data(), count)) {
            throw hresult_error(subtitleInvalid);
        }
    }
    const int length = static_cast<int>(text.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (!count) throw hresult_error(subtitleInvalid);
    converted.resize(count);
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, converted.data(), count, nullptr, nullptr)) {
        throw hresult_error(subtitleInvalid);
    }
    return converted;
}

void SubtitleReader::append(uint8_t const *data, size_t size) {
    if (received < sizeof(prefix)) {
        const auto count = std::min(size, sizeof(prefix) - received);
        std::memcpy(prefix + received, data, count);
        received += count;
        if (received < sizeof(prefix)) return;
        std::string_view start(prefix, received);
        stripBom(start, codePage);
        decode(start);
        data += count;
        size -= count;
    }
    if (!probe.done()) decode({reinterpret_cast<char const *>(data), size});
}

void SubtitleReader::decode(std::string_view bytes) {
    if (codePage != utf16LE && codePage != utf16BE) {
        probe.append(bytes);
        return;
    }
    char ascii[512];
    size_t used = 0;
    for (unsigned char byte : bytes) {
        if (pendingByte < 0) {
            pendingByte = byte;
            continue;
        }
        const int unit = codePage == utf16LE ? pendingByte | byte << 8 : pendingByte << 8 | byte;
        pendingByte = -1;
        ascii[used++] = unit < 128 ? static_cast<char>(unit) : '?';
        if (used == sizeof(ascii)) {
            probe.append({ascii, used});
            if (probe.done()) return;
            used = 0;
        }
    }
    probe.append({ascii, used});
}

HRESULT SubtitleReader::finish() {
    if (received < sizeof(prefix)) {
        std::string_view start(prefix, received);
        stripBom(start, codePage);
        decode(start);
    }
    if (!probe.done() && pendingByte >= 0) return subtitleInvalid;
    switch (probe.finish()) {
        case ProbeResult::Invalid: return subtitleInvalid;
        case ProbeResult::Empty: return S_FALSE;
        default: return S_OK;
    }
}
}
