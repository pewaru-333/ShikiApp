#pragma once

#include "LoadOptions.h"
#include "PlayerApi.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>
#include <windows.h>
#include <combaseapi.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Core.h>
#include <winrt/Windows.Media.MediaProperties.h>
#include <winrt/Windows.Media.Playback.h>
#include <winrt/Windows.Media.Streaming.Adaptive.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.System.Threading.h>
#include <winrt/Windows.Web.Http.Headers.h>
#include <winrt/Windows.Web.Http.h>
#include <winrt/base.h>

namespace shiki {

using namespace winrt;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Media::Core;
using namespace winrt::Windows::Media::Playback;
using namespace winrt::Windows::Media::Streaming::Adaptive;
using namespace winrt::Windows::Storage::Streams;

template <typename T>
inline void cancel(T &operation) noexcept {
    auto previous = std::exchange(operation, nullptr);
    if (previous) {
        try {
            previous.Cancel();
        } catch (...) {
        }
    }
}

class MtaLifetime {
public:
    MtaLifetime();
    ~MtaLifetime();

    MtaLifetime(MtaLifetime const &) = delete;
    MtaLifetime &operator=(MtaLifetime const &) = delete;
};

using winrt::Windows::System::Threading::ThreadPoolTimer;
using RequestHeaders = std::vector<std::pair<hstring, hstring>>;

inline bool equalsIgnoreCase(std::wstring_view left, std::wstring_view right) noexcept {
    return left.size() == right.size() &&
        CompareStringOrdinal(left.data(), static_cast<int>(left.size()),
            right.data(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

inline int httpStatus(HRESULT error) {
    const int code = HRESULT_CODE(error);
    return HRESULT_FACILITY(error) == FACILITY_HTTP && code >= 400 && code < 600 ? code : 0;
}

inline std::chrono::milliseconds retryDelay(winrt::Windows::Web::Http::HttpResponseMessage const &response, unsigned attempt) {
    using namespace std::chrono;
    if (!response || attempt >= 2) return {};
    const int code = static_cast<int>(response.StatusCode());
    if (code != 408 && code != 429 && code != 500 && code != 502 && code != 503 && code != 504) return {};

    const milliseconds backoff{400 << attempt};
    try {
        const auto retry = response.Headers().RetryAfter();
        if (!retry) return backoff;
        milliseconds delay{};
        if (const auto delta = retry.Delta()) {
            delay = duration_cast<milliseconds>(delta.Value());
        } else if (const auto date = retry.Date()) {
            delay = duration_cast<milliseconds>(date.Value() - winrt::clock::now());
        }
        return delay > seconds{4} ? milliseconds{} : std::max(backoff, delay);
    } catch (hresult_error const &) {
        return backoff;
    }
}
}