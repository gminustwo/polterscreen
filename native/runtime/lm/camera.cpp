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
//
// And where the camera may go: in play it follows Luigi across a room or a hallway only as far as the room's box, stopping
// a margin short of each end (a number of the room's camera), made for the 3DS's 5:3 view, so the view never shows past the
// room's walls. A wider view saw past them at the ends: black, nothing being there (2026-12-24, the user's state, the first
// floor's south hallway at its west end at 21:9: "the area to left is completely blacked out"; the Parlor's walls too). The
// margin is now the view's own (Widened), but no more than keeps Luigi in view when he stands at the box's end: a short
// room, or a view far wider than the 3DS's, can't keep both, and then Luigi comes first and a little black stays at the far
// edge. PWR_LM_CLAMP_AS_GAME=1: the game's margins. PWR_LM_CLAMP_TRACE=1: logs them.
#include <algorithm>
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
}  // namespace

// Runs the hooked function at once, to its return, and goes on from there: what it did is done, the hook's caller sees it
// returned (its r0 kept). A hook that uses it is entered again by the run: it has to let that one through.
extern "C" void lm_run_now(CPU* c) {
    const CPU at = *c;
    c->r[14] = EXIT_MAGIC;
    rt_run(c);
    const uint32_t r0 = c->r[0];
    const uint64_t ticks = c->ticks, budget = c->budget;
    *c = at;
    c->r[0] = r0; c->ticks = ticks; c->budget = budget;
    c->thumb = c->r[14] & 1; c->r[15] = c->r[14] & ~1u;
}

namespace {
void RunNow(CPU* c) { lm_run_now(c); }

bool RunZoomed(CPU* c, uint32_t cam) {
    const float zoom = P::zoom.load(std::memory_order_relaxed);
    static bool inside;
    if (inside || !lm_single() || std::fabs(zoom - 1.f) < .005f || !lm_in_play() || cam != rd32(MainCamera) + 4) return false;
    const float fov = Rf(cam + Fov);
    if (!(fov > 5.f && fov < 120.f)) return false;
    Wf(cam + Fov, 2.f * std::atan(std::tan(fov * .00872664626f) / zoom) * 57.2957795f);
    inside = true; RunNow(c); inside = false;
    Wf(cam + Fov, fov);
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

// Where the camera may go (see the head): the margin the game keeps from the box's ends (made for the 3DS's view at a depth,
// the eye's from the box's front line) is more by that depth times how much wider the view's half-width is now than the
// 3DS's, but no more than keeps Luigi, at the box's end (a little inside it), within 0.92 of the view's half-width at his
// depth.
constexpr uint32_t BoxOwner = 0x49B08C;                       // the play camera's controller: +0xF0 the room's box, +0x118.. its numbers
constexpr uint32_t Players = 0x49E6C4, PlayerPlace = 0xEA0;   // (the player's place: x, y, z)
bool as_game() { static const bool b = [] { const char* e = std::getenv("PWR_LM_CLAMP_AS_GAME"); return e && *e == '1'; }(); return b; }
bool trace() { static const bool b = [] { const char* e = std::getenv("PWR_LM_CLAMP_TRACE"); return e && *e == '1'; }(); return b; }

float Widened(float margin, float depth, const char* what) {
    const uint32_t cam = rd32(MainCamera) + 4, player = rd32(Players);   // (the camera's eye: x, y, z at +0x140)
    if (!k_region_state(cam) || !k_region_state(player)) return margin;
    const float fov = Rf(cam + Fov);
    if (!(fov > 5.f && fov < 120.f)) return margin;
    const float zoom = lm_in_play() ? std::clamp(P::zoom.load(std::memory_order_relaxed), .5f, 2.f) : 1.f;
    const float half = std::tan(fov * .00872664626f), now = half * lm_view_aspect() / zoom, was = half * P::NativeAspect;
    if (now <= was * 1.0005f) return margin;
    const float to_luigi = std::fabs(Rf(cam + 0x148) - Rf(player + PlayerPlace + 8));
    const float want = margin + depth * (now - was), keep = .92f * to_luigi * now + 60.f;
    const float wide = std::max(margin, std::min(want, keep));
    static int told;
    if (trace() && told++ % 120 == 0)
        std::fprintf(stderr, "lm: camera %s: margin %.0f at depth %.0f, wanted %.0f, Luigi's room %.0f (at %.0f): %.0f (zoom %.2f, in play %d)\n",
                     what, margin, depth, want, keep, to_luigi, wide, zoom, lm_in_play());
    return wide;
}

// A hallway's or a room's like the Parlor's (0x24BAF4, 0x23BDD0 and others): the target (0x295994) and the eye (0x29581C)
// each kept within the box by the margin at the controller's +0x11C, a number of the room's camera (the eye 0x118 in front of
// the box's front line). Each run with the margin widened, put back after.
constexpr GameAddr Target{0x295994}, Eye{0x29581C};
template <int Which> void MarginHook(CPU* c) {
    static bool inside;   // (RunNow comes in here again)
    if (inside || as_game() || !lm_single()) return;
    const uint32_t ctrl = rd32(BoxOwner);
    if (!k_region_state(ctrl)) return;
    const float margin = Rf(ctrl + 0x11C), depth = Rf(ctrl + 0x118);
    if (!(margin > 1.f && margin < 1e5f && depth > 1.f && depth < 1e5f)) return;
    const float wide = Widened(margin, depth, Which ? "eye" : "target");
    if (wide <= margin + .5f) return;
    Wf(ctrl + 0x11C, wide);
    inside = true; RunNow(c); inside = false;
    Wf(ctrl + 0x11C, margin);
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
    if (rd32(Target) == 0xE92D47F0u) rt_add_call_hook(Target, MarginHook<0>);           // push {r4-r10, lr}
    if (rd32(Eye) == 0xE92D41F0u) rt_add_call_hook(Eye, MarginHook<1>);                 // push {r4-r8, lr}
}
