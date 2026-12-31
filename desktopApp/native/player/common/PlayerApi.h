#pragma once

#include <cstddef>
#include <cstdint>

namespace shiki {

enum class Command : int {
    Play = 0,
    Pause = 1,
    SetVolume = 2,
    SetSpeed = 3,
    Seek = 4,
    SelectAudio = 5,
    Stop = 6
};

enum class PlaybackState : int32_t {
    Idle = 0,
    Opening,
    Buffering,
    Playing,
    Paused
};

struct PlayerStatus {
    int32_t opened;
    int32_t reserved = 0;
    int32_t ended;
    PlaybackState playbackState;
    double position;
    double duration;
    int32_t width;
    int32_t height;
    double buffered;
    double speed;
    int64_t seekId;
    int32_t audioIndex = -1;

    bool operator==(PlayerStatus const &) const = default;
};

static_assert(sizeof(PlayerStatus) == 72 && alignof(PlayerStatus) == 8);
static_assert(offsetof(PlayerStatus, opened) == 0);
static_assert(offsetof(PlayerStatus, reserved) == 4);
static_assert(offsetof(PlayerStatus, ended) == 8);
static_assert(offsetof(PlayerStatus, playbackState) == 12);
static_assert(offsetof(PlayerStatus, position) == 16);
static_assert(offsetof(PlayerStatus, duration) == 24);
static_assert(offsetof(PlayerStatus, width) == 32);
static_assert(offsetof(PlayerStatus, height) == 36);
static_assert(offsetof(PlayerStatus, buffered) == 40);
static_assert(offsetof(PlayerStatus, speed) == 48);
static_assert(offsetof(PlayerStatus, seekId) == 56);
static_assert(offsetof(PlayerStatus, audioIndex) == 64);

using StateCallback = void (*)(int64_t, PlayerStatus const*);
using FrameCallback = void (*)(int64_t, uint8_t const*, int, int, int);
using SubtitleCallback = void (*)(int64_t, int, int, int);
using FailureCallback = void (*)(int64_t, int, int, int);
}
