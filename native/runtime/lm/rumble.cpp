// The controller's rumble. The 3DS has none: these are this port's, from what happens to Luigi. The Poltergust 3000 hums in the hands
// while it draws in or blows out; a hit shakes by how much health it took; and, if the player wants it, his heart beats while little
// is left. Nothing while the settings are open, in the game's menus or with the window behind others.
#include <SDL.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include "lm.h"
extern "C" {
#include "input.h"
int lm_overlay_visible(void);          // overlay_host.cpp
int lm_player_health(int* most);       // cheats.cpp
}

namespace {
std::atomic<SDL_GameController*> pad{nullptr};
std::atomic<int> level{2}, heartbeat{0};
double hit_until = 0.0, hit_from = 0.0; float hit = 0.f;
Uint16 sent_low = 0, sent_high = 0;
double sent_at = 0.0;
double Now() { return static_cast<double>(SDL_GetPerformanceCounter()) / static_cast<double>(SDL_GetPerformanceFrequency()); }
void Send(SDL_GameController* p, float low, float high, double now) {
    const float k = level.load() == 1 ? .45f : level.load() == 2 ? .75f : 1.f;
    const Uint16 l = static_cast<Uint16>(std::clamp(low * k, 0.f, 1.f) * 65535.f), h = static_cast<Uint16>(std::clamp(high * k, 0.f, 1.f) * 65535.f);
    if (l == sent_low && h == sent_high && (now - sent_at < .4 || (!l && !h))) return;   // (a Bluetooth pad's queue: only changes, and a long one kept up)
    SDL_GameControllerRumble(p, l, h, l || h ? 600 : 0);
    sent_low = l; sent_high = h; sent_at = now;
}
}  // namespace

extern "C" int lm_rumble_level(void) { return level.load(); }
extern "C" void lm_set_rumble_level(int l) { level.store(std::clamp(l, 0, 3)); }
extern "C" int lm_rumble_heartbeat(void) { return heartbeat.load(); }
extern "C" void lm_set_rumble_heartbeat(int on) { heartbeat.store(on != 0); }
extern "C" void lm_rumble_pad(SDL_GameController* p) {
    if (SDL_GameController* was = pad.exchange(p); was && was != p && (sent_low || sent_high)) SDL_GameControllerRumble(was, 0, 0, 0);
    sent_low = sent_high = 0;
}
extern "C" void lm_rumble_frame(void) {   // main.c, each tick
    SDL_GameController* p = pad.load();
    if (!p) return;
    const double now = Now();
    int most = 0; const int health = lm_player_health(&most);
    static int last = -1;
    if (health >= 0 && last > health && last - health < 200) { hit = std::clamp(.45f + static_cast<float>(last - health) / 40.f, .45f, 1.f); hit_from = now; hit_until = now + .18 + (last - health) * .01; }
    last = health;
    if (!level.load() || lm_overlay_visible() || !SDL_GetKeyboardFocus()) { Send(p, 0.f, 0.f, now); return; }
    float low = 0.f, high = 0.f;
    if (lm_in_play()) {
        const uint32_t b = input_buttons();
        if (b & (1u << 8 | 1u << 15)) { const float flutter = .5f + .5f * std::sin(static_cast<float>(now) * 47.f); low = .10f; high = .12f + .06f * flutter; }   // R, ZR
        else if (b & (1u << 9)) high = .14f;                                                                                                                    // L
        if (heartbeat.load() && most > 0 && health > 0 && health * 5 <= most) {   // two beats a second and a bit
            const double t = std::fmod(now, .95);
            if (t < .07 || (t > .2 && t < .27)) low = std::max(low, .4f);
        }
    }
    if (now < hit_until) { const float fade = 1.f - static_cast<float>((now - hit_from) / std::max(hit_until - hit_from, .01)); low = std::max(low, hit * (.4f + .6f * fade)); high = std::max(high, hit * .6f * fade); }
    Send(p, low, high, now);
}
