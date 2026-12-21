// The game's camera for a view wider (or taller) than the 3DS's, and the camera zoom.
//
// The camera (GzKit's; its methods at 0x46BE20) keeps its vertical field of view (+0x174, degrees), its aspect (+0x178, 5:3), near
// and far. Each frame its update (0x3B4148) compares those two with the ones it last used (+0x23C, +0x240) and, when one
// changed, makes the projection and the four planes its culling uses from them (0x11EC04). So the view's own aspect put there
// before the update is all a wide view needs: the game draws the room as far as the view reaches, and leaves out what lies
// beyond it, as on the 3DS.
//
// Not quite all: earlier in the frame the camera's controller (0x1A5A3C) puts the 5:3 back (0x1A5C08) and builds another
// projection from it (0x280C44, into +0x1EC), and what decides whether a room's things are drawn at all (vases, cobwebs) reads
// that one. With it at 5:3 they were left out a little beyond the 3DS's screen, inside a wider view, and came into sight only
// as the camera neared them. That projection now gets the view's aspect (and the zoom) too. PWR_LM_CULL_5_3=1: as before.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "lm.h"
#include "lm/presentation.h"
#include "cpu.h"
extern "C" uint32_t k_region_state(uint32_t addr);   // kernel.c: 0 outside the game's memory

namespace P = LM::Presentation;

namespace {

constexpr GameAddr Update{0x3B4148}, MainCamera{0x4BFEF0};
constexpr uint32_t Fov = 0x174, Aspect = 0x178, UsedAspect = 0x23C, UsedFov = 0x240;

float Rf(uint32_t a) { float f; std::memcpy(&f, g_mem + a, 4); return f; }
void Wf(uint32_t a, float f) { std::memcpy(g_mem + a, &f, 4); }

// Runs the hooked function at once with the main camera's field of view narrowed or widened by the zoom, in play, and puts the
// game's own back afterwards, so the zoom never stays in the game's camera. False when there is no zoom to apply.
bool RunZoomed(CPU* c, uint32_t cam) {
    const float zoom = P::zoom.load(std::memory_order_relaxed);
    static bool inside;
    if (inside || !lm_single() || std::fabs(zoom - 1.f) < .005f || !lm_in_play() || cam != rd32(MainCamera) + 4) return false;
    const float fov = Rf(cam + Fov);
    if (!(fov > 5.f && fov < 120.f)) return false;
    Wf(cam + Fov, 2.f * std::atan(std::tan(fov * .00872664626f) / zoom) * 57.2957795f);
    const CPU at = *c;
    c->r[14] = EXIT_MAGIC;
    inside = true; rt_run(c); inside = false;
    const uint32_t r0 = c->r[0];
    const uint64_t ticks = c->ticks, budget = c->budget;
    *c = at;
    c->r[0] = r0; c->ticks = ticks; c->budget = budget;
    Wf(cam + Fov, fov);
    c->thumb = c->r[14] & 1; c->r[15] = c->r[14] & ~1u;
    return true;
}

void UpdateHook(CPU* c) {
    const uint32_t cam = c->r[0];
    if (cam < 0x100000 || !k_region_state(cam)) return;
    const float now = Rf(cam + Aspect), want = lm_single() ? lm_view_aspect() : P::NativeAspect;
    // (only a camera of the screen's shape: one this has widened, or one the game gives its 5:3)
    static float given = 0.f;   // the aspect last put there
    if (std::fabs(now - P::NativeAspect) > .002f && std::fabs(now - given) > .002f) return;
    if (std::fabs(now - want) > 1e-5f) {
        static int told;
        if (!told++ || (told < 20 && std::fabs(given - want) > .05f))
            std::fprintf(stderr, "lm: the camera sees a view of %.2f:1 (field of view %.1f)\n", want, Rf(cam + Fov));
        Wf(cam + Aspect, want);
    }
    given = want;
    RunZoomed(c, cam);   // the zoom, in play: for this update alone
}

// The controller's projection (see the head): the view's aspect where the controller has put the game's 5:3, and the zoom.
constexpr GameAddr Projection{0x280C44};
void ProjectionHook(CPU* c) {
    static const bool old = [] { const char* e = std::getenv("PWR_LM_CULL_5_3"); return e && *e == '1'; }();
    const uint32_t cam = c->r[0];
    if (old || !lm_single() || cam < 0x100000 || !k_region_state(cam)) return;
    if (std::fabs(Rf(cam + Aspect) - P::NativeAspect) < .002f) Wf(cam + Aspect, lm_view_aspect());
    RunZoomed(c, cam);
}

// What an aim's push is read from (0x255288: the stick, the C Stick, buttons... its fifth argument, on the stack). 12 is the
// console tilted up and down; 13, where the game uses it, tilted both ways. The gyro of a controller in the hands aims both ways
// everywhere (motion.c gives the game the controller's turning left and right for the console's tilting).
constexpr GameAddr AimSource{0x255288};
void AimHook(CPU* c) {
    const uint32_t at = c->r[13];
    if (lm_gyro_scale() > 0.f && k_region_state(at) && rd32(at) == 12) wr32(at, 13);
}

}  // namespace

extern "C" void lm_camera_install(void) {
    rt_add_call_hook(AimSource, AimHook);
    if (rd32(Update) != 0xE92D401Fu && rd32(Update) == 0) return;
    rt_add_call_hook(Update, UpdateHook);
    if (rd32(Projection) == 0xE92D4030u) rt_add_call_hook(Projection, ProjectionHook);   // push {r4, r5, lr}
}
