// Copyright 2026 Polterscreen
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// How Luigi's Mansion is shown on one screen: the player's settings as the runtime reads them, and the view's shape. The menu
// publishes the settings here (PlayerSettings::Publish); native/runtime/lm/screen.cpp, ui.cpp and camera.cpp read them.

#pragma once

#include <algorithm>
#include <atomic>

namespace LM::Presentation {

/// The single screen: the top screen fills the window, the touch screen's panels are drawn on it by the game (lm/ui.cpp).
inline std::atomic<bool> enabled{false};
/// 3DS mode (PlayerSettings::original_3ds), as the game started: both screens, the top one above the touch screen, in the
/// 3DS's 5:3 view (PlayerSettings::AsPlayed). Set once at the start (settings.cpp lm_original_3ds_start); never in the launcher.
inline std::atomic<bool> original{false};

// ---- the view ----
/// Widescreen: the game's camera sees a 16:9 view. Ultrawide, with it: a window wider than 16:9 is filled, up to 32:9. Fill
/// 16:10, with it: one taller, down to 16:10. 4:3 mode, in place of them: the 3DS's width with more above and below.
inline std::atomic<bool> widescreen{true};
inline std::atomic<bool> ultrawide{true};
inline std::atomic<bool> fill_16_10{true};
inline std::atomic<bool> aspect_4_3{false};
inline constexpr float NativeAspect = 400.f / 240.f;
inline constexpr float WideAspect = 16.f / 9.f;
inline constexpr float UltraAspect = 32.f / 9.f;
inline constexpr float TallAspect = 16.f / 10.f;
inline constexpr float FourThreeAspect = 4.f / 3.f;
/// The view's aspect in effect, from the window (lm/screen.cpp).
inline std::atomic<float> view_aspect{NativeAspect};
/// The camera's zoom in play: above 1 closer, below 1 further back (its field of view; lm/camera.cpp).
inline std::atomic<float> zoom{1.f};
/// The controller's gyro to the console's (0: not used; runtime/motion.c), the mouse's movement to the right stick's (video.c).
inline std::atomic<float> gyro{1.f}, mouse{1.f};
/// The amiibo functions on (lm/amiibo.cpp): 1 Luigi, 2 Boo, 4 Toad, 8 Mario.
inline std::atomic<int> amiibo{0};

// ---- the interface (lm/ui.cpp) ---- (sizes: 1 is the 3DS's)
inline std::atomic<bool> show_hud{true};          ///< Luigi's health, the elements, the Boo Radar, the money found
inline std::atomic<float> hud_size{1.f};
inline std::atomic<bool> hud_within_16_9{false};  ///< In a wider view the HUD keeps to the corners of its middle 16:9
/// The mansion's map of the Game Boy Horror, small in a corner of the view in play.
enum MapPlace : int { MapOff = -1, MapTopLeft, MapTopRight, MapBottomLeft, MapPlaces };
inline std::atomic<int> map_place{MapTopRight};
inline std::atomic<float> map_size{1.f};
inline std::atomic<float> map_opacity{.85f};
/// The Game Boy Horror opened over the view, and the touch screen's other panels: their height, and how much the game behind is darkened.
inline std::atomic<float> panel_scale{1.f};
inline std::atomic<float> menu_backdrop{.5f};

/// A call answered: E. Gadd on the Game Boy Horror's screen, shown in the map's corner (ui.cpp's lm_call_inset)
inline std::atomic<bool> call_up{false};
/// The map in the corner as the view shows it, for the black line around it (overlay.cpp): its panel in the view's pixels (240
/// high) from its middle, y down, and its opacity (0: not shown)
inline std::atomic<float> map_frame_x{0.f}, map_frame_y{0.f}, map_frame_w{0.f}, map_frame_h{0.f}, map_frame_alpha{0.f};
/// The lab's amiibo list (ui.cpp): its rows' check boxes (Luigi, Boo, Toad, Mario) for overlay.cpp, their middles in the view's
/// pixels (240 high) from its middle, y down, and how solid each is (0: not shown); which are checked is `amiibo`
inline std::atomic<float> amiibo_check_x[4]{}, amiibo_check_y[4]{}, amiibo_check_alpha[4]{};

// ---- the picture ----
inline std::atomic<bool> hdr{false};
inline std::atomic<float> hdr_peak{0.f}, hdr_paper{0.f};   ///< nits, 0: the display's
inline std::atomic<bool> fxaa{false};
inline std::atomic<bool> smooth_packs{false};
/// The world's warm colors toward the GameCube game's (pica.frag gc_colors): warm-lit whites, skin and wood less yellow
inline std::atomic<bool> gc_colors{true};
inline std::atomic<float> brightness{1.f}, contrast{1.f}, saturation{1.f};
/// Stereoscopic 3D: 0 off, 1 side by side at half width, 2 at full width; the 3DS's 3D slider; the eyes swapped.
inline std::atomic<int> stereo{0};
inline std::atomic<float> stereo_depth{1.f};
inline std::atomic<bool> stereo_swap{false};

} // namespace LM::Presentation
