#pragma once

#include <string>
#include <string_view>

namespace shiki {

enum class SubtitleFormat { Unknown, Ass, WebVtt, Srt, Ttml };
enum class ProbeResult { Unknown, Empty, HasText, Invalid };

class SubtitleProbe {
public:
    void append(std::string_view chunk);
    ProbeResult finish();
    SubtitleFormat format() const noexcept { return detected; }
    bool done() const noexcept { return phase == Phase::Done; }

private:
    enum class Phase { Header, Events, Cue, Note, TtmlRoot, TtmlBody, TtmlEnd, Done };

    void line(std::string_view value);
    void detectFormat(std::string_view value);
    void parseAss(std::string_view value);
    void parseCue(std::string_view value);
    void parseTtml(std::string_view value);
    void stop(ProbeResult result);

    std::string partial;
    SubtitleFormat detected = SubtitleFormat::Unknown;
    Phase phase = Phase::Header;
    ProbeResult outcome = ProbeResult::Empty;
    size_t startIndex = 1;
    size_t endIndex = 2;
    size_t textIndex = 9;
    bool previousCR = false;
};
}
