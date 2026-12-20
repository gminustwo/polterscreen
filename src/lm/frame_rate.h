// Copyright 2026 Polterscreen
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// The frame rate. Luigi's Mansion runs at 30 frames a second: its ghosts, its physics and its animations step once a frame.
// Above 30 the pictures between two of the game's frames are made from both (native/runtime/frame_interp.c): the game itself
// plays as it always did.

#pragma once

#include <array>
#include <atomic>
#include "common/common_types.h"

namespace LM::FrameRate {

inline constexpr int Native = 30;
inline constexpr std::array<int, 5> Choices{30, 60, 90, 120, 144};

/// Frames per second chosen by the player.
inline std::atomic<int> target{0};
/// Pictures shown, for the FPS counter.
inline std::atomic<u64> game_frames{0};

} // namespace LM::FrameRate
