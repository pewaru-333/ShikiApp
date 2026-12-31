#include "SubtitleProbe.h"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>

namespace shiki {
namespace {
constexpr size_t maxLineBytes = 8 * 1024;

std::string_view trim(std::string_view value) {
    const auto start = value.find_first_not_of(" \t");
    if (start == value.npos) return {};
    return value.substr(start, value.find_last_not_of(" \t") - start + 1);
}

bool equalAscii(std::string_view value, std::string_view lower) {
    return std::equal(value.begin(), value.end(), lower.begin(), lower.end(), [](char a, char b) {
        return (a >= 'A' && a <= 'Z' ? a + ('a' - 'A') : a) == b;
    });
}

bool token(std::string_view value, std::string_view name) {
    return equalAscii(value.substr(0, name.size()), name) &&
        (value.size() == name.size() || std::string_view(" \t>/").find(value[name.size()]) != value.npos);
}

std::string_view takeField(std::string_view &value, char separator) {
    const auto pos = value.find(separator);
    const auto field = value.substr(0, pos);
    value = pos == value.npos ? std::string_view{} : value.substr(pos + 1);
    return field;
}

bool number(std::string_view digits, int &out) {
    if (digits.empty() || digits.front() == '-') return false;
    const auto end = digits.data() + digits.size();
    const auto [ptr, error] = std::from_chars(digits.data(), end, out);
    return error == std::errc{} && ptr == end;
}

std::optional<int64_t> timestamp(std::string_view value, SubtitleFormat format) {
    const bool webVtt = format == SubtitleFormat::WebVtt;
    const bool ass = format == SubtitleFormat::Ass;
    int hours = 0, minutes, seconds, millis = 0;
    auto mm = takeField(value, ':');
    if (value.find(':') != value.npos) {
        if ((webVtt && mm.size() < 2) || !number(mm, hours)) return {};
        mm = takeField(value, ':');
    } else if (ass) return {};

    const auto point = value.find_first_of(".,");
    const auto ss = value.substr(0, point);
    if (webVtt && (mm.size() != 2 || ss.size() != 2)) return {};
    if (!number(mm, minutes) || minutes >= 60 || !number(ss, seconds) || seconds >= 60) return {};
    if (point != value.npos) {
        if (webVtt && value[point] != '.') return {};
        const auto fraction = value.substr(point + 1);
        if (fraction.size() != (ass ? 2u : 3u) || !number(fraction, millis)) return {};
        if (ass) millis *= 10;
    } else if (webVtt || ass) return {};
    return ((hours * 60LL + minutes) * 60 + seconds) * 1000 + millis;
}

bool validTiming(std::string_view start, std::string_view end, SubtitleFormat format) {
    const auto from = timestamp(trim(start), format);
    const auto to = timestamp(trim(end), format);
    return from && to && *to > *from;
}

bool visible(std::string_view value) {
    while (!value.empty()) {
        const auto start = value.find_first_not_of(" \t");
        if (start == value.npos) return false;
        value.remove_prefix(start);
        if (value.starts_with('{')) {
            const auto end = value.find('}');
            if (end == std::string_view::npos) return true;
            value.remove_prefix(end + 1);
        } else if (value.starts_with("\\N") || value.starts_with("\\n") || value.starts_with("\\h")) {
            value.remove_prefix(2);
        } else {
            return true;
        }
    }
    return false;
}

}

void SubtitleProbe::stop(ProbeResult result) {
    outcome = result;
    phase = Phase::Done;
}

void SubtitleProbe::line(std::string_view value) {
    value = trim(value);
    if (value.empty()) {
        if (phase == Phase::Cue || phase == Phase::Note) phase = Phase::Header;
        return;
    }
    if (phase == Phase::Note) return;
    if (detected == SubtitleFormat::Unknown) {
        detectFormat(value);
        if (done() || detected == SubtitleFormat::Ttml || detected == SubtitleFormat::WebVtt) return;
    }
    if (detected == SubtitleFormat::Ass) parseAss(value);
    else if (detected == SubtitleFormat::Ttml) parseTtml(value);
    else parseCue(value);
}

void SubtitleProbe::detectFormat(std::string_view value) {
    outcome = ProbeResult::Unknown;
    if (value.starts_with("<?xml")) {
        const auto end = value.find("?>");
        if (end == value.npos) return;
        value = trim(value.substr(end + 2));
    }
    if (token(value, "<html") || token(value, "<!doctype html") || token(value, "<head") || token(value, "<body")) {
        stop(ProbeResult::Invalid);
    } else if (token(value, "<tt") || token(value, "<tt:tt")) {
        detected = SubtitleFormat::Ttml;
        const auto end = value.find('>');
        if (end == value.npos || !value.starts_with("<tt") || value.starts_with("<tt:")) {
            stop(ProbeResult::Unknown);
            return;
        }
        phase = Phase::TtmlRoot;
        if (value[end - 1] == '/') {
            stop(end + 1 == value.size() ? ProbeResult::Empty : ProbeResult::Unknown);
        } else {
            parseTtml(trim(value.substr(end + 1)));
        }
    } else if (value == "WEBVTT" || value.starts_with("WEBVTT ") || value.starts_with("WEBVTT\t")) {
        detected = SubtitleFormat::WebVtt;
        outcome = ProbeResult::Empty;
    } else if (equalAscii(value, "[script info]") || equalAscii(value, "[events]")) {
        detected = SubtitleFormat::Ass;
    }
}

void SubtitleProbe::parseTtml(std::string_view value) {
    while (!value.empty()) {
        const auto end = value.find('>');
        if (end == value.npos) {
            stop(ProbeResult::Unknown);
            return;
        }
        const auto tag = value.substr(0, end + 1);
        if (phase == Phase::TtmlRoot && tag == "<body>") {
            phase = Phase::TtmlBody;
        } else if ((phase == Phase::TtmlBody && tag == "</body>") ||
                   (phase == Phase::TtmlRoot && (tag == "<body/>" || tag == "<body />"))) {
            phase = Phase::TtmlEnd;
        } else if ((phase == Phase::TtmlRoot || phase == Phase::TtmlEnd) && value == "</tt>") {
            stop(ProbeResult::Empty);
            return;
        } else {
            stop(ProbeResult::Unknown);
            return;
        }
        value = trim(value.substr(tag.size()));
    }
}

void SubtitleProbe::parseAss(std::string_view value) {
    if (value.front() == '[' && value.back() == ']') {
        phase = equalAscii(value, "[events]") ? Phase::Events : Phase::Header;
        if (phase == Phase::Events && outcome == ProbeResult::Unknown) outcome = ProbeResult::Empty;
        return;
    }
    if (phase != Phase::Events || value.front() == ';') return;
    const auto type = trim(takeField(value, ':'));
    if (equalAscii(type, "format")) {
        startIndex = endIndex = value.npos;
        textIndex = 0;
        while (value.find(',') != value.npos) {
            const auto field = trim(takeField(value, ','));
            if (equalAscii(field, "start")) startIndex = textIndex;
            if (equalAscii(field, "end")) endIndex = textIndex;
            ++textIndex;
        }
        if (!equalAscii(trim(value), "text") || startIndex == value.npos || endIndex == value.npos) {
            stop(ProbeResult::Unknown);
        }
        return;
    }
    if (!equalAscii(type, "dialogue")) return;
    std::string_view start, end;
    for (size_t i = 0; i < textIndex; ++i) {
        const auto comma = value.find(',');
        if (comma == value.npos) {
            outcome = ProbeResult::Invalid;
            return;
        }
        const auto field = value.substr(0, comma);
        value.remove_prefix(comma + 1);
        if (i == startIndex) start = field;
        if (i == endIndex) end = field;
    }
    if (!validTiming(start, end, detected)) {
        outcome = ProbeResult::Invalid;
    } else if (visible(value)) {
        stop(ProbeResult::HasText);
    }
}

void SubtitleProbe::parseCue(std::string_view value) {
    constexpr std::string_view arrow = "-->";
    const bool webVtt = detected == SubtitleFormat::WebVtt;
    if (webVtt && phase != Phase::Cue &&
        (value == "NOTE" || value.starts_with("NOTE ") || value.starts_with("NOTE\t"))) {
        phase = Phase::Note;
        return;
    }

    const auto pos = value.find(arrow);
    if (pos == value.npos) {
        if (phase == Phase::Cue) stop(ProbeResult::HasText);
        else if (webVtt && outcome == ProbeResult::Empty) {
            outcome = value.find(':') != value.npos && value.find("->") != value.npos
                ? ProbeResult::Invalid : ProbeResult::Unknown;
        }
        return;
    }
    const auto end = trim(value.substr(pos + arrow.size()));
    const auto format = webVtt ? SubtitleFormat::WebVtt : SubtitleFormat::Srt;
    if (!validTiming(value.substr(0, pos), end.substr(0, end.find_first_of(" \t")), format)) {
        if (phase == Phase::Cue && !webVtt) stop(ProbeResult::HasText);
        else if (webVtt) outcome = ProbeResult::Invalid;
        else outcome = ProbeResult::Unknown;
        return;
    }
    if (detected == SubtitleFormat::Unknown) {
        detected = SubtitleFormat::Srt;
        outcome = ProbeResult::Empty;
    }
    phase = Phase::Cue;
}

void SubtitleProbe::append(std::string_view chunk) {
    while (!chunk.empty() && !done()) {
        if (previousCR) {
            previousCR = false;
            if (chunk.front() == '\n') {
                chunk.remove_prefix(1);
                continue;
            }
        }
        const auto remaining = maxLineBytes - partial.size();
        const auto end = chunk.substr(0, remaining + 1).find_first_of("\r\n");
        const auto part = chunk.substr(0, end);
        if (part.size() > remaining) {
            stop(ProbeResult::Unknown);
            return;
        }
        if (end == chunk.npos) {
            partial.append(part);
            return;
        }
        if (partial.empty()) line(part);
        else {
            partial.append(part);
            line(partial);
            partial.clear();
        }
        previousCR = chunk[end] == '\r';
        chunk.remove_prefix(end + 1);
    }
}

ProbeResult SubtitleProbe::finish() {
    if (!done() && !partial.empty()) line(partial);
    phase = Phase::Done;
    return outcome;
}
}
