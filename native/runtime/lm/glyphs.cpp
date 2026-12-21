// The buttons' names and pictures for the device in use: an Xbox pad's letters, a PlayStation pad's symbols, a Nintendo pad's
// letters or the keyboard's keys, from the last input (video.c). The menu names them in its text (src/lm/button_glyphs.h, Keys);
// the game's own pictures of its buttons are drawn again in their textures as the renderer uploads them (lm_glyph_sheet,
// lm_glyph_patch), so they show what the player presses wherever the game has them.
// LM_BUTTON_ICONS=xbox|playstation|nintendo|keyboard forces one (tests).
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <iterator>
#include <utility>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <SDL.h>
#include "lm.h"
#include "common/cityhash.h"
#include "lm/button_glyphs.h"
extern "C" {
#include "input.h"
}

namespace {

namespace G = LM::ButtonGlyphs;

std::atomic<unsigned> version{1};
u32 device_type = SDL_CONTROLLER_TYPE_UNKNOWN;   // the pad's, when the device is a pad

u32 DeviceOf(int sdl_type) {
    switch (sdl_type) {
    case SDL_CONTROLLER_TYPE_PS3: case SDL_CONTROLLER_TYPE_PS4: case SDL_CONTROLLER_TYPE_PS5: return G::PlayStation;
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO: case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return G::Nintendo;
    default: return G::Xbox;   // Xbox, Steam's virtual pads (SDL names the pad behind them when it can), others
    }
}

u32 Forced() {
    static const u32 forced = [] {
        const char* e = std::getenv("LM_BUTTON_ICONS");
        return !e ? 0u : !std::strcmp(e, "xbox") ? u32{G::Xbox} : !std::strcmp(e, "playstation") ? u32{G::PlayStation}
                 : !std::strcmp(e, "nintendo") ? u32{G::Nintendo} : !std::strcmp(e, "keyboard") ? u32{G::Keyboard} : 0u;
    }();
    return forced;
}

// the family whose layout the pad's buttons follow: the forced icons' (tests), else the pad used last
u32 PadFamily() {
    const u32 f = Forced();
    return f == G::Xbox || f == G::PlayStation || f == G::Nintendo ? f : DeviceOf(static_cast<int>(device_type));
}
bool Face(int b) { return b >= SDL_CONTROLLER_BUTTON_A && b <= SDL_CONTROLLER_BUTTON_Y; }
// the buttons that choose and go back in the port's settings menu, and in the game's menus (those bound to its A and B)
int SettingsChoose(u32 family) { return family == G::Nintendo ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A; }
int SettingsBack(u32 family) { return family == G::Nintendo ? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_B; }
int ChooseButton(u32 family) { const int a = input_pad_binds()[C_A]; return Face(a) ? a : SettingsChoose(family); }
int BackButton(u32 family) { const int b = input_pad_binds()[C_B]; return Face(b) ? b : SettingsBack(family); }

// a pad button's label on the device in use (SDL maps buttons by position: A south, B east, X west, Y north)
const char* Label(int button) {
    const u32 dev = G::device.load(std::memory_order_relaxed);
    static const char* const xbox[] = {"A", "B", "X", "Y", "View", "Guide", "Menu", "LS", "RS", "LB", "RB", "D-pad up", "D-pad down", "D-pad left", "D-pad right"};
    static const char* const ps[] = {"Cross", "Circle", "Square", "Triangle", "Create", "PS", "Options", "L3", "R3", "L1", "R1", "D-pad up", "D-pad down", "D-pad left", "D-pad right"};
    static const char* const nin[] = {"B", "A", "Y", "X", "-", "Home", "+", "LS", "RS", "L", "R", "D-pad up", "D-pad down", "D-pad left", "D-pad right"};
    if (button == PAD_TRIGGER_LEFT || button == PAD_TRIGGER_RIGHT) {
        static const char* const triggers[3][2] = {{"LT", "RT"}, {"L2", "R2"}, {"ZL", "ZR"}};
        return triggers[dev == G::PlayStation ? 1 : dev == G::Nintendo ? 2 : 0][button == PAD_TRIGGER_RIGHT];
    }
    if (button < 0 || button > SDL_CONTROLLER_BUTTON_DPAD_RIGHT) return "";
    return dev == G::PlayStation ? ps[button] : dev == G::Nintendo ? nin[button] : xbox[button];
}
const char* PadName(u32 control) { return control < C_COUNT ? Label(input_pad_binds()[control]) : ""; }

const char* RoleName(u32 role) {
    const u32 dev = G::device.load(std::memory_order_relaxed);
    switch (role) {
    case G::PadChoose: return Label(ChooseButton(dev));
    case G::PadCancel: return Label(BackButton(dev));
    case G::PadMenuChoose: return Label(SettingsChoose(dev));
    case G::PadMenuCancel: return Label(SettingsBack(dev));
    case G::PadL1: return Label(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    case G::PadR1: return Label(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    case G::PadBack: return Label(SDL_CONTROLLER_BUTTON_BACK);
    case G::PadStick: return "Left stick";
    case G::PadDpad: return "D-pad";
    default: return "";
    }
}

std::string BoundKey(int control) {
    const int sym = control >= 0 && control < C_COUNT ? input_key_binds()[control] : -1;
    if (sym < 0) return "";
    std::string name = SDL_GetKeyName(static_cast<SDL_Keycode>(sym));
    if (name == "Return") name = "Enter";
    else if (name == "Escape") name = "Esc";
    return name;
}
// a control's key, or the circle pad's four (G::KeyStick)
const char* KeyName(u32 control) {
    static thread_local std::string name;
    if (control == G::KeyStick) {   // "WASD" when each is a letter, else their names
        const std::string up = BoundKey(C_CUP), left = BoundKey(C_CLEFT), down = BoundKey(C_CDOWN), right = BoundKey(C_CRIGHT);
        if (up.size() == 1 && left.size() == 1 && down.size() == 1 && right.size() == 1) name = up + left + down + right;
        else if (up.empty() && left.empty() && down.empty() && right.empty()) name = "arrows";
        else name = up + " " + left + " " + down + " " + right;
    } else {
        name = BoundKey(control < C_COUNT ? static_cast<int>(control) : -1);
    }
    return name.c_str();
}

void Apply(u32 dev) {
    const bool device = G::device.exchange(dev) != dev;
    version.fetch_add(1);
    if (device) {
        static const char* const names[] = {"unknown", "keyboard", "Xbox", "PlayStation", "Nintendo"};
        std::fprintf(stderr, "[input] the buttons' names and pictures: %s\n", names[dev]);
    }
}

}  // namespace

extern "C" void lm_input_device(int pad, int sdl_type) {
    static bool named;
    if (!named) {
        named = true;
        G::key_name.store(KeyName); G::pad_name.store(PadName); G::role_name.store(RoleName);
    }
    if (pad) device_type = static_cast<u32>(sdl_type);
    const u32 dev = Forced() ? Forced() : pad ? DeviceOf(sdl_type) : u32{G::Keyboard};
    if (dev != G::device.load(std::memory_order_relaxed)) Apply(dev);
}
extern "C" int lm_input_keyboard_active(void) { return G::device.load(std::memory_order_relaxed) == G::Keyboard; }
extern "C" int lm_input_pad_active(void) {
    const u32 dev = G::device.load(std::memory_order_relaxed);
    return dev == G::Xbox || dev == G::PlayStation || dev == G::Nintendo;
}
extern "C" void lm_input_bindings_changed(void) { Apply(G::device.load()); }
extern "C" int lm_settings_choose(void) { return SettingsChoose(PadFamily()); }
extern "C" int lm_settings_back(void) { return SettingsBack(PadFamily()); }
extern "C" const char* lm_pad_label(int button) { return Label(button); }

// ---- the game's pictures of its buttons ----
// Two textures have them all: the sheet its text takes them from (15 cells of 20 x 20, Start's twice as wide) and the X that floats
// over Luigi's head by a thing to look at. Both are drawn here in shapes, at 8 times the game's size (or a texture pack's), each with
// what the player presses for it: a pad's letter or symbol, its shoulder's name, a key.
namespace {

struct Sheet { uint32_t w, h; int fmt; uint64_t hash; };
constexpr Sheet kSheets[] = {{128, 64, 13, 0x3A4FC028FCCEBC0Aull}, {32, 32, 13, 0xB8CAA3234E5188F8ull}, {64, 64, 13, 0xDDC570D1D262823Eull}};
constexpr int TextSheet = 1, FloatingX = 2, AimHint = 3;

struct Canvas {   // one cell: u = pixels a unit of the game's picture; (0, 0) its top left
    uint8_t* rgba; uint32_t w, h; float u, x0, y0;
    void Blend(uint32_t px, uint32_t py, const float c[3], float a) const {
        if (a <= 0.f || px >= w || py >= h) return;
        uint8_t* p = rgba + (static_cast<std::size_t>(h - 1 - py) * w + px) * 4;   // (rows bottom first)
        const float was = p[3] / 255.f, out = a + was * (1.f - a);
        for (int k = 0; k < 3; k++) p[k] = static_cast<uint8_t>(std::lround((c[k] * 255.f * a + p[k] * was * (1.f - a)) / std::max(out, 1e-4f)));
        p[3] = static_cast<uint8_t>(std::lround(out * 255.f));
    }
    // a shape by its distance function (units, negative inside), over the cell's cw x ch units
    template <class D, class C> void Fill(float cw, float ch, D&& distance, C&& color) const {
        const uint32_t ax = static_cast<uint32_t>(std::max(0.f, x0 * u)), ay = static_cast<uint32_t>(std::max(0.f, y0 * u));
        const uint32_t bx = std::min(w, static_cast<uint32_t>((x0 + cw) * u)), by = std::min(h, static_cast<uint32_t>((y0 + ch) * u));
        for (uint32_t py = ay; py < by; py++) for (uint32_t px = ax; px < bx; px++) {
            const float x = (static_cast<float>(px) + .5f) / u - x0, y = (static_cast<float>(py) + .5f) / u - y0;
            const float a = std::clamp(.5f - distance(x, y) * u, 0.f, 1.f);
            if (a > 0.f) { float c[4]; color(x, y, c); Blend(px, py, c, a * c[3]); }
        }
    }
};
float Box(float x, float y, float cx, float cy, float hw, float hh, float r) {
    const float qx = std::fabs(x - cx) - hw + r, qy = std::fabs(y - cy) - hh + r;
    return std::hypot(std::max(qx, 0.f), std::max(qy, 0.f)) + std::min(std::max(qx, qy), 0.f) - r;
}
float Segment(float px, float py, float ax, float ay, float bx, float by) {
    const float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
    const float t = l > 0.f ? std::clamp(((px - ax) * dx + (py - ay) * dy) / l, 0.f, 1.f) : 0.f;
    return std::hypot(px - ax - t * dx, py - ay - t * dy);
}
struct Line { float ax, ay, bx, by; };
// a text's strokes in a box about (cx, cy), at most bw x bh; *thick: their half width
std::vector<Line> Text(const std::string& text, float cx, float cy, float bw, float bh, float* thick) {
    std::vector<Line> out;
    const float n = static_cast<float>(text.size()), wide = n * 4.f + (n - 1.f) * 1.9f;
    const float k = std::min(bw / wide, bh / 6.f);
    float x = cx - wide * k / 2.f; const float y = cy - 3.f * k;
    for (const char c : text) {
        const auto& s = G::LetterStrokes(c);
        for (std::size_t i = 0; i + 3 < s.size(); i += 2) {
            if (s[i] < 0.f) { i -= 1; continue; }        // (a line ends: the next starts after the -1)
            if (s[i + 2] < 0.f) { i += 1; continue; }
            out.push_back({x + s[i] * k, y + s[i + 1] * k, x + s[i + 2] * k, y + s[i + 3] * k});
        }
        if (c == '-') out.push_back({x + .5f * k, y + 3.f * k, x + 3.5f * k, y + 3.f * k});
        if (c == '+') { out.push_back({x, y + 3.f * k, x + 4.f * k, y + 3.f * k}); out.push_back({x + 2.f * k, y + 1.f * k, x + 2.f * k, y + 5.f * k}); }
        x += 5.9f * k;
    }
    *thick = std::max(.62f * k, .28f);
    return out;
}
struct Look { float fill[4], rim[4], ink[4]; };
constexpr Look kText{{.98f, .98f, .98f, 1}, {.06f, .05f, .08f, 1}, {.16f, .15f, .2f, 1}};

void Lines(const Canvas& c, float cw, float ch, const std::vector<Line>& lines, float thick, const float* ink) {
    c.Fill(cw, ch, [&](float x, float y) { float d = 1e9f; for (const Line& l : lines) d = std::min(d, Segment(x, y, l.ax, l.ay, l.bx, l.by)); return d - thick; },
           [&](float, float, float* o) { std::copy(ink, ink + 4, o); });
}
// what a button shows: a PlayStation symbol, or a text (one letter on a face button's disc, else in a box)
struct Mark { std::string text; u32 symbol = G::NoSymbol; bool disc = false; };
void Symbol(const Canvas& c, float cw, float ch, float cx, float cy, float r, u32 symbol, float thick, const float* ink) {
    std::vector<Line> l;
    const float k = r * .62f;
    if (symbol == G::Circle) {
        c.Fill(cw, ch, [&](float x, float y) { return std::fabs(std::hypot(x - cx, y - cy) - k) - thick; }, [&](float, float, float* o) { std::copy(ink, ink + 4, o); });
        return;
    }
    if (symbol == G::Cross) l = {{cx - k * .85f, cy - k * .85f, cx + k * .85f, cy + k * .85f}, {cx - k * .85f, cy + k * .85f, cx + k * .85f, cy - k * .85f}};
    else if (symbol == G::Square) { const float q = k * .85f; l = {{cx - q, cy - q, cx + q, cy - q}, {cx + q, cy - q, cx + q, cy + q}, {cx + q, cy + q, cx - q, cy + q}, {cx - q, cy + q, cx - q, cy - q}}; }
    else { const float t = k * 1.15f, y = cy + k * .15f; l = {{cx, y - t, cx + t * .87f, y + t * .5f}, {cx + t * .87f, y + t * .5f, cx - t * .87f, y + t * .5f}, {cx - t * .87f, y + t * .5f, cx, y - t}}; }
    Lines(c, cw, ch, l, thick, ink);
}
void Button(const Canvas& c, float cw, float ch, const Mark& m, float radius, const Look& look) {
    const float cx = cw / 2, cy = ch / 2;
    const auto rim = [&](float, float, float* o) { std::copy(look.rim, look.rim + 4, o); };
    const auto fill = [&](float, float, float* o) { std::copy(look.fill, look.fill + 4, o); };
    if (m.disc) {
        c.Fill(cw, ch, [&](float x, float y) { return std::hypot(x - cx, y - cy) - radius; }, rim);
        c.Fill(cw, ch, [&](float x, float y) { return std::hypot(x - cx, y - cy) - radius + 1.f; }, fill);
        if (m.symbol != G::NoSymbol) { Symbol(c, cw, ch, cx, cy, radius - 1.f, m.symbol, .62f, look.ink); return; }
        float t; const auto l = Text(m.text, cx, cy, radius, radius * 1.16f, &t); Lines(c, cw, ch, l, t, look.ink);
        return;
    }
    const float hw = std::min(cw / 2 - 1.f, m.text.size() > 2 ? cw / 2 - 1.f : radius), hh = radius - .6f;
    c.Fill(cw, ch, [&](float x, float y) { return Box(x, y, cx, cy, hw, hh, 2.4f); }, rim);
    c.Fill(cw, ch, [&](float x, float y) { return Box(x, y, cx, cy, hw - 1.f, hh - 1.f, 1.6f); }, fill);
    float t; const auto l = Text(m.text, cx, cy, hw * 2 - 4.2f, hh * 1.12f, &t); Lines(c, cw, ch, l, t, look.ink);
}

Mark PadMark(int button) {
    const u32 dev = PadFamily();
    static const char* const letters[3][4] = {{"A", "B", "X", "Y"}, {"", "", "", ""}, {"B", "A", "Y", "X"}};
    static const u32 symbols[4] = {G::Cross, G::Circle, G::Square, G::Triangle};
    if (Face(button)) return dev == G::PlayStation ? Mark{"", symbols[button], true} : Mark{letters[dev == G::Nintendo ? 2 : 0][button], G::NoSymbol, true};
    static const char* const other[3][11] = {{"", "", "", "", "VIEW", "", "MENU", "LS", "RS", "LB", "RB"}, {"", "", "", "", "SHARE", "PS", "OPT", "L3", "R3", "L1", "R1"},
                                             {"", "", "", "", "-", "", "+", "LS", "RS", "L", "R"}};
    const int f = dev == G::PlayStation ? 1 : dev == G::Nintendo ? 2 : 0;
    if (button == PAD_TRIGGER_LEFT) return {f == 1 ? "L2" : f == 2 ? "ZL" : "LT"};
    if (button == PAD_TRIGGER_RIGHT) return {f == 1 ? "R2" : f == 2 ? "ZR" : "RT"};
    if (button >= 0 && button < 11) return {other[f][button]};
    static const char* const ways[4] = {"UP", "DOWN", "LEFT", "RIGHT"};
    return {button >= SDL_CONTROLLER_BUTTON_DPAD_UP && button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT ? ways[button - SDL_CONTROLLER_BUTTON_DPAD_UP] : "-"};
}
std::string KeyMark(int control) {   // a key's name, short and in the strokes there are (capitals and digits)
    std::string name = BoundKey(control), out;
    static const std::pair<const char*, const char*> shorter[] = {{"Left Shift", "SHIFT"}, {"Right Shift", "SHIFT"}, {"Left Ctrl", "CTRL"}, {"Right Ctrl", "CTRL"},
        {"Left Alt", "ALT"}, {"Right Alt", "ALT"}, {"Backspace", "BACK"}, {"Escape", "ESC"}, {"CapsLock", "CAPS"}, {"PageUp", "PGUP"}, {"PageDown", "PGDN"}, {"Delete", "DEL"}, {"Insert", "INS"}};
    for (const auto& [from, to] : shorter) if (name == from) return to;
    for (const char c : name) if (const int up = std::toupper(static_cast<unsigned char>(c)); (up >= 'A' && up <= 'Z') || (up >= '0' && up <= '9')) out += static_cast<char>(up);
    return out.empty() ? (name.empty() ? "-" : "KEY") : out.substr(0, 5);
}
Mark MarkOf(int control) {
    if (G::device.load(std::memory_order_relaxed) == G::Keyboard) return {KeyMark(control)};
    const int b = input_pad_binds()[control];
    return b >= 0 ? PadMark(b) : Mark{"-"};
}

void Cross(const Canvas& c, int lit) {   // the D-pad; lit: 1 up and down, 2 left and right
    const auto shape = [](float x, float y, float grow) { return std::min(Box(x, y, 10, 10, 2.4f + grow, 6.f + grow, .6f), Box(x, y, 10, 10, 6.f + grow, 2.4f + grow, .6f)); };
    c.Fill(20, 20, [&](float x, float y) { return shape(x, y, 1.f); }, [](float, float, float* o) { std::copy(kText.rim, kText.rim + 4, o); });
    c.Fill(20, 20, [&](float x, float y) { return shape(x, y, 0.f); }, [](float, float, float* o) { std::copy(kText.fill, kText.fill + 4, o); });
    for (int i = 0; i < 2 && lit; i++) {
        const float s = i ? 1.f : -1.f, cx = lit == 2 ? 10.f + 4.1f * s : 10.f, cy = lit == 1 ? 10.f + 4.1f * s : 10.f;
        Lines(c, 20, 20, lit == 1 ? std::vector<Line>{{cx - 1.f, cy - .5f * s, cx, cy + .6f * s}, {cx, cy + .6f * s, cx + 1.f, cy - .5f * s}}
                                  : std::vector<Line>{{cx - .5f * s, cy - 1.f, cx + .6f * s, cy}, {cx + .6f * s, cy, cx - .5f * s, cy + 1.f}}, .42f, kText.ink);
    }
}
void Stick(const Canvas& c, const char* letter) {
    c.Fill(20, 20, [](float x, float y) { return std::hypot(x - 10.f, y - 10.f) - 7.f; }, [](float, float, float* o) { std::copy(kText.rim, kText.rim + 4, o); });
    c.Fill(20, 20, [](float x, float y) { return std::hypot(x - 10.f, y - 10.f) - 6.f; }, [](float, float, float* o) { const float g[4] = {.72f, .72f, .75f, 1}; std::copy(g, g + 4, o); });
    c.Fill(20, 20, [](float x, float y) { return std::hypot(x - 10.f, y - 10.f) - 4.6f; }, [](float, float, float* o) { std::copy(kText.fill, kText.fill + 4, o); });
    float t; const auto l = Text(letter, 10.f, 10.f, 4.2f, 5.2f, &t); Lines(c, 20, 20, l, t, kText.ink);
}

void DrawTextSheet(uint8_t* rgba, uint32_t w, uint32_t h) {
    const float u = static_cast<float>(w) / 128.f;
    const bool keys = G::device.load(std::memory_order_relaxed) == G::Keyboard;
    std::memset(rgba, 0, std::size_t{w} * h * 4);
    const auto cell = [&](int col, int row) { return Canvas{rgba, w, h, u, col * 20.f, row * 20.f}; };
    static const int controls[2][4] = {{C_A, C_B, C_X, C_Y}, {C_L, C_R, C_ZL, C_ZR}};
    for (int row = 0; row < 2; row++) for (int col = 0; col < 4; col++) Button(cell(col, row), 20, 20, MarkOf(controls[row][col]), 7.f, kText);
    { Canvas c = cell(4, 0); c.x0 = 82.f; Button(c, 37, 20, MarkOf(C_START), 5.8f, kText); }
    Button(cell(4, 1), 20, 20, MarkOf(C_GBH), 7.f, kText);   // (the HOME button's place: what opens the Game Boy Horror, texts.cpp)
    if (keys) {
        Button(cell(0, 2), 20, 20, {"1-4"}, 7.f, kText);
        Button(cell(1, 2), 20, 20, {KeyMark(C_UP) + "-" + KeyMark(C_DOWN)}, 7.f, kText);
        Button(cell(2, 2), 20, 20, {KeyMark(C_LEFT) + "-" + KeyMark(C_RIGHT)}, 7.f, kText);
        std::string move; for (const int c : {C_CUP, C_CLEFT, C_CDOWN, C_CRIGHT}) move += KeyMark(c).substr(0, 1);
        Button(cell(3, 2), 20, 20, {move}, 7.f, kText);
        Button(cell(4, 2), 20, 20, {move}, 7.f, kText);
    } else {
        for (int i = 0; i < 3; i++) Cross(cell(i, 2), i);
        Stick(cell(3, 2), "L"); Stick(cell(4, 2), "L");
    }
}
void DrawFloatingX(uint8_t* rgba, uint32_t w, uint32_t h) {   // (the game's: a metal disc lit from above, the letter sunk into it)
    std::memset(rgba, 0, std::size_t{w} * h * 4);
    const Canvas c{rgba, w, h, static_cast<float>(w) / 32.f, 0.f, 0.f};
    const auto metal = [](float, float y, float* o) {
        const float t = std::clamp((y - 1.f) / 30.f, 0.f, 1.f), v = t < .12f ? .92f : .84f - .34f * t;
        o[0] = v * .92f; o[1] = v * .97f; o[2] = v * .98f; o[3] = 1.f;
    };
    const float ink[4] = {.17f, .22f, .23f, 1.f};
    const Mark m = MarkOf(C_X);
    const float cx = 16.f, cy = 16.f;
    const bool wide = !m.disc && m.text.size() > 1;
    const auto shape = [&](float x, float y, float in) { return wide ? Box(x, y, cx, cy, 15.f - in, 10.5f - in, 5.f - in) : std::hypot(x - cx, y - cy) - 14.4f + in; };
    c.Fill(32, 32, [&](float x, float y) { return shape(x, y, 0.f); }, [](float, float y, float* o) { const float v = .55f - .35f * y / 32.f; o[0] = v * .8f; o[1] = v; o[2] = v; o[3] = 1.f; });
    c.Fill(32, 32, [&](float x, float y) { return shape(x, y, 1.1f); }, metal);
    if (m.symbol != G::NoSymbol) { Symbol(c, 32, 32, cx, cy, 13.f, m.symbol, 1.35f, ink); return; }
    float t; const auto l = Text(m.text, cx, cy, wide ? 22.f : 12.f, wide ? 11.f : 15.f, &t); Lines(c, 32, 32, l, std::min(t, 1.5f), ink);
}

std::atomic<bool> pad_gyro{false};
// the hint shown while the Poltergust aims (the game's: a 3DS tilted, with four arrows): what aims here, with the same arrows,
// as far out as the game's (their tips 28 of the 64 from the middle: further, the game's place for it at the view's bottom left
// put the lower arrow's tip past the view's edge, 2026-12-21)
void DrawAimHint(uint8_t* rgba, uint32_t w, uint32_t h) {
    std::memset(rgba, 0, std::size_t{w} * h * 4);
    const Canvas c{rgba, w, h, static_cast<float>(w) / 64.f, 0.f, 0.f};
    const float white[4] = {.97f, .97f, .97f, 1}, black[4] = {.05f, .05f, .07f, 1}, gray[4] = {.45f, .45f, .5f, 1};
    const auto solid = [](const float* v) { return [v](float, float, float* o) { std::copy(v, v + 4, o); }; };
    for (int i = 0; i < 4; i++) {   // the arrows
        const float dx = i == 0 ? 0.f : i == 1 ? 1.f : i == 2 ? 0.f : -1.f, dy = i == 0 ? -1.f : i == 1 ? 0.f : i == 2 ? 1.f : 0.f;
        const float tx = 32 + dx * 26.5f, ty = 32 + dy * 26.5f;   // (the tip, its outline 1.4 beyond)
        const auto arrow = [=](float x, float y) {   // (a triangle pointing out)
            const float along = (tx - x) * dx + (ty - y) * dy, across = std::fabs((x - tx) * dy + (y - ty) * dx);
            return std::max({-along, along - 5.f, (across - along) * .7071f});
        };
        c.Fill(64, 64, [&](float x, float y) { return arrow(x, y) - 1.4f; }, solid(black));
        c.Fill(64, 64, arrow, solid(white));
    }
    const u32 dev = G::device.load(std::memory_order_relaxed);
    if (dev == G::Keyboard) {   // a mouse
        c.Fill(64, 64, [](float x, float y) { return Box(x, y, 32, 32, 12.f, 17.f, 11.5f); }, solid(black));
        c.Fill(64, 64, [](float x, float y) { return Box(x, y, 32, 32, 10.2f, 15.2f, 9.8f); }, solid(white));
        Lines(c, 64, 64, {{32, 17, 32, 29}, {22.5f, 29.5f, 41.5f, 29.5f}}, .8f, black);
        c.Fill(64, 64, [](float x, float y) { return Box(x, y, 32, 24, 1.9f, 3.6f, 1.9f); }, solid(gray));
    } else if (pad_gyro.load(std::memory_order_relaxed)) {   // the controller, turned
        const auto body = [](float x, float y) {
            const float b = Box(x, y, 32, 28.5f, 17.f, 8.5f, 7.f);
            const float l = Segment(x, y, 19.5f, 30.f, 17.f, 40.f) - 5.f, r = Segment(x, y, 44.5f, 30.f, 47.f, 40.f) - 5.f;
            return std::min({b, l, r});
        };
        c.Fill(64, 64, [&](float x, float y) { return body(x, y) - 1.8f; }, solid(black));
        c.Fill(64, 64, body, solid(white));
        for (const float x0 : {25.5f, 38.5f}) c.Fill(64, 64, [=](float x, float y) { return std::hypot(x - x0, y - 33.f) - 3.4f; }, solid(gray));
        Lines(c, 64, 64, {{17.5f, 27, 23.5f, 27}, {20.5f, 24, 20.5f, 30}}, 1.1f, gray);
        for (const auto& p : {std::pair{43.5f, 24.f}, std::pair{43.5f, 30.f}, std::pair{40.5f, 27.f}, std::pair{46.5f, 27.f}})
            c.Fill(64, 64, [=](float x, float y) { return std::hypot(x - p.first, y - p.second) - 1.4f; }, solid(gray));
    } else {   // the right stick
        c.Fill(64, 64, [](float x, float y) { return std::hypot(x - 32.f, y - 32.f) - 17.f; }, solid(black));
        c.Fill(64, 64, [](float x, float y) { return std::hypot(x - 32.f, y - 32.f) - 15.2f; }, solid(gray));
        c.Fill(64, 64, [](float x, float y) { return std::hypot(x - 32.f, y - 32.f) - 11.5f; }, solid(white));
        float t; const auto l = Text("R", 32.f, 32.f, 9.f, 12.f, &t); Lines(c, 64, 64, l, 1.2f, black);
    }
}

}  // namespace

// video.c: whether the controller in use aims by being turned (its gyro, the setting on)
extern "C" void lm_input_pad_gyro(int on) { if (pad_gyro.exchange(on != 0) != (on != 0)) version.fetch_add(1); }

extern "C" int lm_glyph_sheet(const uint8_t* level0, uint32_t w, uint32_t h, int fmt) {
    for (std::size_t i = 0; i < std::size(kSheets); i++) {
        const Sheet& s = kSheets[i];
        if (w == s.w && h == s.h && fmt == s.fmt && Common::CityHash64(reinterpret_cast<const char*>(level0), std::size_t{w} * h) == s.hash) return static_cast<int>(i) + 1;
    }
    return 0;
}
extern "C" void lm_glyph_patch(int sheet, uint8_t* rgba, uint32_t w, uint32_t h) {
    if (sheet < 1 || sheet > static_cast<int>(std::size(kSheets)) || w < kSheets[sheet - 1].w * 2) return;   // (the game's own size: its own pictures, until the large one is up)
    if (sheet == TextSheet) DrawTextSheet(rgba, w, h); else if (sheet == FloatingX) DrawFloatingX(rgba, w, h); else DrawAimHint(rgba, w, h);
}
// pica_vk.c, pica_gl.c: a sheet no texture pack replaces is replaced by its own picture, 8 times the game's size (textures.cpp's keys)
constexpr uint64_t GlyphKey = 0x504F4C5445520000ull;
extern "C" uint64_t lm_glyph_key(int sheet) { return sheet > 0 ? GlyphKey | static_cast<uint64_t>(sheet) : 0; }
extern "C" int lm_glyph_take(uint64_t key, const uint8_t** rgba, uint32_t* w, uint32_t* h) {
    if ((key & ~0xFFFFull) != GlyphKey) return 0;
    const int sheet = static_cast<int>(key & 0xFFFF);
    if (sheet < 1 || sheet > static_cast<int>(std::size(kSheets))) return -1;
    static const std::vector<uint8_t> clear(std::size_t{1024} * 512 * 4);   // (lm_glyph_patch draws into the upload)
    *rgba = clear.data(); *w = kSheets[sheet - 1].w * 8; *h = kSheets[sheet - 1].h * 8;
    return 1;
}
extern "C" void lm_glyph_fill(int, const uint8_t*, uint32_t, uint32_t, const uint8_t*, uint8_t*, uint32_t, uint32_t) {}
extern "C" int lm_glyph_cells(int, uint32_t, uint32_t, void (*)(void*, int, int, int, int, const uint8_t*), void*) { return 0; }
extern "C" unsigned lm_glyph_version(void) { return version.load(std::memory_order_relaxed); }
extern "C" unsigned lm_glyph_version_of(int) { return lm_glyph_version(); }
// (a texture's hash as packs and dumps name it: the renderers' tests)
extern "C" uint64_t lm_texture_new_hash(const uint8_t* level0, uint32_t w, uint32_t h, int fmt) {
    static const int bits[16] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8, 0, 0};
    return Common::CityHash64(reinterpret_cast<const char*>(level0), std::size_t{w} * h * bits[fmt & 15] / 8);
}
