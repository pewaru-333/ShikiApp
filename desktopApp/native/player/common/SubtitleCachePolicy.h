#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace shiki {

inline constexpr uint32_t maxSubtitleBytes = 32 * 1024 * 1024;
inline constexpr uint32_t maxSubtitleCacheBytes = 128 * 1024 * 1024;

template<typename Entry>
Entry* evictionCandidate(std::vector<Entry>& entries, size_t index, size_t selected, size_t active) noexcept {
    Entry* oldest = nullptr;
    Entry* partial = nullptr;
    for (size_t i = 1; i < entries.size(); ++i) {
        auto& entry = entries[i];
        if (i == index || i == selected || i == active || !entry.file || !entry.bytes) continue;
        if (entry.ready) {
            if (!oldest || entry.lastUsed < oldest->lastUsed) oldest = &entry;
        } else if (!partial) {
            partial = &entry;
        }
    }
    return oldest ? oldest : partial;
}
}
