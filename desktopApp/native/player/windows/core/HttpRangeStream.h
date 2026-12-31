#pragma once

#include "PlayerTypes.h"

namespace shiki {

class RangeCache {
public:
    struct Pending;
    struct Lookup {
        uint64_t start;
        IBuffer data{nullptr};
        std::shared_ptr<Pending> pending;
        bool leader = false;
    };

    RangeCache() { blocks.reserve(maxBlocks); }

    hstring mime;
    hstring etag;
    uint64_t size = 0;
    Lookup find(uint64_t offset);
    void put(uint64_t start, IBuffer const &bytes);
    double buffered(double position);

private:
    static constexpr size_t maxBlocks = 4;
    struct Entry {
        uint64_t start;
        IBuffer data;
    };
    std::mutex mutex;
    bool alignBlocks = true;
    std::vector<Entry> blocks;
    std::vector<std::pair<uint64_t, std::weak_ptr<Pending>>> requests;
};

class HttpRangeStream : public winrt::implements<HttpRangeStream, IRandomAccessStream, IInputStream, IOutputStream, IClosable> {
public:
    using HttpClient = winrt::Windows::Web::Http::HttpClient;

    static IAsyncOperation<IRandomAccessStream> open(Uri address, HttpClient http, std::shared_ptr<RangeCache> cache);

    HttpRangeStream(Uri const &address, HttpClient const &http, std::shared_ptr<RangeCache> shared, uint64_t offset);

    bool CanRead() const noexcept { return true; }
    bool CanWrite() const noexcept { return false; }
    uint64_t Size() const noexcept { return cache->size; }
    void Size(uint64_t) { throw hresult_access_denied(); }
    uint64_t Position();
    void Seek(uint64_t value);
    IRandomAccessStream CloneStream();
    IInputStream GetInputStreamAt(uint64_t offset);
    IOutputStream GetOutputStreamAt(uint64_t) { throw hresult_access_denied(); }
    IAsyncOperationWithProgress<uint32_t, uint32_t> WriteAsync(IBuffer const &) { throw hresult_access_denied(); }
    IAsyncOperation<bool> FlushAsync() { throw hresult_access_denied(); }
    IAsyncOperationWithProgress<IBuffer, uint32_t> ReadAsync(IBuffer buffer, uint32_t count, InputStreamOptions options);
    void Close() noexcept;

private:
    void checkOpen() const;
    IAsyncAction waitForBlock(RangeCache::Lookup const &block, uint64_t expected);
    void finishRead(uint64_t expected) noexcept;
    IRandomAccessStream cloneAt(uint64_t offset);

    Uri uri;
    HttpClient client;
    std::shared_ptr<RangeCache> cache;
    std::mutex mutex;
    uint64_t position;
    IAsyncAction waiting{nullptr};
    bool reading = false;
    uint64_t generation = 0;
    bool closed = false;
};
}