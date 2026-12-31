#pragma once

#include "SubtitleCachePolicy.h"
#include "../core/PlayerTypes.h"

namespace shiki {

class SubtitleCache {
    struct Entry {
        std::unique_ptr<std::FILE, decltype(&std::fclose)> file{nullptr, std::fclose};
        size_t bytes = 0;
        uint64_t lastUsed = 0;
        bool ready = false;
    };

    std::mutex mutex;
    std::vector<Entry> entries;
    size_t used = 0;
    size_t selected = 0;
    size_t active = 0;
    uint64_t clock = 0;

public:
    explicit SubtitleCache(size_t count) : entries(count) {}

    void prioritize(size_t index) {
        std::lock_guard lock(mutex);
        selected = index;
    }

    void setActive(size_t index) {
        std::lock_guard lock(mutex);
        active = index;
    }

    bool begin(size_t index) {
        std::lock_guard lock(mutex);
        auto& entry = entries[index];
        entry.file.reset(std::tmpfile());
        return entry.file != nullptr;
    }

    bool downloading(size_t index) {
        std::lock_guard lock(mutex);
        const auto& entry = entries[index];
        return entry.file && !entry.ready;
    }

    bool ready(size_t index) {
        std::lock_guard lock(mutex);
        return entries[index].ready;
    }

    bool canFit(size_t index, size_t size) {
        std::lock_guard lock(mutex);
        const auto& entry = entries[index];
        return entry.file && size <= maxSubtitleBytes - entry.bytes && makeSpace(index, size);
    }

    bool write(size_t index, uint8_t const* data, size_t size) {
        std::lock_guard lock(mutex);
        auto& entry = entries[index];
        if (!entry.file || size > maxSubtitleBytes - entry.bytes || !makeSpace(index, size)) return false;

        entry.bytes += size;
        used += size;
        return std::fwrite(data, 1, size, entry.file.get()) == size;
    }

    bool finish(size_t index, bool complete) {
        std::lock_guard lock(mutex);
        auto& entry = entries[index];
        if (!complete || !entry.file || !entry.bytes || std::fflush(entry.file.get()) != 0) {
            discard(entry);
            return false;
        }

        entry.ready = true;
        entry.lastUsed = ++clock;
        return true;
    }

    void invalidate(size_t index) {
        std::lock_guard lock(mutex);
        discard(entries[index]);
    }

    std::string read(size_t index) {
        std::lock_guard lock(mutex);
        auto& entry = entries[index];
        if (!entry.ready || std::fseek(entry.file.get(), 0, SEEK_SET) != 0) return {};

        std::string bytes(entry.bytes, '\0');
        if (std::fread(bytes.data(), 1, bytes.size(), entry.file.get()) != bytes.size()) return {};
        entry.lastUsed = ++clock;
        return bytes;
    }

private:
    void discard(Entry& entry) {
        const size_t bytes = entry.bytes;
        entry = {};
        used -= bytes;
    }

    bool makeSpace(size_t index, size_t size) {
        if (index != selected) {
            size_t reserve = 0;
            if (selected && !entries[selected].ready) reserve = maxSubtitleBytes - entries[selected].bytes;
            return size + reserve <= maxSubtitleCacheBytes - used;
        }

        while (size > maxSubtitleCacheBytes - used) {
            auto* victim = evictionCandidate(entries, index, selected, active);
            if (!victim) return false;
            discard(*victim);
        }
        return true;
    }
};
}
