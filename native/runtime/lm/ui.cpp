// The game's interface on one screen.
//
// Every screen of the game's interface (GzUIKit: a "body", the manager's list at 0x520038 + 0xC8) has view controllers for the top
// screen and for the touch screen, each with a tree of panes (its layout, "Cm_Hud_T", "Cm_GBHMap_B"...). One function draws a view
// controller (0x1D8338): it works out its panes' matrices from the root pane's place and puts their draws in the list of the screen
// the context names (+0x1018: 0 the top screen, 1 the touch screen). Here, for that one call:
//   - a view of the top screen is drawn at the view's shape: the root's width is scaled by the 3DS's 5:3 over the view's aspect (the
//     picture is stretched back when shown), the corners' panes are moved out to the view's edges (Edges), and a pane as wide as the
//     screen (a fade, a background) is as wide as the view;
//   - a view of the touch screen goes in the top screen's list instead, where Place puts it: over the middle, small in a corner (the
//     mansion's map in play), or nowhere.
// Nothing is copied from the touch screen's picture: the game draws these panes itself, at the view's resolution, from its own layouts.
// The panes' own values are put back right after the call, and a moved view's matrices before the next update (UpdateHook),
// so the game's own touch code finds its buttons where they are on the touch screen: the mouse on a panel (lm_panel_touch) and the
// controller's presses (lm_ui_input) are touches there.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "lm.h"
#include "lm/presentation.h"
#include "cpu.h"
extern "C" {
#include "input.h"
uint32_t k_region_state(uint32_t addr);   // kernel.c: 0 outside the game's memory
int lm_overlay_visible(void);
double lm_test_clock(double t0);
}

namespace P = LM::Presentation;

namespace {

constexpr GameAddr Manager{0x520038}, ViewDraw{0x1D8338}, Collect{0x260094}, Update{0x24B510}, Calculate{0x2788E8}, CalculateArg{0x4D5630};
constexpr GameAddr GbhBody{0x4714EC};   // UIGameBoyHorror's methods
// a view controller
constexpr uint32_t Layout = 0x04, Core = 0x08, Root = 0x44C, ViewW = 0x54C, Screen = 0x580, ViewHidden = 0x583;
// a pane
constexpr uint32_t NameHash = 0x08, Children = 0x18, ChildList = 0x20, Width = 0x28, Height = 0x2C, ScaleX = 0x30, ScaleY = 0x34,
                   X = 0x44, Y = 0x48, WorldX = 0x94, WorldY = 0x98, Flags = 0xE8, Shown = 0xEA, Alpha = 0xF0;
constexpr uint32_t PictureMethods = 0x467BE4;
// a body
constexpr uint32_t UpperCount = 0x04, UpperList = 0x08, LowerCount = 0x30, LowerList = 0x34, Hidden = 0x5E;
constexpr uint32_t GbhPage = 0x62, GbhPageAsked = 0x63;

bool Mapped(uint32_t a) { return a >= 0x100000 && k_region_state(a) != 0; }
float Rf(uint32_t a) { float f; std::memcpy(&f, g_mem + a, 4); return f; }
void Wf(uint32_t a, float f) { std::memcpy(g_mem + a, &f, 4); }

std::string_view Name(uint32_t view) {
    const uint32_t p = rd32(view + Layout);
    if (!Mapped(p)) return {};
    const char* s = reinterpret_cast<const char*>(g_mem + p);
    return {s, strnlen(s, 40)};
}
// the game's hash of a pane's name (0x2D7C54; the closing zero counts)
constexpr uint32_t Hash(std::string_view s) {
    uint32_t h = static_cast<uint32_t>(s.size());
    for (size_t i = 0; i <= s.size(); i++) h ^= (h << 5) + (h >> 2) + (i < s.size() ? static_cast<uint32_t>(s[i]) : 0u);
    return h;
}
uint32_t Find(uint32_t pane, uint32_t hash, int& left) {
    if (!Mapped(pane) || left-- <= 0) return 0;
    if (rd32(pane + NameHash) == hash) return pane;
    const uint32_t n = std::min<uint32_t>(rd32(pane + Children), 400), p = rd32(pane + ChildList);
    if (n && !Mapped(p)) return 0;
    for (uint32_t i = 0; i < n; i++) if (const uint32_t f = Find(rd32(p + 4 * i), hash, left)) return f;
    return 0;
}
uint32_t Find(uint32_t view, std::string_view name) { int left = 2000; return Find(view + Root, Hash(name), left); }

// ---- values of the game's changed for one draw, and put back ----
struct Kept { uint32_t at, was; };
std::vector<Kept> kept;
void Keep(uint32_t a) { kept.push_back({a, rd32(a)}); }
void Set(uint32_t a, float f) { Keep(a); Wf(a, f); }
void Dirty(uint32_t pane) { wr16(pane + Flags, static_cast<uint16_t>(rd16(pane + Flags) | 0xC0)); }
void PutBack() {
    for (size_t i = kept.size(); i-- > 0;) wr32(kept[i].at, kept[i].was);
    kept.clear();
}

// the view's shape: a top-screen x is this much narrower in the picture than it will be seen
float Squeeze() { return P::NativeAspect / std::max(lm_view_aspect(), .5f); }
// the view's width in the 3DS's pixels (its height is 240)
float WideWidth() { return 240.f * lm_view_aspect(); }

// ---- the screens as they are now ----
struct PlaceOf { bool show; float x, y, scale, alpha; };   // a touch-screen view's middle in the view's pixels (from its middle), its size
struct State {
    bool gbh = false;            // the Game Boy Horror's body is up
    uint32_t gbh_body = 0;
    bool open = false;           // ...and shown over the view
    float opened = 0.f;          // 0..1, easing
    bool hud = false;
    bool message = false;
    bool other_lower = false;    // another touch-screen view is up (a menu's)
} st;
std::atomic<bool> in_play{false}, panel_up{false};
std::atomic<bool> want_open{false};
std::atomic<int> page_step{0};   // pages asked for with the controller
// the touch-screen views drawn this frame, where (for the mouse): the last one's place
struct Panel { float x, y, scale; bool on; };
Panel panel_now{}, panel_shown{};

PlaceOf Place(std::string_view name) {
    const float big = P::panel_scale.load(std::memory_order_relaxed);
    if (name.substr(0, 6) == "Cm_GBH" || name == "Tr_GBHManual_B" || name.substr(0, 6) == "Mn_Map") {
        if (st.open) return {true, 0.f, 0.f, big, 1.f};
        return {false, 0.f, 0.f, 1.f, 1.f};
    }
    return {true, 0.f, 0.f, big, 1.f};
}

// The panes of the HUD's corners, moved out to the view's edges (or the middle 16:9's) and sized by the player's HUD size.
void Edges(uint32_t view) {
    const float edge_w = P::hud_within_16_9.load(std::memory_order_relaxed) ? std::min(WideWidth(), 240.f * P::WideAspect) : WideWidth();
    const float out = (edge_w - 400.f) / 2.f, size = P::hud_size.load(std::memory_order_relaxed);
    // (a pane's place is from its parent's, the screen's middle; y up)
    const auto corner = [&](const char* name, float sx, float sy) {
        const uint32_t p = Find(view, name);
        if (!p) return;
        const float cx = sx * 200.f, cy = sy * 120.f;
        Set(p + X, cx + (Rf(p + X) - cx) * size + sx * out);
        Set(p + Y, cy + (Rf(p + Y) - cy) * size);
        Set(p + ScaleX, Rf(p + ScaleX) * size);
        Set(p + ScaleY, Rf(p + ScaleY) * size);
    };
    corner("N_HUD_02", 1, -1);        // Luigi's health
    corner("N_HUD_03", 1, -1);        // the element in the Poltergust
    corner("N_GetItem_00", 1, 1);     // the money found
    corner("N_FloorOut_00", -1, 1);   // the floor's and the room's name
    corner("N_LocationOut_00", -1, 1);
    corner("P_TeresaRadar_00", -1, -1);
}

// Panes as wide as the 3DS's screen (fades, backgrounds), as wide as the view
void FullWidth(uint32_t pane, float by, float screen, int& left) {
    if (!Mapped(pane) || left-- <= 0) return;
    if (rd32(pane) == PictureMethods && Rf(pane + Width) * std::fabs(Rf(pane + ScaleX)) >= screen - 8.f && Rf(pane + Height) * std::fabs(Rf(pane + ScaleY)) >= 120.f) {
        Set(pane + ScaleX, Rf(pane + ScaleX) * by);
        Dirty(pane);
        return;
    }
    const uint32_t n = std::min<uint32_t>(rd32(pane + Children), 400), p = rd32(pane + ChildList);
    if (n && !Mapped(p)) return;
    for (uint32_t i = 0; i < n; i++) FullWidth(rd32(p + 4 * i), by, screen, left);
}

std::vector<uint32_t> moved;   // the touch screen's views drawn elsewhere this frame

// runs the game's function at the hook's address, as called
void Run(CPU* c) {
    const CPU at = *c;
    c->r[14] = EXIT_MAGIC;
    rt_run(c);
    const uint32_t r0 = c->r[0];
    const uint64_t ticks = c->ticks, budget = c->budget;
    *c = at;
    c->r[0] = r0; c->ticks = ticks; c->budget = budget;
}
void Return(CPU* c) { c->thumb = c->r[14] & 1; c->r[15] = c->r[14] & ~1u; }

void ViewHook(CPU* c) {
    static bool inside;
    if (inside || !lm_single()) return;
    const uint32_t view = c->r[0], context = c->r[1], root = view + Root;
    if (!Mapped(view) || !Mapped(context)) return;
    const std::string_view name = Name(view);
    const float k = Squeeze();
    kept.clear();
    if (g_mem[view + Screen] == 0) {
        if (name == "Cm_Hud_T") {
            if (!P::show_hud.load(std::memory_order_relaxed)) {
                for (const char* n : {"N_HUD_02", "N_HUD_03", "P_TeresaRadar_00", "N_GetItem_00"})
                    if (const uint32_t p = Find(view, n)) { Keep(p + Flags); g_mem[p + Shown] = 0; Set(p + X, 4000.f); }
            }
            Edges(view);
        }
        if (std::fabs(k - 1.f) > 1e-4f) {
            int left = 2000;
            FullWidth(root, 1.f / k, 400.f, left);
            Set(root + ScaleX, Rf(root + ScaleX) * k);
        }
        Dirty(root);
        inside = true; Run(c); inside = false;
        PutBack();
        Dirty(root);
        Return(c);
        return;
    }
    const PlaceOf at = Place(name);
    if (!at.show) { Return(c); return; }
    Set(root + X, 200.f + at.x * k);
    Set(root + Y, 120.f + at.y);
    Set(root + ScaleX, Rf(root + ScaleX) * at.scale * k);
    Set(root + ScaleY, Rf(root + ScaleY) * at.scale);
    Keep(root + Flags); Keep(root + Alpha);
    if (at.alpha < .999f) { wr16(root + Flags, rd16(root + Flags) | 8); g_mem[root + Alpha] = static_cast<uint8_t>(g_mem[root + Alpha] * at.alpha); }
    Set(view + ViewW, 400.f);   // (the clip rectangles of its panes are the top screen's)
    Dirty(root);
    const uint8_t screen = g_mem[context + 0x1018];
    g_mem[context + 0x1018] = 0;
    inside = true; Run(c); inside = false;
    g_mem[context + 0x1018] = screen;
    PutBack();
    moved.push_back(view);
    panel_now = {at.x, at.y, at.scale, true};
    Return(c);
}

// ---- the screens' list, for the log and the tests ----
std::unordered_map<uint32_t, std::string> names;
void LoadNames() {
    if (FILE* f = std::fopen("../work/ui/panes.txt", "r")) {
        char b[128];
        while (std::fgets(b, sizeof b, f)) { b[std::strcspn(b, "\r\n")] = 0; names[Hash(b)] = b; }
        std::fclose(f);
    }
}

void Look() {   // the screens that are up
    static std::string last;
    std::string now;
    const uint32_t head = Manager + 0xC8;
    State s; s.open = st.open; s.opened = st.opened;
    int n = 0;
    for (uint32_t b = rd32(head); b != head && Mapped(b) && n < 40; b = rd32(b), n++) {
        const uint32_t body = rd32(b + 8);
        if (!Mapped(body)) break;
        const bool hidden = g_mem[body + Hidden] != 0;
        char t[64]; std::snprintf(t, sizeof t, " [%06x%s", rd32(body), hidden ? " hidden" : ""); now += t;
        if (rd32(body) == GbhBody && !hidden) { s.gbh = true; s.gbh_body = body; }
        for (int k = 0; k < 2; k++) {
            const uint32_t count = std::min<uint32_t>(rd32(body + (k ? LowerCount : UpperCount)), 16), list = rd32(body + (k ? LowerList : UpperList));
            for (uint32_t i = 0; i < count && Mapped(list); i++) {
                const uint32_t v = rd32(list + 4 * i);
                if (!Mapped(v)) continue;
                const std::string_view name = Name(v);
                const bool off = g_mem[v + ViewHidden] != 0 || hidden;
                now += k ? " L:" : " U:"; now += name; if (g_mem[v + ViewHidden]) now += "(hidden)";
                if (off) continue;
                if (name == "Cm_Hud_T") s.hud = true;
                else if (name.substr(0, 10) == "Cm_Message") s.message = true;
                else if (k && name.substr(0, 6) != "Cm_GBH") s.other_lower = true;
            }
        }
        now += "]";
    }
    st = s;
    if (now != last) { last = now; std::fprintf(stderr, "ui:%s\n", now.c_str()); }
}

void CollectHook(CPU* c) {
    static bool inside;
    if (inside) return;
    Look();
    st.open = st.gbh && want_open.load(std::memory_order_relaxed);
    if (!st.gbh) want_open.store(false, std::memory_order_relaxed);
    in_play.store(st.hud && !st.message && !st.other_lower && !st.open, std::memory_order_relaxed);
    if (st.open) {
        if (const int step = page_step.exchange(0)) {
            const int page = g_mem[st.gbh_body + GbhPageAsked];
            g_mem[st.gbh_body + GbhPageAsked] = static_cast<uint8_t>((page + step + 3) % 3);
        }
    }
    if (!lm_single()) return;
    panel_now.on = false;
    inside = true;
    Run(c);
    inside = false;
    panel_shown = panel_now;
    panel_up.store(panel_shown.on, std::memory_order_relaxed);
    Return(c);
}

// The interface's next update: the moved views' matrices as on the touch screen again (the game's touch code reads them; its
// draws of them are done)
void UpdateHook(CPU* c) {
    if (moved.empty()) return;
    static bool inside;
    if (inside) return;
    inside = true;
    const CPU at = *c;
    for (const uint32_t view : moved) {
        if (!Mapped(view)) continue;
        Dirty(view + Root);
        c->r[0] = view + Core; c->r[1] = CalculateArg; c->r[14] = EXIT_MAGIC; c->r[15] = Calculate; c->thumb = 0;
        rt_run(c);
    }
    *c = at;
    moved.clear();
    inside = false;
}

}  // namespace

extern "C" void lm_ui_install(void) {
    if (rd32(ViewDraw) >> 16 != 0xE92D) { std::fprintf(stderr, "lm: the game's interface is not drawn where expected: its panels stay on the touch screen\n"); return; }
    rt_add_call_hook(ViewDraw, ViewHook);
    rt_add_call_hook(Collect, CollectHook);
    rt_add_call_hook(Update, UpdateHook);
}

// ---- the Game Boy Horror on the controller ----
enum : uint32_t { A = 1, B = 2, Select = 4, Start = 8, Right = 0x10, Left = 0x20, Up = 0x40, Down = 0x80, R = 0x100, L = 0x200, X_ = 0x400, Y_ = 0x800,
                  Gbh = 0x2000, Zl = 0x4000, Zr = 0x8000 };
extern "C" int lm_ui_open(void) { return want_open.load(std::memory_order_relaxed); }
extern "C" int lm_ui_input(uint32_t* buttons, int* cx, int* cy, int*, int*) {
    static uint32_t was;
    const uint32_t now = *buttons, pressed = now & ~was;
    was = now;
    if (pressed & Gbh) want_open.store(!want_open.load() && !lm_overlay_visible());
    if (!want_open.load()) return 0;
    if (pressed & B) want_open.store(false);
    if (pressed & (Zl | Zr)) page_step.fetch_add(pressed & Zr ? 1 : -1);
    *buttons = 0; *cx = *cy = 0;
    return 0;
}

// the mouse at (wx, wy) in a window of ww x wh: the touch screen's point under it, on the panel shown
extern "C" int lm_panel_touch(float wx, float wy, float ww, float wh, int* tx, int* ty) {
    const Panel p = panel_shown;
    if (!p.on || p.scale <= 0.f) return 0;
    float top[4];
    lm_view_layout(ww, wh, top);
    if (top[2] <= 0.f || top[3] <= 0.f) return 0;
    const float vx = (wx - top[0] - top[2] / 2) * 240.f / top[3], vy = (wy - top[1] - top[3] / 2) * 240.f / top[3];
    const float x = 160.f + (vx - p.x) / p.scale, y = 120.f + (vy - p.y) / p.scale;
    if (x < 0.f || x >= 320.f || y < 0.f || y >= 240.f) return 0;
    *tx = static_cast<int>(x); *ty = static_cast<int>(y);
    return 1;
}

extern "C" void lm_pad_combo_fired(void) {}
extern "C" int lm_in_play(void) { return in_play.load(std::memory_order_relaxed) ? 1 : 0; }
