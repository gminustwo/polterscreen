// The player's settings for polterscreen: the emulator-based build's PlayerSettings (src/lm/overlay.h) in the same file
// and keys (user/lm/settings.ini [General], written by the launcher and the overlay), held by the same overlay
// (overlay_host.cpp) and published to the same shared state (src/lm/presentation.h, cheats.h, frame_rate.h).
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "dump.h"
#include "ini.h"
#include "log.h"
#include "lm.h"
#include "lm/cheats.h"
#include "lm/frame_rate.h"
#include "lm/overlay.h"
#include "lm/presentation.h"

std::string LmHideHome(const std::string& s);   // launcher.cpp: the home folder as ~ or %USERPROFILE% (launcher.log has no log writer to hide it)

namespace LM {

void PlayerSettings::Load(const std::string& path) {
    const LmIni::File file(path);
    const auto flag = [&](const char* key, bool& value) { value = file.Bool("General", key, value); };
    const auto number = [&](const char* key, float& value) {
        value = static_cast<float>(file.Number("General", key, value));
    };
    const auto within = [&](const char* key, float& value, float lo, float hi) { number(key, value); value = std::clamp(value, lo, hi); };
    flag("widescreen", widescreen);
    flag("ultrawide", ultrawide);
    ultrawide = ultrawide && widescreen;
    flag("fill_16_10", fill_16_10);
    fill_16_10 = fill_16_10 && widescreen;
    flag("aspect_4_3", aspect_4_3);
    within("camera_zoom", camera_zoom, CameraZoomMin, CameraZoomMax);
    flag("gyro_aim", gyro_aim);
    within("gyro_sensitivity", gyro_sensitivity, AimScaleMin, AimScaleMax);
    within("mouse_sensitivity", mouse_sensitivity, AimScaleMin, AimScaleMax);
    flag("show_hud", show_hud);
    within("hud_size", hud_size, .5f, 1.25f);
    flag("hud_within_16_9", hud_within_16_9);
    map_place = std::clamp(static_cast<int>(file.Number("General", "map_place", map_place)), static_cast<int>(Presentation::MapOff),
                           static_cast<int>(Presentation::MapPlaces) - 1);
    within("map_size", map_size, .5f, 1.5f);
    within("map_opacity", map_opacity, .3f, 1.f);
    within("panel_scale", panel_scale, .6f, 1.f);
    within("menu_backdrop", menu_backdrop, 0.f, .9f);
    within("menu_scale", menu_scale, .7f, 1.5f);
    flag("show_fps", show_fps);
    const auto rate = [&](const char* key, int& value, int otherwise) {
        value = static_cast<int>(file.Number("General", key, value));
        if (std::find(FrameRate::Choices.begin(), FrameRate::Choices.end(), value) == FrameRate::Choices.end()) value = otherwise;
    };
    rate("frame_rate", frame_rate, 60);
    flag("hdr", hdr);
    number("hdr_peak", hdr_peak);
    number("hdr_paper", hdr_paper);
    flag("fxaa", fxaa);
    flag("smooth_packs", smooth_packs);
    flag("gc_colors", gc_colors);
    within("brightness", brightness, .5f, 1.5f);
    within("contrast", contrast, .5f, 1.5f);
    within("saturation", saturation, .5f, 1.5f);
    stereo = std::clamp(static_cast<int>(file.Number("General", "stereo", stereo)), 0, static_cast<int>(StereoNames.size()) - 1);
    within("stereo_depth", stereo_depth, StereoDepthMin, StereoDepthMax);
    flag("stereo_swap", stereo_swap);
    flag("infinite_health", infinite_health);
    flag("infinite_element", infinite_element);
    flag("fast_walk", fast_walk);
    flag("no_fright", no_fright);
    flag("instant_capture", instant_capture);
    flag("biff_down", biff_down);
    flag("biff_swings", biff_swings);
    flag("amiibo_luigi", amiibo_luigi);
    flag("amiibo_boo", amiibo_boo);
    flag("amiibo_toad", amiibo_toad);
    flag("amiibo_mario", amiibo_mario);
    language = static_cast<int>(file.Number("General", "language", language));
    if (std::none_of(Languages.begin(), Languages.end(), [&](const Language& l) { return l.value == language; })) {
        language = 1;   // English
    }
    flag("discord_presence", discord_presence);
    player_name = file.String("General", "player_name", player_name);
    join_address = file.String("General", "join_address", join_address);
    online_mode = std::clamp(static_cast<int>(file.Number("General", "online_mode", online_mode)), 0, 2);
    flag("online_public", online_public);
    room_code = file.String("General", "room_code", room_code);
    flag("original_3ds", original_3ds);
    flag("skip_launcher", skip_launcher);
    flag("custom_video", custom_video);
    custom_resolution = std::clamp(static_cast<int>(file.Number("General", "custom_resolution", custom_resolution)), 0, 10);
    custom_aniso = AnisoChoice(static_cast<int>(file.Number("General", "custom_aniso", custom_aniso)));
    flag("custom_fsr", custom_fsr);
    flag("custom_power_saving", custom_power_saving);
    rate("custom_frame_rate", custom_frame_rate, 60);
}

void PlayerSettings::Save(const std::string& path) const {
    LmIni::File file(path);
    const auto flag = [&](const char* key, bool value) { file.SetBool("General", key, value); };
    const auto number = [&](const char* key, double value) { file.SetNumber("General", key, value); };
    flag("widescreen", widescreen);
    flag("ultrawide", ultrawide);
    flag("fill_16_10", fill_16_10);
    flag("aspect_4_3", aspect_4_3);
    number("camera_zoom", camera_zoom);
    flag("gyro_aim", gyro_aim);
    number("gyro_sensitivity", gyro_sensitivity);
    number("mouse_sensitivity", mouse_sensitivity);
    flag("show_hud", show_hud);
    number("hud_size", hud_size);
    flag("hud_within_16_9", hud_within_16_9);
    number("map_place", map_place);
    number("map_size", map_size);
    number("map_opacity", map_opacity);
    number("panel_scale", panel_scale);
    number("menu_backdrop", menu_backdrop);
    number("menu_scale", menu_scale);
    flag("show_fps", show_fps);
    number("frame_rate", frame_rate);
    flag("hdr", hdr);
    number("hdr_peak", hdr_peak);
    number("hdr_paper", hdr_paper);
    flag("fxaa", fxaa);
    flag("smooth_packs", smooth_packs);
    flag("gc_colors", gc_colors);
    number("brightness", brightness);
    number("contrast", contrast);
    number("saturation", saturation);
    number("stereo", stereo);
    number("stereo_depth", stereo_depth);
    flag("stereo_swap", stereo_swap);
    flag("infinite_health", infinite_health);
    flag("infinite_element", infinite_element);
    flag("fast_walk", fast_walk);
    flag("no_fright", no_fright);
    flag("instant_capture", instant_capture);
    flag("biff_down", biff_down);
    flag("biff_swings", biff_swings);
    flag("amiibo_luigi", amiibo_luigi);
    flag("amiibo_boo", amiibo_boo);
    flag("amiibo_toad", amiibo_toad);
    flag("amiibo_mario", amiibo_mario);
    number("language", language);
    flag("discord_presence", discord_presence);
    file.SetString("General", "player_name", player_name);
    file.SetString("General", "join_address", join_address);
    number("online_mode", online_mode);
    flag("online_public", online_public);
    file.SetString("General", "room_code", room_code);
    flag("original_3ds", original_3ds);
    flag("skip_launcher", skip_launcher);
    flag("custom_video", custom_video);
    number("custom_resolution", custom_resolution);
    number("custom_aniso", custom_aniso);
    flag("custom_fsr", custom_fsr);
    number("custom_frame_rate", custom_frame_rate);
    flag("custom_power_saving", custom_power_saving);
    if (!file.Save()) std::fprintf(stderr, "lm: could not write %s\n", LmHideHome(path).c_str());
}

} // namespace LM

namespace {
std::string settings_path;
// the console's user name, as co-op shows it: up to 10 characters as a 3DS's (UTF-8 kept whole), spaces trimmed;
// empty: Player
std::string CoopName(std::string name) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!name.empty() && space(name.back())) name.pop_back();
    std::size_t lead = 0;
    while (lead < name.size() && space(name[lead])) lead++;
    name.erase(0, lead);
    std::size_t cut = 0;
    int chars = 0;
    while (cut < name.size() && chars < 10) {
        cut++;
        while (cut < name.size() && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80) cut++;
        chars++;
    }
    name.resize(cut);
    return name.empty() ? "Player" : name;
}
}

extern "C" int lm_settings_load(const char* path) {
    settings_path = path ? path : "";
    std::FILE* f = path ? std::fopen(path, "rb") : nullptr;
    if (f) std::fclose(f);
    LM::PlayerSettings p;
    if (f) p.Load(settings_path);
    LM::GetOverlay().SetPlayerSettings(p);   // publishes them (presentation, extras, frame rate)
    std::fprintf(stderr, "lm: settings %s%s (cheats %#x)\n", path ? LmHideHome(path).c_str() : "(none)", f ? "" : " not found, defaults",
                 LM::Cheats::enabled.load());
    if (f) log_settings_file(path);   // all of them, for the log (log.c)
    return f ? 0 : -1;
}

extern "C" int lm_settings_frame_rate(void) {
    return LM::GetOverlay().GetPlayerSettings().AsPlayed().frame_rate;
}

// main.c: 4:3 mode as the game starts (not in 3DS mode): its window opens 4:3
extern "C" int lm_settings_aspect_4_3(void) {
    return LM::GetOverlay().GetPlayerSettings().AsPlayed().aspect_4_3;
}

// main.c, once the settings are read: 3DS mode when the player's setting has it. Published again as played
// (PlayerSettings::AsPlayed: the 3DS's 5:3 view); main.c then gives video.c the two screens. The player's own settings
// stay as they are, and are saved as they are; the video and texture settings apply as usual.
extern "C" int lm_original_3ds_start(void) {
    auto& overlay = LM::GetOverlay();
    const LM::PlayerSettings p = overlay.GetPlayerSettings();
    if (!p.original_3ds) return 0;
    LM::Presentation::original.store(true, std::memory_order_relaxed);
    overlay.SetPlayerSettings(p);   // (publishes them as played)
    std::fprintf(stderr, "lm: 3DS mode: both screens (top above bottom) in the 3DS's 5:3 view, the HUD on the touch "
                         "screen (widescreen, ultrawide, 16:10 and the camera zoom left off)\n");
    return 1;
}

extern "C" int lm_settings_language(void) {
    const int language = LM::GetOverlay().GetPlayerSettings().language;
    return std::any_of(LM::Languages.begin(), LM::Languages.end(), [&](const LM::Language& l) { return l.value == language; }) ? language : 1;
}

extern "C" int lm_settings_region(void) { return 1; }   // (cfg's codes: the USA)

extern "C" int lm_settings_save(void) {
    if (settings_path.empty()) return -1;
    char* before = log_read_text(settings_path.c_str());   // what this save changed, for the log (log.c)
    LM::GetOverlay().GetPlayerSettings().Save(settings_path);
    char* after = log_read_text(settings_path.c_str());
    log_settings_changes(before, after);
    std::free(before);
    std::free(after);
    return 0;
}

/// The renderer's view of the player's picture settings (pica_vk.c, video.c).
extern "C" float lm_bloom(void) {
    return 1.f;   // (Polterscreen: msr2ds's Bloom row is not offered, and its glow pass is Samus Returns': the game's own)
}

/// FXAA on the game's picture (video.c, video_gl.c)
extern "C" int lm_fxaa(void) {
    return LM::Presentation::fxaa.load(std::memory_order_relaxed);
}

/// Texture packs' textures filtered smoothly (pica_vk.c, pica_gl.c sampler_for)
extern "C" int lm_smooth_packs(void) {
    return LM::Presentation::smooth_packs.load(std::memory_order_relaxed);
}

/// The world's warm colors toward the GameCube game's (pica_vk.c, pica_gl.c: how strongly, 0 off)
extern "C" float lm_gc_colors(void) {
    return LM::Presentation::gc_colors.load(std::memory_order_relaxed) ? 1.f : 0.f;
}

/// The picture's brightness, contrast and saturation (1 = as drawn); 1 when all three are as drawn
extern "C" int lm_grade(float* v) {
    namespace P = LM::Presentation;
    v[0] = P::brightness.load(std::memory_order_relaxed);
    v[1] = P::contrast.load(std::memory_order_relaxed);
    v[2] = P::saturation.load(std::memory_order_relaxed);
    v[3] = 0.f;
    return v[0] == 1.f && v[1] == 1.f && v[2] == 1.f ? 0 : 1;
}

/// Stereoscopic 3D (#17): the mode (0 off), the 3DS's 3D slider and the eyes swapped (gsp.c, video.c)
extern "C" int lm_stereo(float* depth, int* swap) {
    namespace P = LM::Presentation;
    *depth = P::stereo_depth.load(std::memory_order_relaxed);
    *swap = P::stereo_swap.load(std::memory_order_relaxed);
    return P::stereo.load(std::memory_order_relaxed);
}

extern "C" int lm_hdr(float* peak, float* paper) {
    namespace P = LM::Presentation;
    *peak = P::hdr_peak.load(std::memory_order_relaxed);
    *paper = P::hdr_paper.load(std::memory_order_relaxed);
    return P::hdr.load(std::memory_order_relaxed);
}

extern "C" const char* lm_settings_file(void) {
    return settings_path.c_str();
}

// the player's name as set now (cfg's user name as the game starts; uds.c's node info at each network: a change shows from
// the next room). The calling thread's copy
extern "C" const char* lm_settings_player_name(void) {
    thread_local std::string name;
    name = CoopName(LM::GetOverlay().GetPlayerSettings().player_name);
    return name.c_str();
}

// co-op (uds.c): the hosts the menu's Join address names, as set now (a change counts from the next search)
extern "C" void lm_settings_join_address(char* out, size_t size) {
    if (!size) return;
    const std::string a = LM::GetOverlay().GetPlayerSettings().join_address;
    std::snprintf(out, size, "%s", a.c_str());
}

// online rooms (uds_online.c): 0 off, 1 direct first, 2 relay only; the room listed for everyone; the code of a room to
// join (empty: the public rooms are shown), as set now
extern "C" int lm_settings_online_mode(void) { return LM::GetOverlay().GetPlayerSettings().online_mode; }
extern "C" int lm_settings_online_public(void) { return LM::GetOverlay().GetPlayerSettings().online_public ? 1 : 0; }
extern "C" void lm_settings_room_code(char* out, size_t size) {
    if (!size) return;
    const std::string c = LM::GetOverlay().GetPlayerSettings().room_code;
    std::snprintf(out, size, "%s", c.c_str());
}

extern "C" float lm_gyro_scale(void) { return LM::Presentation::gyro.load(std::memory_order_relaxed); }
extern "C" float lm_mouse_scale(void) { return LM::Presentation::mouse.load(std::memory_order_relaxed); }
