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
    FastWalk = 1 << 2,        ///< Luigi walks twice as fast
    NoFright = 1 << 3,        ///< Luigi doesn't flinch when a ghost appears
    InstantCapture = 1 << 4,  ///< A ghost in the Poltergust's pull loses all its health at once
    BiffDown = 1 << 5,        ///< Biff Atlas goes down as a punching bag's last hit would put him, each time he is up
};

inline std::atomic<u32> enabled{0};

} // namespace LM::Cheats
