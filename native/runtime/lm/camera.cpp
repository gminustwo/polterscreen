// The game's camera for a view wider (or taller) than the 3DS's, and the camera zoom.
//
// The camera (GzKit's; its methods at 0x46BE20) keeps its vertical field of view (+0x174, degrees), its aspect (+0x178, 5:3), near
// and far. Each frame its update (0x3B4148) compares those two with the ones it last used (+0x23C, +0x240) and, when one
// changed, makes the projection and the four planes its culling uses from them (0x11EC04). So the view's own aspect put there
// before the update is all a wide view needs: the game draws the room as far as the view reaches, and leaves out what lies
// beyond it, as on the 3DS.
#include <atomic>
#include <cmath>
#include <cstdio>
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
    // the zoom, in play: the field of view narrowed or widened for this update alone, so the game's own stays its own
    const float zoom = P::zoom.load(std::memory_order_relaxed);
    static bool inside;
    if (inside || !lm_single() || std::fabs(zoom - 1.f) < .005f || !lm_in_play() || cam != rd32(MainCamera) + 4) return;
    const float fov = Rf(cam + Fov);
    if (!(fov > 5.f && fov < 120.f)) return;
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
}
