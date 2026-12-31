#include "core/Player.h"

using namespace shiki;

namespace {
std::atomic<bool> stopping{false};
}

#define API extern "C" __attribute__((visibility("default")))

API void shutdown_media() noexcept {
    stopping = true;
}

API int player_status_size() noexcept {
    return static_cast<int>(sizeof(PlayerStatus));
}

API Player* create() noexcept {
    try {
        if (stopping || !gst_init_check(nullptr, nullptr, nullptr)) return nullptr;
        return new Player();
    } catch (...) {
        return nullptr;
    }
}

API void set_player_callbacks(Player* player, StateCallback state, FrameCallback frame,
                          SubtitleCallback subtitle, FailureCallback error) noexcept {
    if (player) player->setCallbacks(state, frame, subtitle, error);
}

API void destroy(Player* player) noexcept {
    delete player;
}

API int load_options_size() noexcept {
    return static_cast<int>(sizeof(LoadOptions));
}

API int load_source(Player* player, const LoadOptions* options) noexcept {
    if (stopping || !player || !options || !options->valid(Player::maxPosition())) return -1;
    try {
        return player->load(*options);
    } catch (...) {
        return -1;
    }
}

API int control(Player* player, int command, double value) noexcept {
    if (!player || !std::isfinite(value)) return -1;
    return player->control(static_cast<Command>(command), value);
}

API int resize(Player* player, int width, int height, int zoomed) noexcept {
    if (!player || width <= 0 || height <= 0) return -1;
    return player->resize(width, height, zoomed != 0);
}

API int subtitle_select(Player* player, int index, int selection) noexcept {
    return player ? player->selectSubtitle(index, selection) : -1;
}
