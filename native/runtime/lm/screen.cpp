// Luigi's Mansion on one screen: the view's shape in the window, and where the player is. The game's top screen fills the view;
// its camera is widened for it (camera.cpp) and its interface placed in it (ui.cpp), both in the game's own code, so the picture
// the 3DS would squeeze into 400 x 240 is the whole view's and is only stretched back when it is shown. The touch screen is
// never shown: the game draws its panels on the top screen instead (ui.cpp).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "lm.h"
#include "lm/presentation.h"

namespace P = LM::Presentation;

namespace {

float aspect_now = 0.f;   // the view's aspect, easing to the wanted one (0: none yet)
double last_now = 0.0;

// The view's aspect for a window: with widescreen the window's own, 16:9 unless Ultrawide (up to 32:9) or Fill 16:10 (down to
// it) let it go further; in 4:3 mode 4:3; without either the 3DS's 5:3.
float Wanted(float w, float h) {
    if (P::aspect_4_3.load(std::memory_order_relaxed)) return P::FourThreeAspect;
    if (!P::widescreen.load(std::memory_order_relaxed)) return P::NativeAspect;
    if (h <= 0.f) return P::WideAspect;
    const float lo = P::fill_16_10.load(std::memory_order_relaxed) ? P::TallAspect : P::WideAspect;
    const float hi = P::ultrawide.load(std::memory_order_relaxed) ? P::UltraAspect : P::WideAspect;
    return std::clamp(w / h, lo, hi);
}

}  // namespace

extern "C" void lm_view_layout(float w, float h, float top[4]) {
    const float aspect = P::view_aspect.load(std::memory_order_relaxed);
    float vw = w, vh = std::floor(w / aspect);
    if (vh > h) { vh = h; vw = std::floor(h * aspect); }
    top[0] = std::floor((w - vw) / 2);
    top[1] = std::floor((h - vh) / 2);
    top[2] = vw;
    top[3] = vh;
}

extern "C" void lm_view_frame(int single, double now, float w, float h, float top[4]) {
    P::enabled.store(single != 0, std::memory_order_relaxed);
    const float want = single ? Wanted(w, h) : P::NativeAspect;
    const double dt = last_now > 0.0 ? std::clamp(now - last_now, 0.0, 0.1) : 0.0;
    last_now = now;
    if (aspect_now <= 0.f || dt <= 0.0) aspect_now = want;
    else if (aspect_now != want) {   // (about 0.3 s: a window resized, a setting changed)
        const float step = static_cast<float>(dt / 0.3) * std::fabs(want - aspect_now) + 0.002f;
        aspect_now = aspect_now < want ? std::min(want, aspect_now + step) : std::max(want, aspect_now - step);
    }
    P::view_aspect.store(aspect_now, std::memory_order_relaxed);
    lm_view_layout(w, h, top);
}

extern "C" int lm_single(void) { return P::enabled.load(std::memory_order_relaxed); }
extern "C" int lm_original(void) { return P::original.load(std::memory_order_relaxed) ? 1 : 0; }
extern "C" float lm_view_aspect(void) { return P::view_aspect.load(std::memory_order_relaxed); }
extern "C" int lm_view_wide(void) { return lm_view_aspect() > P::NativeAspect + .01f; }

// ---- where the player is ----
// A file of the game's read whole (layered_fs.cpp): a room's model tells the log where Luigi is, or is about to be
extern "C" void lm_scene_note(const char* path) {
    static const bool trace = std::getenv("PWR_LM_FILES") != nullptr;
    if (trace) std::fprintf(stderr, "[file] %s\n", path);
    static char last[64];
    const char* room = std::strstr(path, "mapmdl/");
    if (!room || !std::strstr(room, "room_") || !std::strcmp(last, room + 7)) return;
    std::snprintf(last, sizeof last, "%s", room + 7);
    std::fprintf(stderr, "[state] room loaded: %.*s\n", static_cast<int>(std::strcspn(last, ".")), last);
}
// Discord Rich Presence's two lines (discord.cpp)
extern "C" void lm_presence(char* details, int details_size, char* state, int state_size) {
    std::snprintf(details, static_cast<size_t>(details_size), "%s", lm_in_play() ? "Exploring the mansion" : "In a menu");
    std::snprintf(state, static_cast<size_t>(state_size), "%s", "");
}
