// The CHEATS tab (lm/cheats.h), made on the game's thread, and what of the player the controller's rumble follows (rumble.cpp).
//
// The game's two players (Luigi and, in co-op, Gooigi): 0x49E6C4 points at a summary the game makes of each every frame
// (0x2BC8FC), 0x944 into the player's own object: health and the most of it (+0x48, +0x4A, 16 bits), the element in the
// Poltergust (+0x5C: 1 none, then fire, water, ice) and how much of it is left (+0x50, 0 to 1). It makes them from the
// player's own: health +0x150 and its most +0x11E8, the element +0x13BE and what is left +0x13C0 (of the tank's size, the
// int at Params + 0xAC). The cheats change those (2026-12-24: the summary's, which the two first cheats wrote, are made
// again from them each frame).
//
// The rest (2026-12-24, the user: "add cheats that 2x luigis walkspeed. give infinite health. infinite energy (ice/fire). he
// doesn't get spooked by hallway ghosts" ... "just have it turn off the fright code" ... "add an instant capture type of
// cheat that takes the ghosts health down to 0"), each a hook on the game's function:
// - health: the player's damage (0x2B9544(player, damage)) takes none; the flash and the push of a hit stay.
// - walking: the walk (0x32BC70) makes the player's velocity (+0x74), the stick's push against friction, and the mover
//   (0x3622BC(object)) moves it by that velocity, then out of the walls. For a player as usual (not in a reaction: hit,
//   grabbed, flinching), the mover runs with the velocity across the floor doubled, put back after: twice as far a frame,
//   the walls as they were, and the speed the game keeps (and goes on from) its own.
// - frights: a ghost appearing sends the player a message (handled at 0x2C0800) that starts reaction 3, the flinch (the
//   BIKU animations), through 0x2B283C(controller, reaction, ...); that reaction is left out for a player's controller
//   (the player's +0x8CC), the others (pushes, grabs, a fall) as they are.
// - capture, two ways. A ghost the Poltergust holds has a record of the hold (0x321E44(record) each frame: +0xC the one
//   holding, +0x10 the ghost's body, +0x8C the health it is going down to, by 1 a tick while the player pulls away; below
//   1 the game sucks the ghost in and catches it); for a player's hold that health is put at 0 at once. The portrait
//   ghosts and bosses lose health only that way (2026-12-24, the user's state at Mr. Luggs, held at 89: "on the boss ghost
//   im on now it doesn't work"). Others in the Poltergust's pull (0x311288(poltergust, ...)) also lose health there (their
//   body's +0x150), by the Poltergust's power (+4) a frame: that runs with the power huge. And a Boo keeps its own
//   (+0x428; 2026-12-25, the user's state, a Boo in the Kitchen: "im capturing a boo but the cheat isnt working for that
//   either"): while it is pulled its drain (0x180F64(boo), the Boo's own method) takes 1 off it each time its time (+0x430)
//   runs out and its step (+0x478) reaches 1, and the Boo is caught at 0; the drain is set to take that last 1 at once.
//   It is called through a thunk (0x180F5C: this - 0x1E0) that runs into it with no call between: both are hooked.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "lm.h"
#include "lm/cheats.h"
#include "cpu.h"
extern "C" uint32_t k_region_state(uint32_t addr);   // kernel.c

extern "C" long long lm_coop_cheats(void);   // uds.c: co-op's cheats for the session (the host's), or -1
// this copy's own cheats (its settings) and the ones that apply: in co-op the session's, the same on both copies
extern "C" uint32_t lm_cheats_own(void) { return LM::Cheats::enabled.load(std::memory_order_relaxed); }
extern "C" uint32_t lm_cheats_active(void) {
    const long long coop = lm_coop_cheats();
    return coop >= 0 ? static_cast<uint32_t>(coop) : lm_cheats_own();
}
// the ones that are cheats (achievements aren't earned with one on): the game options in the same flags left out
extern "C" uint32_t lm_cheats_counted(void) { return lm_cheats_active() & ~static_cast<uint32_t>(LM::Cheats::NotCheats); }

namespace {
namespace C = LM::Cheats;
constexpr GameAddr Players{0x49E6C4}, Params{0x49E560};
constexpr uint32_t Summary = 0x944;   // (the summary's place in the player)
constexpr uint32_t Health = 0x48, MostHealth = 0x4A;   // (in the summary: what the rumble follows)
constexpr uint32_t OwnHealth = 0x150, OwnMostHealth = 0x11E8, OwnElement = 0x13BE, OwnElementLeft = 0x13C0, Controller = 0x8CC;
constexpr uint32_t TankSize = 0xAC;   // (in Params)
std::atomic<int> health_now{-1}, health_most{0};

float Rf(uint32_t a) { float f; std::memcpy(&f, g_mem + a, 4); return f; }
void Wf(uint32_t a, float f) { std::memcpy(g_mem + a, &f, 4); }
bool On(uint32_t flag) { return (lm_cheats_active() & flag) != 0; }

// the player (0 Luigi, 1 Gooigi) that `object` is, or -1
int PlayerOf(uint32_t object) {
    for (uint32_t i = 0; i < 2; i++) {
        const uint32_t s = rd32(Players + 4 * i);
        if (s >= 0x100000 + Summary && k_region_state(s) && object == s - Summary) return static_cast<int>(i);
    }
    return -1;
}
int PlayerOfController(uint32_t controller) {
    for (uint32_t i = 0; i < 2; i++) {
        const uint32_t s = rd32(Players + 4 * i);
        if (s >= 0x100000 + Summary && k_region_state(s) && controller == rd32(s - Summary + Controller)) return static_cast<int>(i);
    }
    return -1;
}

constexpr GameAddr Damage{0x2B9544};
void DamageHook(CPU* c) {
    if (On(C::InfiniteHealth) && PlayerOf(c->r[0]) >= 0) c->r[1] = 0;
}

constexpr GameAddr Move{0x3622BC};
constexpr uint32_t Velocity = 0x74, Speed = 0x70, ReactionNow = 0x31E;   // (the controller's: 1 as usual, 2 in a reaction)
void MoveHook(CPU* c) {
    static bool inside;   // (lm_run_now comes in here again)
    const uint32_t p = c->r[0];
    if (inside || !On(C::FastWalk) || PlayerOf(p) < 0) return;
    const uint32_t controller = rd32(p + Controller);
    if (!k_region_state(controller) || g_mem[controller + ReactionNow] != 1) return;
    const float x = Rf(p + Velocity), z = Rf(p + Velocity + 8), speed = Rf(p + Speed);
    Wf(p + Velocity, x * 2.f); Wf(p + Velocity + 8, z * 2.f);
    inside = true; lm_run_now(c); inside = false;
    Wf(p + Velocity, x); Wf(p + Velocity + 8, z); Wf(p + Speed, speed);
}

constexpr GameAddr Reaction{0x2B283C};
constexpr uint32_t Fright = 3;
void ReactionHook(CPU* c) {
    if (!On(C::NoFright) || c->r[1] != Fright || PlayerOfController(c->r[0]) < 0) return;
    c->thumb = c->r[14] & 1;   // (returns at once: the reaction never starts)
    c->r[15] = c->r[14] & ~1u;
}

constexpr GameAddr Pull{0x311288};
void PullHook(CPU* c) {
    static bool inside;
    const uint32_t power = c->r[0] + 4;
    if (inside || !On(C::InstantCapture) || !k_region_state(power)) return;
    const float was = Rf(power);
    if (!(was > 0.f)) return;
    Wf(power, 1e6f);
    inside = true; lm_run_now(c); inside = false;
    Wf(power, was);
}

constexpr GameAddr Hold{0x321E44};
constexpr uint32_t HoldDone = 0x48, HoldBy = 0xC, HoldGhost = 0x10, HoldHealth = 0x8C, HoldOver = 6;
void HoldHook(CPU* c) {
    const uint32_t r = c->r[0];
    if (!On(C::InstantCapture) || !k_region_state(r) || g_mem[r + HoldDone] || g_mem[r + HoldOver]) return;
    if (PlayerOf(rd32(r + HoldBy)) < 0 || !k_region_state(rd32(r + HoldGhost))) return;
    if (static_cast<int16_t>(rd16(r + HoldHealth)) > 0) wr16(r + HoldHealth, 0);
}

constexpr GameAddr BooDrain{0x180F64}, BooDrainThunk{0x180F5C};   // (the thunk: from the Boo's second base, at +0x1E0)
constexpr uint32_t BooThunkOffset = 0x1E0;
constexpr uint32_t BooHealth = 0x428, BooTime = 0x430, BooStep = 0x478;
void BooHook(CPU* c) {
    const uint32_t b = c->r[0] - (c->r[15] == BooDrainThunk ? BooThunkOffset : 0u);
    if (!On(C::InstantCapture) || !k_region_state(b + BooStep)) return;
    if (static_cast<int32_t>(rd32(b + BooHealth)) > 1) wr32(b + BooHealth, 1);
    Wf(b + BooTime, 0.f);
    Wf(b + BooStep, 1.f);
}

// Biff Atlas (the Rec Room's weightlifter): his logic (class table 0x45F4E8) runs a state machine, the next state at +0xC
// and the one now at +0xE. While he lifts (2, 3) and goes at Luigi (8 to 10) his state's update asks 0x28E020(logic, lifting)
// whether a punching bag hit him: one of the room's three bags (records at 0x4C3C60, 0x20 each: where it is, then +0x18 its
// swing, a hit while 14 < swing < 24) within 200 across of his body. A hit counts on his +0x234: short of the byte at
// 0x494381 (3) it staggers him (state 11), the last knocks him down (12, the barbell dropped), the state the Poltergust can
// take him in (12 to 4 once it pulls him, 6 caught; 13 when he gets away). With the cheat his update (0x171338, the table's
// +0x20) runs, in those states, with the first bag's record as a bag swinging into him from 100 away on the far side from
// Luigi and the hits one short: the game's own last hit, so he goes down, then lies dazed (12 to 4, about 4 s), there to
// be caught, no punching bag needed; the record is put back after. He is knocked toward Luigi: away from him, as the
// room's own bags knock him, the barbell he drops lies between them. (2026-12-25, the user: "add in some cheat for this one boss ghost to get him to
// become suckable").
constexpr GameAddr BiffUpdate{0x171338}, BiffClass{0x45F4E8}, Bags{0x4C3C60}, BiffParams{0x494380};
constexpr uint32_t StateNext = 0xC, StateNow = 0xE, BiffHits = 0x234, HitsNeeded = 1, BagSwing = 0x18, BagSize = 0x20;
constexpr uint32_t GhostBody = 0xB08, Place = 0x4C;

// A punching bag swung into him (BiffSwings: a game option, on by default; 2026-12-26, the user: "i really dont undertand why
// the punching bag isn't hitting him", then "make it easier to hit biff by default ... like if you get a good swing going it
// registers a hit on him"). The game counts only a punched bag: X beside a bag (0x32AFF4, the player's touch check, marks it;
// its update 0x15954C then counts its swing, the record's +0x18 half of it, the window 14 to 24 the one that hits). A bag the
// Poltergust pulls back and lets go swings on its chain with +0x18 at 0 and passes him by: in the user's state it came to 86
// across of him, no hit. So each time his update runs, each bag's place is compared with the one before: a bag within the
// game's own reach (200 across) moving toward him at BagHitSpeed or more a frame (the user's swing: 20 at 200 across; one
// that only sways, its far end inside the reach, stays under it) and not already counting a punch is shown to his update as
// a punched one in the middle of its window, so the game's own hit follows (staggered, the third down). Once a swing: that
// bag counts again when it has swung back. Its record is put back after.
constexpr float BagReach = 200.f, BagHitSpeed = 10.f, BagJump = 150.f;   // (more than BagJump a frame: placed, not swung)
constexpr uint32_t BagCount = 3, PunchedSwing = 20;
struct BagSeen {
    float x = 0.f, z = 0.f;
    bool known = false, spent = false;
};
BagSeen bags_seen[BagCount];
uint32_t bags_biff;   // (whose they are: his logic; 0 after a save state is loaded)

// the bag swung into him now, or -1; each bag's place kept for the next frame
int SwungBag(uint32_t b, float x, float z, bool can_hit) {
    if (bags_biff != b) {
        bags_biff = b;
        for (BagSeen& s : bags_seen) s = BagSeen{};
    }
    int hit = -1;
    for (uint32_t i = 0; i < BagCount; i++) {
        const uint32_t r = Bags + i * BagSize;
        const float px = Rf(r), pz = Rf(r + 8);
        BagSeen& s = bags_seen[i];
        const bool known = s.known;
        const float vx = px - s.x, vz = pz - s.z, dx = x - px, dz = z - pz, d = std::sqrt(dx * dx + dz * dz);
        s.x = px; s.z = pz; s.known = true;
        if (!known || !(d > 1.f)) continue;
        const float toward = (vx * dx + vz * dz) / d;
        if (toward < 0.f) s.spent = false;
        if (!can_hit || hit >= 0 || s.spent || rd32(r + BagSwing) != 0 || d > BagReach || toward < BagHitSpeed || toward > BagJump)
            continue;
        s.spent = true;
        hit = static_cast<int>(i);
        std::fprintf(stderr, "[state] Biff Atlas: punching bag %u swung into him (%.0f across, %.0f a frame toward him): a hit, "
                     "as a punched one\n", i, d, toward);
    }
    return hit;
}

void BiffHook(CPU* c) {
    static bool inside;
    const uint32_t b = c->r[0];
    if (inside || !k_region_state(b) || rd32(b) != static_cast<uint32_t>(BiffClass)) return;
    static uint32_t hits_of;
    static int hits_had = -1;
    const int hits = g_mem[b + BiffHits];
    if (hits_of != b) { hits_of = b; hits_had = hits; }
    if (hits != hits_had) {   // (for the log: the game's own count, whatever hit him)
        if (hits > hits_had) std::fprintf(stderr, "[state] Biff Atlas: hit %d of %u\n", hits, g_mem[BiffParams + HitsNeeded]);
        hits_had = hits;
    }
    const bool down = On(C::BiffDown);
    if (!down && !On(C::BiffSwings)) return;
    const int now = static_cast<int16_t>(rd16(b + StateNow)), next = static_cast<int16_t>(rd16(b + StateNext));
    const bool can_hit = next == -1 && (now == 2 || now == 3 || (now >= 8 && now <= 10));
    const uint32_t ghost = rd32(b + 4), body = k_region_state(ghost) ? rd32(ghost + GhostBody) : 0u;
    if (!k_region_state(body)) return;
    const float x = Rf(body + Place), y = Rf(body + Place + 4), z = Rf(body + Place + 8);
    if (!down) {
        const int bag = SwungBag(b, x, z, can_hit);
        if (bag < 0) return;
        const uint32_t r = Bags + static_cast<uint32_t>(bag) * BagSize, was = rd32(r + BagSwing);
        wr32(r + BagSwing, PunchedSwing);
        inside = true; lm_run_now(c); inside = false;
        wr32(r + BagSwing, was);
        return;
    }
    const uint32_t luigi = rd32(Players);
    if (!can_hit || luigi < 0x100000 + Summary || !k_region_state(luigi)) return;
    float dx = x - Rf(luigi - Summary + Place), dz = z - Rf(luigi - Summary + Place + 8);
    const float d = std::sqrt(dx * dx + dz * dz);
    if (d > 1.f) { dx /= d; dz /= d; } else { dx = 0.f; dz = 1.f; }
    uint8_t was[BagSize];
    std::memcpy(was, g_mem + Bags, BagSize);
    Wf(Bags, x + dx * 100.f); Wf(Bags + 4, y); Wf(Bags + 8, z + dz * 100.f);
    wr32(Bags + BagSwing, 20);
    const uint32_t need = g_mem[BiffParams + HitsNeeded];
    if (need > 0 && g_mem[b + BiffHits] + 1u < need) g_mem[b + BiffHits] = static_cast<uint8_t>(need - 1);
    inside = true; lm_run_now(c); inside = false;
    std::memcpy(g_mem + Bags, was, BagSize);
}

void Hook(GameAddr at, uint32_t first, void (*fn)(CPU*), const char* what) {
    if (rd32(at) == first) {
        if (!rt_add_call_hook(at, fn)) std::fprintf(stderr, "lm: cheats: no room for the hook on %s: that cheat does nothing\n", what);
    } else std::fprintf(stderr, "lm: cheats: %s not found (%08x at %08x): that cheat does nothing\n", what, rd32(at), static_cast<uint32_t>(at));
}
}  // namespace

extern "C" void lm_cheats_install(void) {
    Hook(Damage, 0xE92D43F0u, DamageHook, "the player's damage");      // push {r4-r9, lr}
    Hook(Move, 0xE92D4030u, MoveHook, "the mover");                    // push {r4, r5, lr}
    Hook(Reaction, 0xE92D4070u, ReactionHook, "the player's reactions");   // push {r4-r6, lr}
    Hook(Pull, 0xE92D4FF3u, PullHook, "the Poltergust's pull");        // push {r0, r1, r4-r11, lr}
    Hook(Hold, 0xE92D4FF0u, HoldHook, "the Poltergust's hold");        // push {r4-r11, lr}
    Hook(BooDrain, 0xE92D5FF0u, BooHook, "a Boo's drain");             // push {r4-r12, lr}
    Hook(BooDrainThunk, 0xE2400E1Eu, BooHook, "a Boo's drain (its thunk)");   // sub r0, r0, #0x1E0
    Hook(BiffUpdate, 0xE92D4FF0u, BiffHook, "Biff Atlas's update");    // push {r4-r11, lr}
}
extern "C" void lm_cheats_reset(void) { bags_biff = 0; }   // (a save state loaded: the bags' places start over)
extern "C" int lm_game_hook(CPU*) { return 0; }
extern "C" void lm_cheats_frame(double) {}

// (only a player still there: its class's table first. A pointer kept past the player's end would have the cheats write
// into freed memory the game may have given to something else; 2026-12-25, after the ending the title came up without its
// logo and its file screen crashed on a heap block too small for what it held. Not shown to be this; a guard either way.)
constexpr GameAddr PlayerClass{0x464EA8};
extern "C" void lm_player_frame(void) {
    for (uint32_t i = 0; i < 2; i++) {
        const uint32_t s = rd32(Players + 4 * i);
        if (s < 0x100000 + Summary || !k_region_state(s) || rd32(s - Summary) != static_cast<uint32_t>(PlayerClass)) {
            if (!i) health_now.store(-1, std::memory_order_relaxed);
            continue;
        }
        const uint32_t p = s - Summary;
        if (On(C::InfiniteHealth)) {   // (besides the damage taken none: whatever else lowers it)
            const int now = static_cast<int16_t>(rd16(p + OwnHealth)), most = static_cast<int16_t>(rd16(p + OwnMostHealth));
            if (now > 0 && most > 0 && now < most && most <= 999) wr16(p + OwnHealth, static_cast<uint32_t>(most));
        }
        if (On(C::InfiniteElement)) {   // (fire, water or ice: the tank kept full)
            const uint8_t kind = g_mem[p + OwnElement];
            const float full = static_cast<float>(static_cast<int32_t>(rd32(Params + TankSize)));
            if (kind >= 2 && kind <= 4 && full > 0.f && Rf(p + OwnElementLeft) < full) Wf(p + OwnElementLeft, full);
        }
        if (!i) {
            health_now.store(static_cast<int16_t>(rd16(s + Health)), std::memory_order_relaxed);
            health_most.store(static_cast<int16_t>(rd16(s + MostHealth)), std::memory_order_relaxed);
        }
    }
}
extern "C" int lm_player_health(int* most) { *most = health_most.load(std::memory_order_relaxed); return health_now.load(std::memory_order_relaxed); }
