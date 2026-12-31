#pragma once

#include "SubtitleCachePolicy.h"
#include "SubtitleDownload.h"

namespace shiki {

inline constexpr HRESULT subtitleQuotaExceeded = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);
inline constexpr HRESULT subtitleInvalid = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
inline constexpr HRESULT subtitleEmpty = HRESULT_FROM_WIN32(ERROR_NO_DATA);

class SubtitleCache {
public:
    explicit SubtitleCache(size_t count) : entries(count) {}

    void prioritize(size_t index) noexcept { selected.store(index); }
    void setActive(size_t index) noexcept { active.store(index); }

    void begin(size_t index, std::shared_ptr<SubtitleDownload> const &download, uint32_t announced) {
        download->check();
        auto file = std::make_shared<File>(createFile());
        std::lock_guard guard(mutex);
        download->check();
        makeSpace(index, announced);
        auto &entry = entries[index];
        entry.file = std::move(file);
        entry.download = download;
    }

    void write(size_t index, std::shared_ptr<SubtitleDownload> const &download, uint8_t const *data, uint32_t size) {
        download->check();
        std::shared_ptr<File> file;
        {
            std::lock_guard guard(mutex);
            auto &entry = entries[index];
            if (!entry.file || entry.download.lock() != download) {
                throw hresult_error(subtitleQuotaExceeded);
            }
            if (size > maxSubtitleBytes - entry.bytes) {
                throw hresult_invalid_argument();
            }
            makeSpace(index, size);
            entry.bytes += size;
            used += size;
            file = entry.file;
        }
        DWORD written = 0;
        check_bool(WriteFile(file->handle.get(), data, size, &written, nullptr));
        if (written != size) {
            throw hresult_error(HRESULT_FROM_WIN32(ERROR_WRITE_FAULT));
        }
    }

    HRESULT complete(size_t index, std::shared_ptr<SubtitleDownload> const &download, HRESULT result) noexcept {
        try {
            std::lock_guard guard(mutex);
            auto &entry = entries[index];
            if (!entry.file || entry.download.lock() != download) {
                return result == S_OK ? subtitleQuotaExceeded : result;
            }
            if (result != S_OK) {
                discard(entry);
            } else {
                entry.download.reset();
                entry.ready = true;
                entry.lastUsed = ++clock;
            }
            return result;
        } catch (...) {
            return to_hresult();
        }
    }

    IBuffer read(size_t index) {
        std::shared_ptr<File> file;
        uint32_t length;
        {
            std::lock_guard guard(mutex);
            auto &entry = entries[index];
            if (!entry.ready) return nullptr;
            entry.lastUsed = ++clock;
            file = entry.file;
            length = entry.bytes;
        }

        Buffer bytes(length);
        std::lock_guard guard(file->readMutex);
        check_bool(SetFilePointerEx(file->handle.get(), LARGE_INTEGER{}, nullptr, FILE_BEGIN));
        uint32_t offset = 0;
        while (offset < length) {
            DWORD size = 0;
            check_bool(ReadFile(file->handle.get(), bytes.data() + offset, length - offset, &size, nullptr));
            if (size == 0) throw hresult_error(HRESULT_FROM_WIN32(ERROR_HANDLE_EOF));
            offset += size;
        }
        bytes.Length(offset);
        return bytes;
    }

private:
    struct File {
        explicit File(winrt::handle value) : handle(std::move(value)) {}
        winrt::handle handle;
        std::mutex readMutex;
    };

    struct Entry {
        std::shared_ptr<File> file;
        std::weak_ptr<SubtitleDownload> download;
        uint32_t bytes = 0;
        uint64_t lastUsed = 0;
        bool ready = false;
    };

    static winrt::handle createFile() {
        wchar_t directory[MAX_PATH + 1]{};
        const auto length = GetTempPathW(static_cast<DWORD>(std::size(directory)), directory);
        if (length == 0) {
            throw_last_error();
        }
        if (length >= std::size(directory)) {
            throw hresult_error(HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE));
        }
        GUID id{};
        check_hresult(CoCreateGuid(&id));
        wchar_t name[39]{};
        if (!StringFromGUID2(id, name, static_cast<int>(std::size(name)))) {
            throw hresult_error(E_FAIL);
        }
        const auto path = std::wstring(directory, length) + L"shiki-subtitle-" + name + L".tmp";
        const auto file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            throw_last_error();
        }
        return winrt::handle(file);
    }

    void discard(Entry &entry) noexcept {
        const auto bytes = entry.bytes;
        entry = {};
        used -= bytes;
    }

    void makeSpace(size_t index, uint32_t size) {
        if (size == 0) {
            return;
        }
        const auto priority = selected.load();
        if (index != priority) {
            uint32_t reserve = 0;
            if (priority > 0 && !entries[priority].ready) {
                reserve = maxSubtitleBytes - entries[priority].bytes;
            }
            if (size + reserve > maxSubtitleCacheBytes - used) {
                throw hresult_error(subtitleQuotaExceeded);
            }
            return;
        }

        while (size > maxSubtitleCacheBytes - used) {
            auto* victim = evictionCandidate(entries, index, selected.load(), active.load());
            if (!victim) throw hresult_error(subtitleQuotaExceeded);
            if (!victim->ready) {
                if (auto download = victim->download.lock()) download->finish(subtitleQuotaExceeded);
            }
            discard(*victim);
        }
    }

    std::mutex mutex;
    std::vector<Entry> entries;
    std::atomic<size_t> selected{0};
    std::atomic<size_t> active{0};
    uint32_t used = 0;
    uint64_t clock = 0;
};
}