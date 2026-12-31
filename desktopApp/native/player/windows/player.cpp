#include "core/Player.h"
#include <mfapi.h>
#include <condition_variable>

using shiki::Player;
using shiki::PlayerStatus;
using shiki::LoadOptions;
using Handle = std::shared_ptr<Player> *;

#define API extern "C" __declspec(dllexport)

namespace {
    std::mutex runtimeMutex;
    std::condition_variable runtimeIdle;
    CO_MTA_USAGE_COOKIE mtaCookie = nullptr;
    unsigned runtimeUsers = 0;
    bool stopping = false;
}

shiki::MtaLifetime::MtaLifetime() {
    std::lock_guard guard(runtimeMutex);
    if (stopping) throw hresult_error(RO_E_CLOSED);
    if (!mtaCookie) {
        check_hresult(CoIncrementMTAUsage(&mtaCookie));
        const auto result = MFStartup(MF_VERSION);
        if (FAILED(result)) {
            CoDecrementMTAUsage(std::exchange(mtaCookie, nullptr));
            throw_hresult(result);
        }
    }
    ++runtimeUsers;
}

shiki::MtaLifetime::~MtaLifetime() {
    std::lock_guard guard(runtimeMutex);
    if (--runtimeUsers == 0) runtimeIdle.notify_all();
}

API void shutdown_media() noexcept {
    std::unique_lock guard(runtimeMutex);
    stopping = true;
    if (!mtaCookie) return;
    if (!runtimeIdle.wait_for(guard, std::chrono::seconds{5}, [] { return runtimeUsers == 0; })) return;
    auto usage = std::exchange(mtaCookie, nullptr);
    guard.unlock();
    MFShutdown();
    winrt::clear_factory_cache();
    CoDecrementMTAUsage(usage);
}

API int player_status_size() noexcept {
    return static_cast<int>(sizeof(PlayerStatus));
}

API void *create() noexcept {
    try {
        return new std::shared_ptr<Player>(std::make_shared<Player>());
    } catch (...) {
        return nullptr;
    }
}

API void set_player_callbacks(Handle handle, shiki::StateCallback state, shiki::FrameCallback frame,
    shiki::SubtitleCallback subtitle, shiki::FailureCallback failure) noexcept {
    if (!handle || !*handle) return;
    try {
        (*handle)->setCallbacks(state, frame, subtitle, failure);
    } catch (...) {
    }
}

API void destroy(Handle handle) noexcept {
    if (!handle) {
        return;
    }
    if (*handle) {
        (*handle)->close();
    }
    delete handle;
}

API int load_options_size() noexcept {
    return static_cast<int>(sizeof(LoadOptions));
}

API int load_source(Handle handle, LoadOptions const *options) noexcept {
    constexpr double maxPosition = static_cast<double>(std::numeric_limits<int64_t>::max()) / 10000000.0;
    if (!handle || !*handle || !options || !options->valid(maxPosition)) return E_INVALIDARG;
    return (*handle)->load(*options);
}

API int control(Handle handle, int command, double value) noexcept {
    if (!handle || !*handle) {
        return E_INVALIDARG;
    }
    return (*handle)->control(command, value);
}

API int resize(Handle handle, int width, int height, int zoomed) noexcept {
    if (!handle || !*handle) {
        return E_INVALIDARG;
    }
    return (*handle)->resize(width, height, zoomed != 0);
}

API int subtitle_select(Handle handle, int index, int selection) noexcept {
    if (!handle || !*handle) {
        return E_INVALIDARG;
    }
    return (*handle)->subtitle(index, selection);
}