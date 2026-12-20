// Copyright 2026 Polterscreen
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// The cheats the player has on (the CHEATS tab); native/runtime/lm/cheats.cpp makes them.

#pragma once

#include <atomic>
#include "common/common_types.h"

namespace LM::Cheats {

enum Flag : u32 {
    InfiniteHealth = 1 << 0,  ///< Luigi loses no health
    InfiniteElement = 1 << 1, ///< The element in the Poltergust 3000 (fire, water, ice) never runs out
    QuickCapture = 1 << 2,    ///< A ghost's heart runs out in a moment once it is being vacuumed
};

inline std::atomic<u32> enabled{0};

} // namespace LM::Cheats
