// The CHEATS tab (lm/cheats.h), and what of the player the controller's rumble follows (rumble.cpp), read on the game's thread each
// frame (ui.cpp). The game's two players are at 0x49E6C4: Luigi and, in co-op, Gooigi. In each: health and the most of it (+0x48,
// +0x4A, 16 bits), the element in the Poltergust (+0x5C: 1 none, then fire, water, ice) and how much of it is left (+0x50).
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include "lm.h"
#include "lm/cheats.h"
#include "cpu.h"
extern "C" uint32_t k_region_state(uint32_t addr);   // kernel.c

namespace {
constexpr GameAddr Players{0x49E6C4};
constexpr uint32_t Health = 0x48, MostHealth = 0x4A, ElementLeft = 0x50, Element = 0x5C;
std::atomic<int> health_now{-1}, health_most{0};
}  // namespace

extern "C" void lm_cheats_install(void) {}
extern "C" void lm_cheats_reset(void) {}
extern "C" int lm_game_hook(CPU*) { return 0; }
extern "C" void lm_cheats_frame(double) {}

extern "C" void lm_player_frame(void) {
    const uint32_t on = LM::Cheats::enabled.load(std::memory_order_relaxed);
    static float full[2]; static uint8_t had[2];
    for (uint32_t i = 0; i < 2; i++) {
        const uint32_t p = rd32(Players + 4 * i);
        if (p < 0x100000 || !k_region_state(p)) { if (!i) health_now.store(-1, std::memory_order_relaxed); had[i] = 0; continue; }
        const int now = static_cast<int16_t>(rd16(p + Health)), most = static_cast<int16_t>(rd16(p + MostHealth));
        if (on & LM::Cheats::InfiniteHealth && now > 0 && most > 0 && now < most && most <= 999) wr16(p + Health, static_cast<uint32_t>(most));
        if (!i) { health_now.store(now, std::memory_order_relaxed); health_most.store(most, std::memory_order_relaxed); }
        // the element: kept at the most there has been of it since it was drawn in
        const uint8_t kind = g_mem[p + Element];
        float left; std::memcpy(&left, g_mem + p + ElementLeft, 4);
        if (kind != had[i] || !(left >= 0.f)) { had[i] = kind; full[i] = left; }
        if (left > full[i]) full[i] = left;
        else if (on & LM::Cheats::InfiniteElement && kind >= 2 && kind <= 4 && left < full[i]) std::memcpy(g_mem + p + ElementLeft, &full[i], 4);
    }
}
extern "C" int lm_player_health(int* most) { *most = health_most.load(std::memory_order_relaxed); return health_now.load(std::memory_order_relaxed); }
