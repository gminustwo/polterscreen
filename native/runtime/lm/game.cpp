// The port's hooks in the game's code, set once the native code is loaded and before the game runs. Each module checks that the
// code it hooks is this game's as it knows it.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "lm.h"
#include "cpu.h"

extern "C" void lm_camera_install(void);   // camera.cpp
extern "C" void lm_ui_install(void);       // ui.cpp
extern "C" void lm_cheats_install(void);   // cheats.cpp

namespace {
}  // namespace

// PWR_LM_HOOKLOG=<hex addr>,... (a test, for finding the game's functions): each function's first 12 calls with
// distinct r0, their r0-r3 and lr
extern "C" void lm_hooklog_install(void) {
    const char* e = std::getenv("PWR_LM_HOOKLOG");
    if (!e) return;
    for (const char* p = e; *p;) {
        char* end;
        const uint32_t a = static_cast<uint32_t>(std::strtoul(p, &end, 16));
        if (end == p) break;
        p = *end == ',' ? end + 1 : end;
        rt_add_call_hook(a, [](CPU* c) {
            static uint32_t seen[64][13];
            const uint32_t a = c->r[15];   // (the hooked function's address)
            const uint32_t slot = (a >> 2) & 63;
            uint32_t* s = seen[slot];
            if (s[0] >= 12) return;
            for (uint32_t i = 1; i <= s[0]; i++) if (s[i] == c->r[0]) return;
            s[++s[0]] = c->r[0];
            std::fprintf(stderr, "hooklog: %06x r0 %08x r1 %08x r2 %08x r3 %08x lr %08x\n", a, c->r[0], c->r[1], c->r[2],
                         c->r[3], c->r[14]);
            // PWR_LM_HOOKLOG_FLOATS=<hex offset>:<count>: that many floats from r0 + offset too
            if (const char* f = std::getenv("PWR_LM_HOOKLOG_FLOATS"); f && c->r[0] >= 0x00100000u && c->r[0] < 0x20000000u) {
                char* x;
                const uint32_t off = static_cast<uint32_t>(std::strtoul(f, &x, 16));
                const int n = *x == ':' ? std::atoi(x + 1) : 8;
                for (int reg = 0; reg < 3; reg++) {   // (r0, r1 and r2 where they point into memory)
                    const uint32_t base = c->r[reg];
                    if (base < 0x00100000u || base >= 0x20000000u) continue;
                    std::fprintf(stderr, "hooklog:   r%d+%x:", reg, off);
                    for (int i = 0; i < n && i < 32; i++) {
                        float v;
                        const uint32_t w = rd32(base + off + 4u * static_cast<uint32_t>(i));
                        std::memcpy(&v, &w, 4);
                        std::fprintf(stderr, " %g", v);
                    }
                    std::fprintf(stderr, "\n");
                }
            }
        });
    }
}
extern "C" void lm_game_install(void) {
    lm_hooklog_install();
    lm_camera_install();
    lm_ui_install();
    lm_cheats_install();
}
