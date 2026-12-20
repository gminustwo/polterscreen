// The CHEATS tab (lm/cheats.h).
#include <cstdio>
#include "lm.h"
#include "lm/cheats.h"
#include "cpu.h"

extern "C" void lm_cheats_install(void) {}
extern "C" void lm_cheats_frame(double) {}
extern "C" void lm_cheats_reset(void) {}
extern "C" int lm_game_hook(CPU*) { return 0; }
