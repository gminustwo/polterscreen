// The buttons' names and pictures for the device in use: an Xbox pad's letters, a PlayStation pad's symbols, a Nintendo pad's
// letters or the keyboard's keys, from the last input (video.c). The menu names them in its text (src/lm/button_glyphs.h, Keys);
// the game's own pictures of its buttons are drawn again in their textures as the renderer uploads them (lm_glyph_sheet,
// lm_glyph_patch), so they show what the player presses wherever the game has them.
// LM_BUTTON_ICONS=xbox|playstation|nintendo|keyboard forces one (tests).
#include <atomic>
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
extern "C" int lm_input_pad_active(void) {
    const u32 dev = G::device.load(std::memory_order_relaxed);
    return dev == G::Xbox || dev == G::PlayStation || dev == G::Nintendo;
}
extern "C" void lm_input_bindings_changed(void) { Apply(G::device.load()); }
extern "C" int lm_settings_choose(void) { return SettingsChoose(PadFamily()); }
extern "C" int lm_settings_back(void) { return SettingsBack(PadFamily()); }
extern "C" const char* lm_pad_label(int button) { return Label(button); }

// ---- the game's pictures of its buttons ----
extern "C" int lm_glyph_sheet(const uint8_t*, uint32_t, uint32_t, int) { return 0; }
extern "C" void lm_glyph_patch(int, uint8_t*, uint32_t, uint32_t) {}
extern "C" void lm_glyph_fill(int, const uint8_t*, uint32_t, uint32_t, const uint8_t*, uint8_t*, uint32_t, uint32_t) {}
extern "C" int lm_glyph_cells(int, uint32_t, uint32_t, void (*)(void*, int, int, int, int, const uint8_t*), void*) { return 0; }
extern "C" unsigned lm_glyph_version(void) { return version.load(std::memory_order_relaxed); }
extern "C" unsigned lm_glyph_version_of(int) { return lm_glyph_version(); }
// (a texture's hash as packs and dumps name it: the renderers' tests)
extern "C" uint64_t lm_texture_new_hash(const uint8_t* level0, uint32_t w, uint32_t h, int fmt) {
    static const int bits[16] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8, 0, 0};
    return Common::CityHash64(reinterpret_cast<const char*>(level0), std::size_t{w} * h * bits[fmt & 15] / 8);
}
