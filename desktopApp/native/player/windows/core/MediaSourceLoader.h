#pragma once

#include "PlayerTypes.h"

namespace shiki {

class Player;

class MediaSourceLoader {
public:
    explicit MediaSourceLoader(LoadOptions const &options);
    static winrt::fire_and_forget load(std::weak_ptr<Player> owner, MediaSourceLoader request, uint64_t expected);

private:
    bool adaptive() const;
    winrt::Windows::Web::Http::HttpClient client() const;
    void detect();

    Uri uri;
    StreamFormat format;
    hstring mime{L"video/mp4"};
    std::shared_ptr<RequestHeaders> headers = std::make_shared<RequestHeaders>();
    RequestHeaders scoped;
};
}