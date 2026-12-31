#pragma once

#include "PlayerTypes.h"

namespace shiki {

class TrackSelector {
    static bool supported(auto const &track) {
        try {
            const auto info = track.SupportInfo();
            if (!info) return true;
            const auto status = info.DecoderStatus();
            return status != MediaDecoderStatus::UnsupportedSubtype &&
                   status != MediaDecoderStatus::UnsupportedEncoderProperties;
        } catch (hresult_error const &) {
            return true;
        }
    }

    static std::wstring_view trim(std::wstring_view value) {
        const auto first = value.find_first_not_of(L" \t\r\n");
        if (first == std::wstring_view::npos) return {};
        return value.substr(first, value.find_last_not_of(L" \t\r\n") - first + 1);
    }

    static std::wstring languageTag(std::wstring_view value) {
        std::wstring tag(trim(value));
        std::replace(tag.begin(), tag.end(), L'_', L'-');
        const auto primary = tag.substr(0, tag.find(L'-'));
        if (primary.empty() || equalsIgnoreCase(primary, L"und")) return {};
        if (primary.size() == 2) {
            wchar_t iso3[9];
            if (GetLocaleInfoEx(primary.c_str(), LOCALE_SISO639LANGNAME2, iso3, std::size(iso3)) == 4) {
                tag.replace(0, primary.size(), iso3);
            }
        }
        return tag;
    }

    static std::wstring_view primary(std::wstring_view tag) {
        return tag.substr(0, tag.find(L'-'));
    }

public:
    static void video(MediaPlaybackItem const &item) {
        const auto tracks = item.VideoTracks();
        const auto count = tracks.Size();
        if (!count) return;
        const int current = tracks.SelectedIndex();
        if (static_cast<uint32_t>(current) < count && supported(tracks.GetAt(current))) return;
        for (uint32_t i = 0; i < count; ++i) {
            if (supported(tracks.GetAt(i))) {
                tracks.SelectedIndex(i);
                return;
            }
        }
        throw hresult_error(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
    }

    static void videoSize(MediaPlaybackItem const &item, PlayerStatus &status) {
        try {
            const auto tracks = item.VideoTracks();
            const auto index = static_cast<uint32_t>(tracks.SelectedIndex());
            if (index >= tracks.Size()) return;

            const auto properties = tracks.GetAt(index).GetEncodingProperties();
            if (!properties) return;
            const auto width = properties.Width();
            const auto height = properties.Height();
            if (width && height) {
                status.width = static_cast<int32_t>(width);
                status.height = static_cast<int32_t>(height);
            }
        } catch (hresult_error const &) {
        }
    }

    static void audio(MediaPlaybackItem const &item, int requested, std::wstring_view name, std::wstring_view language) {
        const auto tracks = item.AudioTracks();
        const auto count = tracks.Size();
        const int current = tracks.SelectedIndex();
        int best = -1;
        int selected = -1;
        name = trim(name);
        const auto requestedTag = languageTag(language);
        const auto requestedLanguage = primary(requestedTag);
        for (uint32_t i = 0; i < count; ++i) {
            const auto track = tracks.GetAt(i);
            if (!supported(track)) continue;
            const auto code = languageTag(track.Language());
            const bool named = !name.empty() &&
                (equalsIgnoreCase(trim(track.Label()), name) || equalsIgnoreCase(trim(track.Name()), name));
            const bool exact = !requestedTag.empty() && equalsIgnoreCase(code, requestedTag);
            const bool related = !exact && !requestedLanguage.empty() &&
                                 equalsIgnoreCase(primary(code), requestedLanguage);
            const int score = (named ? 16 : 0) + (exact ? 8 : related ? 4 : 0) +
                (requested == static_cast<int>(i) ? 2 : 0) + (current == static_cast<int>(i) ? 1 : 0);
            if (score > best) {
                best = score;
                selected = static_cast<int>(i);
            }
        }
        if (count && selected < 0) throw hresult_error(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
        if (selected >= 0 && selected != current) tracks.SelectedIndex(selected);
    }
};
}