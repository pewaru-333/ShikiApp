#pragma once

#include "core/PlayerTypes.h"
#include "SubtitleProbe.h"

namespace shiki {

inline winrt::fire_and_forget cancelLater(IAsyncInfo operation, ThreadPoolTimer timer) {
    try {
        MtaLifetime mta;
        co_await winrt::resume_background();
        cancel(timer);
        cancel(operation);
    } catch (...) {
        cancel(timer);
        cancel(operation);
    }
}

class SubtitleDownload : public std::enable_shared_from_this<SubtitleDownload> {
public:
    UINT codePage = CP_UTF8;
    SubtitleFormat format = SubtitleFormat::Unknown;

    ~SubtitleDownload() {
        finish(E_ABORT);
    }

    void start() {
        check();
        const auto weak = weak_from_this();
        ThreadPoolTimer next{nullptr};
        try {
            next = ThreadPoolTimer::CreateTimer([weak](auto const &) noexcept {
                if (auto self = weak.lock()) {
                    self->finish(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
                }
            }, std::chrono::seconds(15));
            {
                std::lock_guard guard(mutex);
                if (!finished) {
                    timer = std::exchange(next, nullptr);
                }
            }
        } catch (...) {
            cancel(next);
            throw;
        }
        cancel(next);
        check();
    }

    void watch(IAsyncInfo value) {
        IAsyncInfo previous{nullptr};
        HRESULT error;
        {
            std::lock_guard guard(mutex);
            error = finished ? (FAILED(result) ? result : E_ABORT) : S_OK;
            if (SUCCEEDED(error)) {
                previous = std::exchange(operation, value);
            }
        }
        if (FAILED(error)) {
            cancel(value);
            throw hresult_error(error);
        }
    }

    void check() {
        HRESULT error;
        {
            std::lock_guard guard(mutex);
            error = result;
            if (!finished && std::chrono::steady_clock::now() >= deadline) {
                error = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            }
        }
        if (FAILED(error)) {
            finish(error);
            throw hresult_error(error);
        }
    }

    HRESULT finish(HRESULT error) noexcept {
        IAsyncInfo pending{nullptr};
        ThreadPoolTimer timeout{nullptr};
        try {
            {
                std::lock_guard guard(mutex);
                if (finished) {
                    return result;
                }
                if (SUCCEEDED(error) && std::chrono::steady_clock::now() >= deadline) {
                    error = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
                }
                finished = true;
                result = error;
                pending = std::exchange(operation, nullptr);
                timeout = std::exchange(timer, nullptr);
            }
            if (SUCCEEDED(error)) {
                pending = nullptr;
            }
            if (pending || timeout) {
                cancelLater(pending, timeout);
            }
        } catch (...) {
            cancel(timeout);
            cancel(pending);
            return E_FAIL;
        }
        return error;
    }

private:
    std::mutex mutex;
    IAsyncInfo operation{nullptr};
    ThreadPoolTimer timer{nullptr};
    std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(15);
    HRESULT result = S_OK;
    bool finished = false;
};
}