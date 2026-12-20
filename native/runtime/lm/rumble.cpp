// The controller's rumble.
#include <SDL.h>
#include <algorithm>
#include "lm.h"

namespace {
SDL_GameController* pad;
int level = 2, heartbeat = 0;
}
extern "C" int lm_rumble_level(void) { return level; }
extern "C" void lm_set_rumble_level(int l) { level = std::clamp(l, 0, 3); }
extern "C" int lm_rumble_heartbeat(void) { return heartbeat; }
extern "C" void lm_set_rumble_heartbeat(int on) { heartbeat = on != 0; }
extern "C" void lm_rumble_pad(SDL_GameController* p) { pad = p; }
extern "C" void lm_rumble_frame(void) {}
