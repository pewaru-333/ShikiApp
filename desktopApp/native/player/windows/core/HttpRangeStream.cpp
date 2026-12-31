#include "HttpRangeStream.h"
#include "HttpResponse.h"

namespace shiki {
namespace {
using namespace winrt::Windows::Web::Http;

constexpr uint32_t blockSize = 1024 * 1024;

IAsyncOperation<IBuffer> fetch(Uri uri, HttpClient client, uint64_t offset, std::shared_ptr<RangeCache> cache) {
    auto cancellation = co_await winrt::get_cancellation_token();
    cancellation.enable_propagation();
    const auto length = cache->size ? std::min<uint64_t>(blockSize, cache->size - offset) : blockSize;
    const auto range = L"bytes=" + to_hstring(offset) + L"-" + to_hstring(offset + length - 1);
    HttpResponseScope connection;
    for (unsigned attempt = 0;; ++attempt) {
        if (cancellation()) throw hresult_canceled();
        HttpRequestMessage request(HttpMethod::Get(), uri);
        if (!request.Headers().TryAppendWithoutValidation(L"Range", range)) throw hresult_invalid_argument();
        if (!cache->etag.empty() && !request.Headers().TryAppendWithoutValidation(L"If-Match", cache->etag)) {
            throw hresult_invalid_argument();
        }
        connection.response = co_await client.SendRequestAsync(request, HttpCompletionOption::ResponseHeadersRead);
        const auto delay = retryDelay(connection.response, attempt);
        if (!delay.count()) break;
        connection.response.Close();
        connection.response = nullptr;
        co_await winrt::resume_after(delay);
    }
    connection.response.EnsureSuccessStatusCode();
    const auto content = connection.response.Content();
    const auto headers = content.Headers();
    const auto declared = headers.ContentLength();
    const auto responseHeaders = connection.response.Headers();
    const auto tag = responseHeaders.HasKey(L"ETag") ? responseHeaders.Lookup(L"ETag") : hstring{};
    if (!cache->etag.empty() && !tag.empty() && tag != cache->etag) {
        throw hresult_error(HRESULT_FROM_WIN32(ERROR_FILE_INVALID));
    }

    uint64_t size;
    uint32_t count;
    if (connection.response.StatusCode() == HttpStatusCode::PartialContent) {
        const auto header = headers.ContentRange();
        if (!header || !equalsIgnoreCase(header.Unit(), L"bytes")) throw hresult_error(E_INVALIDARG);
        const auto first = header.FirstBytePosition();
        const auto last = header.LastBytePosition();
        const auto total = header.Length();
        if (!first || !last || !total || first.Value() != offset || last.Value() < offset ||
            last.Value() >= total.Value() || last.Value() - offset >= length ||
            (cache->size && total.Value() != cache->size)) {
            throw hresult_error(E_INVALIDARG);
        }
        size = total.Value();
        count = static_cast<uint32_t>(last.Value() - offset + 1);
        if (declared && declared.Value() != count) throw hresult_error(E_INVALIDARG);
    } else if (connection.response.StatusCode() == HttpStatusCode::Ok && !cache->size && !offset &&
               declared && declared.Value() && declared.Value() <= blockSize) {
        size = declared.Value();
        count = static_cast<uint32_t>(size);
    } else {
        throw hresult_error(E_NOTIMPL);
    }

    connection.stream = co_await content.ReadAsInputStreamAsync();
    auto data = co_await connection.stream.ReadAsync(Buffer(count), count, InputStreamOptions::None);
    if (data.Length() != count) throw hresult_error(HRESULT_FROM_WIN32(ERROR_HANDLE_EOF));
    if (!cache->size) {
        cache->size = size;
        if (tag.size() >= 2 && tag.front() == L'"' && tag.back() == L'"') cache->etag = tag;
        const auto type = content.Headers().ContentType();
        if (type) cache->mime = type.MediaType();
    }
    if (cancellation()) throw hresult_canceled();
    cache->put(offset, data);
    co_return data;
}
}

struct RangeCache::Pending : std::enable_shared_from_this<Pending> {
    winrt::handle ready{check_pointer(CreateEventW(nullptr, TRUE, FALSE, nullptr))};
    IAsyncOperation<IBuffer> request{nullptr};
    IBuffer data{nullptr};
    HRESULT error = E_PENDING;

    ~Pending() { cancel(request); }

    void complete(HRESULT status) noexcept {
        error = status;
        SetEvent(ready.get());
    }

    void start(Uri const &uri, HttpRangeStream::HttpClient const &client, uint64_t offset,
               std::shared_ptr<RangeCache> const &cache) noexcept {
        try {
            request = fetch(uri, client, offset, cache);
            request.Completed([weak = weak_from_this()](auto const &sender, auto) noexcept {
                if (auto block = weak.lock()) {
                    try {
                        block->data = sender.GetResults();
                        block->complete(S_OK);
                    } catch (...) {
                        block->complete(to_hresult());
                    }
                }
            });
        } catch (...) {
            complete(to_hresult());
        }
    }

    static IAsyncAction wait(std::shared_ptr<Pending> pending) {
        auto cancellation = co_await winrt::get_cancellation_token();
        cancellation.enable_propagation();
        co_await winrt::resume_on_signal(pending->ready.get());
        check_hresult(pending->error);
    }
};

RangeCache::Lookup RangeCache::find(uint64_t offset) {
    std::lock_guard guard(mutex);
    for (auto const &entry : blocks) {
        if (offset >= entry.start && offset - entry.start < entry.data.Length()) {
            return {entry.start, entry.data, {}};
        }
    }

    const auto start = alignBlocks ? offset - offset % blockSize : offset;
    std::erase_if(requests, [](auto const &entry) { return entry.second.expired(); });
    for (auto const &[key, weak] : requests) {
        if (key == start) {
            if (auto pending = weak.lock()) return {start, nullptr, std::move(pending)};
        }
    }

    auto pending = std::make_shared<Pending>();
    requests.emplace_back(start, pending);
    return {start, nullptr, std::move(pending), true};
}

void RangeCache::put(uint64_t start, IBuffer const &bytes) {
    std::lock_guard guard(mutex);
    if (bytes.Length() < std::min<uint64_t>(blockSize, size - start)) alignBlocks = false;
    for (auto &entry : blocks) {
        if (entry.start == start) {
            entry.data = bytes;
            return;
        }
    }
    if (blocks.size() == maxBlocks) blocks.erase(blocks.begin());
    blocks.push_back({start, bytes});
}

double RangeCache::buffered(double position) {
    std::lock_guard guard(mutex);
    auto end = static_cast<uint64_t>(std::clamp(position, 0.0, 1.0) * size);
    for (size_t i = 0; i < blocks.size(); ++i) {
        const auto before = end;
        for (auto const &entry : blocks) {
            if (entry.start <= end) end = std::max(end, entry.start + entry.data.Length());
        }
        if (end == before) break;
    }
    return size ? static_cast<double>(end) / size : 0;
}

IAsyncOperation<IRandomAccessStream> HttpRangeStream::open(Uri address, HttpClient http, std::shared_ptr<RangeCache> cache) {
    auto cancellation = co_await winrt::get_cancellation_token();
    cancellation.enable_propagation();
    co_await fetch(address, http, 0, cache);
    co_return winrt::make<HttpRangeStream>(address, http, cache, 0ULL);
}

HttpRangeStream::HttpRangeStream(Uri const &address, HttpClient const &http, std::shared_ptr<RangeCache> shared, uint64_t offset)
    : uri(address), client(http), cache(std::move(shared)), position(offset) {}

void HttpRangeStream::checkOpen() const {
    if (closed) throw hresult_error(RO_E_CLOSED);
}

uint64_t HttpRangeStream::Position() {
    std::lock_guard guard(mutex);
    checkOpen();
    return position;
}

void HttpRangeStream::Seek(uint64_t value) {
    IAsyncAction previous{nullptr};
    {
        std::lock_guard guard(mutex);
        checkOpen();
        position = value;
        ++generation;
        reading = false;
        previous = std::exchange(waiting, nullptr);
    }
    cancel(previous);
}

IRandomAccessStream HttpRangeStream::cloneAt(uint64_t offset) {
    checkOpen();
    return winrt::make<HttpRangeStream>(uri, client, cache, offset);
}

IRandomAccessStream HttpRangeStream::CloneStream() {
    std::lock_guard guard(mutex);
    return cloneAt(0);
}

IInputStream HttpRangeStream::GetInputStreamAt(uint64_t offset) {
    std::lock_guard guard(mutex);
    return cloneAt(offset).as<IInputStream>();
}

IAsyncAction HttpRangeStream::waitForBlock(RangeCache::Lookup const &block, uint64_t expected) {
    if (block.leader) block.pending->start(uri, client, block.start, cache);
    auto operation = RangeCache::Pending::wait(block.pending);
    {
        std::lock_guard guard(mutex);
        if (expected == generation) {
            waiting = operation;
            return operation;
        }
    }
    cancel(operation);
    throw hresult_canceled();
}

void HttpRangeStream::finishRead(uint64_t expected) noexcept {
    std::lock_guard guard(mutex);
    if (expected == generation) {
        ++generation;
        waiting = nullptr;
        reading = false;
    }
}

IAsyncOperationWithProgress<IBuffer, uint32_t> HttpRangeStream::ReadAsync(
    IBuffer buffer, uint32_t count, InputStreamOptions options) {
    const auto lifetime = get_strong();
    auto cancellation = co_await winrt::get_cancellation_token();
    cancellation.enable_propagation();
    if (count > buffer.Capacity()) throw hresult_invalid_argument();
    buffer.Length(0);

    const auto length = cache->size;
    uint64_t expected, offset;
    {
        std::lock_guard guard(mutex);
        checkOpen();
        if (reading) throw hresult_error(E_ILLEGAL_METHOD_CALL);
        if (position >= length || !count) co_return buffer;
        reading = true;
        expected = ++generation;
        offset = position;
    }

    struct ReadGuard {
        HttpRangeStream &owner;
        uint64_t id;
        ~ReadGuard() { owner.finishRead(id); }
    } guardRead{*this, expected};
    cancellation.callback([weak = get_weak(), expected]() noexcept {
        if (auto owner = weak.get()) owner->finishRead(expected);
    });

    uint32_t copied = 0;
    while (copied < count && offset < length) {
        if (cancellation()) throw hresult_canceled();
        auto block = cache->find(offset);
        if (!block.data) {
            co_await waitForBlock(block, expected);
            block.data = block.pending->data;
            std::lock_guard guard(mutex);
            if (expected != generation) throw hresult_canceled();
            waiting = nullptr;
        }
        const auto index = static_cast<uint32_t>(offset - block.start);
        const auto available = block.data.Length();
        if (index >= available) continue;
        const auto bytes = std::min(count - copied, available - index);
        std::memcpy(buffer.data() + copied, block.data.data() + index, bytes);
        copied += bytes;
        offset += bytes;
        if (options == InputStreamOptions::Partial) break;
    }
    {
        std::lock_guard guard(mutex);
        if (expected != generation || cancellation()) throw hresult_canceled();
        position = offset;
    }
    buffer.Length(copied);
    co_return buffer;
}

void HttpRangeStream::Close() noexcept {
    IAsyncAction previous{nullptr};
    {
        std::lock_guard guard(mutex);
        closed = true;
        ++generation;
        reading = false;
        previous = std::exchange(waiting, nullptr);
    }
    cancel(previous);
}
}