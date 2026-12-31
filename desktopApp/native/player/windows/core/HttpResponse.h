#pragma once

#include "PlayerTypes.h"

namespace shiki {

struct HttpResponseScope {
    winrt::Windows::Web::Http::HttpResponseMessage response{nullptr};
    IInputStream stream{nullptr};

    HttpResponseScope() = default;
    HttpResponseScope(HttpResponseScope const &) = delete;
    HttpResponseScope &operator=(HttpResponseScope const &) = delete;

    ~HttpResponseScope() {
        try {
            if (stream) {
                stream.Close();
            }
        } catch (...) {
        }
        try {
            if (response) {
                response.Close();
            }
        } catch (...) {
        }
    }
};
}