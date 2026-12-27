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
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "lm.h"
#include "lm/boos.h"
#include "lm/presentation.h"
#include "cpu.h"
extern "C" {
#include "input.h"
uint32_t k_region_state(uint32_t addr);   // kernel.c: 0 outside the game's memory
int lm_overlay_visible(void);
double lm_test_clock(double t0);
extern volatile float g_pica_world_shift;   // pica_vk.c: the world moved sideways on the screen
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
constexpr uint32_t Parent = 0x0C, WorldAlpha = 0xF1, AnchorX = 0xEC, AnchorY = 0xED;
constexpr uint16_t FlagTouch = 0x2, FlagClip = 0x4;
constexpr uint32_t FontX = 0xF8, FontY = 0xFC;   // a text pane's
constexpr uint32_t TextMethods = 0x468874, PictureMethods = 0x467BE4, Anchors = 0x43FF40;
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
// a pane scaled for this draw. The game draws a text with its matrix, scale and all, and at a font size times that scale again
// (its layouts have no text in a scaled pane): Texts takes the second one out, for the scales added here.
struct Scaled { uint32_t pane; float x, y; };
std::vector<Scaled> scaled;
void Scale(uint32_t pane, float x, float y) {
    Set(pane + ScaleX, Rf(pane + ScaleX) * x);
    Set(pane + ScaleY, Rf(pane + ScaleY) * y);
    scaled.push_back({pane, x, y});
}
void Texts(uint32_t pane, float x, float y, int& left) {
    if (!Mapped(pane) || left-- <= 0) return;
    for (const Scaled& s : scaled) if (s.pane == pane) { x *= s.x; y *= s.y; }
    if (rd32(pane) == TextMethods && x > 0.f && y > 0.f && (x != 1.f || y != 1.f)) { Set(pane + FontX, Rf(pane + FontX) / x); Set(pane + FontY, Rf(pane + FontY) / y); }
    const uint32_t n = std::min<uint32_t>(rd32(pane + Children), 400), p = rd32(pane + ChildList);
    if (n && !Mapped(p)) return;
    for (uint32_t i = 0; i < n; i++) Texts(rd32(p + 4 * i), x, y, left);
}
void PutBack() {
    for (size_t i = kept.size(); i-- > 0;) wr32(kept[i].at, kept[i].was);
    kept.clear();
    scaled.clear();
}

// a pane and all under it not drawn (their transparency comes down the tree)
void Hide(uint32_t pane) {
    if (!pane) return;
    Keep(pane + Flags); Keep(pane + Alpha);
    wr16(pane + Flags, rd16(pane + Flags) | 0x88);
    g_mem[pane + Alpha] = 0;
}
void Fade(uint32_t pane, float by) {
    if (by > .999f) return;
    const float own = rd16(pane + Flags) & 8 ? g_mem[pane + Alpha] : 255.f;
    Keep(pane + Flags); Keep(pane + Alpha);
    wr16(pane + Flags, rd16(pane + Flags) | 0x88);
    g_mem[pane + Alpha] = static_cast<uint8_t>(std::clamp(own * by, 0.f, 255.f));
}

// the view's shape: a top-screen x is this much narrower in the picture than it will be seen
float Squeeze() { return P::NativeAspect / std::max(lm_view_aspect(), .5f); }
// the view's width in the 3DS's pixels (its height is 240)
float WideWidth() { return 240.f * lm_view_aspect(); }

// ---- the screens as they are now ----
// a touch-screen view: its middle in the view's pixels (from the view's middle, y down), its size, how solid; the part shown alone
// (a pane under the root: the rest is hidden)
struct PlaceOf { bool show; float x, y, scale, alpha; bool map; };
// the views of a screen with a part for each of the 3DS's (Look), for the menus not in the tables below
std::vector<uint32_t> paired;
bool Paired(uint32_t view) { return std::find(paired.begin(), paired.end(), view) != paired.end(); }
struct State {
    bool gbh = false;            // the Game Boy Horror's body is up
    uint32_t gbh_body = 0;
    bool open = false;           // ...and shown over the view
    float opened = 0.f;          // 0..1, easing
    bool hud = false;
    bool mansion = false;        // the Game Boy Horror's body there at all, shown or not (in the mansion: not the title, files, lab)
    bool message = false;
    bool other_lower = false;    // another touch-screen view is up (a menu's)
    bool phone = false;          // a call's box
    bool call = false;           // ...answered: E. Gadd talking on the Game Boy Horror's screen (its ringing box gone)
    bool bright = false;         // the brightness screen (a new file's first, the options')
    bool move_style = false;     // a choice of the training's first (the movement style, the light: Tr_Traning_T's N_Info_00,
                                 // with Cm_Pose_B under it)
    bool pause = false;          // the pause menu (Cm_Pose_T, its options' page too, with Cm_Pose_B under it)
    bool picture = false;        // the gallery's portrait looked at (Lb_GalleryPicture_B)
    bool gallery = false;        // a page of the gallery's (Lb_Gallery*)
    uint32_t dialog = 0;         // the game's box of words over the screen (Cm_Dialog's view)
    bool save = false;           // the save screen (Cm_Save_T, with Cm_FileSelect_B under it)
    bool files = false;          // the file select (Tl_FileSelect_T, with Cm_FileSelect_B under it)
    bool option = false;         // ...its Options (Tl_Option_T, there all along: its N_Option_00 not clear)
    uint32_t labo = 0;           // the lab's touch-screen view (Lb_Labo_B: its menu's buttons, Back and Confirm)
    uint32_t message_body = 0;   // the message box's body (Cm_Message: E. Gadd's words and the choices under them)
    uint32_t message_view = 0;
    float pause_bottom = 0.f;    // ...the bottom of its menu's box (its pixels, y up from the screen's middle)
    float hud_shown = 0.f;       // how solid the HUD is (the game fades it out in its scenes)
} st;
std::atomic<bool> in_play{false}, panel_up{false};
std::atomic<bool> want_open{false};
std::atomic<bool> phone_up{false}, dialog_up{false}, zoomed{false};
bool PWR_NFC_TEST() { static const bool on = std::getenv("PWR_NFC_AMIIBO") != nullptr; return on; }   // (services.c's test reader)
std::atomic<int> gbh_page{-1};     // the Game Boy Horror's page: 0 the map, 1 the items, 2 the ghosts, 3 the gallery's; -1 none
// the touch-screen views drawn this frame, where (for the mouse): the last one's place
struct Panel { float x, y, scale; bool on; };
Panel panel_now{}, panel_shown{};
// the map in the corner drawn this frame: its panel, as the view shows it (P::map_frame)
struct MapFrame { float x, y, w, h, alpha; } map_now{};

// ---- the menus that used both screens, as one picture ----
// The top screen's part smaller and moved up, the touch screen's panel (a file's data, what a menu's entry does) and its two button
// bars under it, without its own backgrounds: the top part's fills the view.
struct Deck { std::string_view layout; float scale, y; };   // y: the middle, in the view's pixels up from its own
constexpr float FileDeck = .70f, FileDeckUp = 48.f;   // the file select's top part (FilePictures)
constexpr Deck Decks[] = {
    {"Tl_Title_T", 1.f, 0.f}, {"Tl_FileSelect_T", FileDeck, FileDeckUp}, {"Tl_Option_T", .56f, 56.f}, {"Cm_Save_T", .62f, 52.f}, {"Cm_Pose_T", .56f, 50.f},
    {"Cm_OptionBright", .62f, 44.f},
};
// A pane of a layout moved (x, y up, in its parent's pixels) and scaled about its own middle; scale 0: not drawn. Under: the pane
// above it, for a name the layout has more than once. When: always, or only with the brightness screen up or only without it
enum When { Always, Bright, NotBright };
struct Part { std::string_view layout, pane; float x, y, scale; std::string_view under = {}; When when = Always; };
constexpr Part Parts[] = {
    // the title: the logo as large and where the 3DS shows it (over the mansion's front), "Press A" below it on the steps, its
    // letters as tall as the whole line, from its capitals down to the tails of its "p" and "y" (its bubble keeps its size), and
    // the copyright line small at the view's bottom
    {"Tl_Title_T", "T_Copyright_00", 0, -12, .54f},
    {"Tl_Title_B", "I_TitleB_00", 0, 0, 0}, {"Tl_Title_B", "P_TitleButton_00", 0, -88, .55f}, {"Tl_Title_B", "T_Start_00", 0, 0, 1.2f}, {"Tl_Title_B", "P_eManual_00", 0, 0, 0}, {"Tl_Title_B", "T_Home_00", 0, 0, 0},
    {"Cm_FileSelect_B", "P_MansionBG_00", 0, 0, 0}, {"Cm_FileSelect_B", "I_BG_01", 0, 0, 0}, {"Cm_FileSelect_B", "N_BGSmog_00", 0, 0, 0},
    {"Cm_FileSelect_B", "N_BGSmog_01", 0, 0, 0}, {"Cm_FileSelect_B", "P_MansionAdd_00", 0, 0, 0}, {"Cm_FileSelect_B", "P_MansionAdd_01", 0, 0, 0},
    {"Cm_FileSelect_B", "N_Info_03", 0, -59, .45f}, {"Cm_FileSelect_B", "N_Description_00", -117 * .55f, -59 - 109 * .55f, .45f, {}, NotBright},
    // the brightness screen (Decks: its picture smaller and up): what the touch screen said of it under its bar, above "B Back"
    // and "A Confirm" (N_Description_00 at 117, 109; its window 117, 93 left and down of that; the pause menu's below)
    {"Cm_FileSelect_B", "N_Description_00", -117 * .62f, -64.5f + 93 * .38f - 109, .38f, {}, Bright},
    {"Cm_FileSelect_B", "N_ButtonOp_00", 0, -6, .62f},
    // ("B Back" and "A Confirm" without the boxes behind them)
    {"Cm_FileSelect_B", "W_Button_00", 0, 0, 0, "P_ButtonReturn_00"}, {"Cm_FileSelect_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonReturn_00"},
    {"Cm_FileSelect_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonReturn_00"}, {"Cm_FileSelect_B", "W_Button_00", 0, 0, 0, "P_ButtonDecade_00"},
    {"Cm_FileSelect_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonDecade_00"}, {"Cm_FileSelect_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonDecade_00"},
    {"Cm_Save_T", "W_BG_04_LT_03", 0, 0, 0}, {"Cm_Save_T", "W_BG_04_LT_00", 0, 0, 0}, {"Cm_Save_T", "W_BG_04_LT_01", 0, 0, 0},
    {"Cm_Save_T", "W_BG_04_LT_02", 0, 0, 0}, {"Cm_Save_T", "I_Smog_00", 0, 0, 0}, {"Cm_Save_T", "I_Smog_01", 0, 0, 0},
    {"Cm_Achievement_B", "P_MansionBG_00", 0, 0, 0}, {"Cm_Achievement_B", "W_BG_04_LT_04", 0, 0, 0}, {"Cm_Achievement_B", "W_BG_04_LT_05", 0, 0, 0},
    {"Cm_Achievement_B", "W_BG_04_LT_06", 0, 0, 0}, {"Cm_Achievement_B", "W_BG_04_LT_07", 0, 0, 0},
    // (the pause menu's achievement list: "B Back" and "A Confirm" without their wooden plates; 2026-12-22, the user: "it
    // should just say that without the boxes like we've done everywhere else")
    {"Cm_Achievement_B", "W_Button_00", 0, 0, 0, "P_ButtonReturn_00"}, {"Cm_Achievement_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonReturn_00"},
    {"Cm_Achievement_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonReturn_00"}, {"Cm_Achievement_B", "W_Button_00", 0, 0, 0, "P_ButtonDecide_00"},
    {"Cm_Achievement_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonDecide_00"}, {"Cm_Achievement_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonDecide_00"},
    {"Cm_Pose_B", "I_BG_00", 0, 0, 0}, {"Cm_Pose_B", "W_BG_04_LT_03", 0, 0, 0}, {"Cm_Pose_B", "W_BG_04_LT_04", 0, 0, 0},
    {"Cm_Pose_B", "W_BG_04_LT_05", 0, 0, 0}, {"Cm_Pose_B", "W_BG_04_LT_06", 0, 0, 0}, {"Cm_Pose_B", "P_eManual_00", 0, 0, 0},
    {"Cm_Pose_B", "P_LaboAdd_00", 0, 0, 0}, {"Cm_Pose_B", "P_Description_00", 0, -68, .45f, {}, NotBright},
    {"Cm_Pose_B", "P_Description_00", 0, -64.5f - 16, .38f, {}, Bright},   // (the brightness screen's note, as the file select's)
    // (the pause menu's options: what the chosen one does, a text and a picture in the description's box, moved and sized
    // with it; a comment had taken this line out since 2026-12-20, and they stood over the options at the touch screen's size)
    {"Cm_Pose_B", "N_Traning_00", -55, -59 - 28 * .55f, .45f},
    {"Cm_Pose_B", "P_ButtonReturn_00", 83 * .38f, -7, .62f}, {"Cm_Pose_B", "P_ButtonDecade_00", -83 * .38f, -7, .62f},
    {"Lb_Labo_B", "P_LaboBG_00", 0, 0, 0}, {"Lb_Labo_B", "W_frame_00", 0, 0, 0}, {"Lb_Labo_B", "W_BodyFrame_00", 0, 0, 0},
    {"Lb_Labo_B", "W_AddEff_00", 0, 0, 0}, {"Lb_Labo_B", "I_Add_00", 0, 0, 0}, {"Lb_Labo_B", "N_ButtonOp_00", 0, -6, .62f},
    // the lab's menu: "B To Title Screen" and "A Confirm" without their wooden plates (2026-12-22, the user: "fix the Confirm
    // and to the title screen text on the bottom"; higher and larger: Arrange)
    {"Lb_Labo_B", "W_Button_00", 0, 0, 0, "P_ButtonReturn_00"}, {"Lb_Labo_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonReturn_00"},
    {"Lb_Labo_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonReturn_00"}, {"Lb_Labo_B", "W_Button_00", 0, 0, 0, "P_ButtonDecade_00"},
    {"Lb_Labo_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonDecade_00"}, {"Lb_Labo_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonDecade_00"},
    // the gallery's achievement list: "B Back" and "A Confirm" without their wooden plates (the user: "again get rid of the
    // background from the cancel and confirm buttons"), nor the touch screen's background under them (as the lab menu's)
    {"Lb_GalleryAchievement_B", "P_LaboBG_00", 0, 0, 0}, {"Lb_GalleryAchievement_B", "P_LaboAdd_00", 0, 0, 0},
    {"Lb_GalleryAchievement_B", "W_Button_00", 0, 0, 0, "P_ButtonReturn_00"}, {"Lb_GalleryAchievement_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonReturn_00"},
    {"Lb_GalleryAchievement_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonReturn_00"}, {"Lb_GalleryAchievement_B", "W_Button_00", 0, 0, 0, "P_ButtonDecide_00"},
    {"Lb_GalleryAchievement_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonDecide_00"}, {"Lb_GalleryAchievement_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonDecide_00"},
    // a portrait battle's results: the touch screen's backdrop and its glow (over the middle, they hid the top screen's results
    // under them; the panel of each player's attacks, downs and damage, shown in co-op, stays)
    {"Mn_BossRetry_B", "I_BG_00", 0, 0, 0}, {"Mn_BossRetry_B", "P_LaboAdd_00", 0, 0, 0},
    // the gallery's portrait: "Back" and "Portrait Battle" without their wooden plates
    {"Lb_GalleryPicture_B", "W_Button_00", 0, 0, 0, "P_ButtonReturn_00"}, {"Lb_GalleryPicture_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonReturn_00"},
    {"Lb_GalleryPicture_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonReturn_00"}, {"Lb_GalleryPicture_B", "W_Button_00", 0, 0, 0, "P_ButtonRetry_00"},
    {"Lb_GalleryPicture_B", "W_OperationButton_01__00", 0, 0, 0, "P_ButtonRetry_00"}, {"Lb_GalleryPicture_B", "W_OperationButton_01__02", 0, 0, 0, "P_ButtonRetry_00"},
    {"Cm_GBHPhone_B", "I_GBHBG_00", 0, 0, 0}, {"Cm_GBHPhone_B", "I_GBHBG_01", 0, 0, 0}, {"Cm_GBHPhone_B", "I_GBHMask_00", 0, 0, 0},
    {"Cm_GBHPhone_B", "W_Eff_00", 0, 0, 0},
};

// the touch screen's pictures with nothing to read or press: the wall behind a cutscene, black, the lower half of a big Game Boy
// Horror, the intro's map
constexpr std::string_view Never[] = {"Lb_Event_B", "Cm_Event_B", "Cm_BlackMask_B", "Lb_GBHBlackMask", "Cm_Search_B", "In_Intro_B", "Ed_Ending_B", "Ed_StaffRoll_B", "Rs_AreaResultBG_B",
                                         /* an area's results: the top screen's alone, at its size (2026-12-23, the user: "after
                                            that the bottom screen appears. we don't need it to be there at all for this section") */
                                         "Rs_AreaResultGhost_B", "Rs_AreaResultTreasure_B"};

/* The Game Boy Horror's pages: its own (Cm_GBH*), the training's manual, and the portrait battles' (Mn_GBHBossRetry_B: the
   ghost's name, the mode, the best time and health, on its screen in place of the map). Shown only with it open, there; the
   battles' page, taken for a touch-screen view of its own, stood over the middle of the fight (2026-12-26, the user's save
   state in the gallery's battle with Biff Atlas: "when doing the gallery there is lower screen elements on the screen") */
bool IsGbh(std::string_view name) { return name.substr(0, 6) == "Cm_GBH" || name.substr(0, 6) == "Mn_GBH" || name == "Tr_GBHManual_B"; }


// the gallery's achievement list: at the touch screen's own size. Smaller (.92), its rows stood off the cursor once the
// list had scrolled, half a row and more (2026-12-22, the user: "the bar is not over any acheivement. it's floating in the
// middle"; at .7 farther still): the game places its rows by sizes of its own that a scale does not reach
constexpr float AchievementScale = 1.f;

// ---- the gallery's portrait looked at, on a wide view: the two screens side by side ----
// The 3DS shows the portrait on the top screen and what it is (its frames, its name, what it says, "Back" and "Portrait
// Battle") on the touch screen; in one view that panel stood small in a corner over the portrait. On views 16:9 and wider
// the portrait (the world, moved sideways: g_pica_world_shift) is in the middle of a part as wide as it on the left, and
// the panel fills the rest, the touch screen's own background behind it from top to bottom (the gallery's wall ends a
// little beyond a 21:9 view: moved, its end is behind the panel), "Back" and "Portrait Battle" without their wooden plates
// (2026-12-22, the user: "there's another screen that needs to be reformatted"). Narrower views keep the corner.
// (PWR_LM_PICTURE_CORNER=1: the corner, as before)
constexpr float PicPortrait = 212.f;                 // the portrait's part: its frame (188 wide in the view) and a margin
constexpr float PicPanelW = 332.f, PicPanelH = 244.f;  // the panel's content (its description's box; top to the buttons)
constexpr float PicMargin = 12.f;
bool PictureSide() {
    static const bool corner = [] { const char* e = std::getenv("PWR_LM_PICTURE_CORNER"); return e && *e == '1'; }();
    return !corner && lm_view_aspect() >= 1.76f;
}
float PictureSideW() { return WideWidth() - PicPortrait; }   // the panel's part
float PictureScale() { return std::min({.85f, (PictureSideW() - 2.f * PicMargin) / PicPanelW, (240.f - PicMargin) / PicPanelH}); }
float PictureShift() { return (WideWidth() - PicPortrait) / WideWidth(); }   // the world to the left, of the half width

// the mansion's map in play: its middle in its view (N_Map_00, y down) and its size there
constexpr float MapX = 1.f, MapY = -9.f, MapW = 164.f, MapH = 128.f, MapScale = .42f;

/* Co-op's partner in the lab while the host chooses where to go: the lab's touch screen holds only a parchment (N_Com2P_00's
   W_Com2P_00, as large as the touch screen) and "End connection" in its middle (P_ButtonCutOff_00). Drawn over the scene's
   middle, under "Luigi is deciding where to go." (2026-12-26, the user, from their Steam Deck: "it has the bottom screen
   present and says end connection. I would think you would want that button and not the bottom screen. and the button is
   towards the bottom of the screen right?"). The parchment not drawn (Lower) and the button at the view's foot: the whole
   touch screen moved down, so a click or the controller's cursor finds it there (Touchable, panel_now). The game shows
   N_Com2P_00 (its own alpha up) only on the partner's side */
bool PartnerPanel(uint32_t view) { const uint32_t c = Find(view, "N_Com2P_00"); return c && g_mem[c + Alpha] != 0; }
constexpr float PartnerButtonY = 17.f, PartnerButtonHalf = 22.f;   // the button's middle up from the touch screen's; its plate's half height

PlaceOf Place(uint32_t view, std::string_view name) {
    const float big = P::panel_scale.load(std::memory_order_relaxed);
    for (const std::string_view n : Never) if (name == n) return {false, 0.f, 0.f, 1.f, 1.f, false};
    if (name == "Cm_GBHPhone_B") return {true, 0.f, 78.f, .6f, 1.f, false};
    if (!IsGbh(name)) {
        /* the gallery's achievement list: over the middle of the view, large (2026-12-22, the user: "the achievement list
           should appear over the main screen"; it was the corner's, as the gallery's notes on what is looked at) */
        if (name == "Lb_GalleryAchievement_B") return {true, 0.f, 0.f, AchievementScale, 1.f, false};
        if (name == "Lb_GalleryPicture_B" && PictureSide()) return {true, WideWidth() / 2 - PictureSideW() / 2, 0.f, PictureScale(), 1.f, false};
        if (name.substr(0, 10) == "Lb_Gallery") {   // what the gallery says of what is looked at: beside it, in the corner
            const float s = .55f;
            return {true, std::min(WideWidth(), 240.f * 2.4f) / 2 - 160.f * s - 6.f, 120.f - 120.f * s - 6.f, s, 1.f, false};
        }
        const bool listed = std::any_of(std::begin(Parts), std::end(Parts), [&](const Part& p) { return p.layout == name; });
        if (!listed && Paired(view)) return {true, 0.f, 64.f, .46f, 1.f, false};
        if (name == "Lb_Labo_B" && PartnerPanel(view)) return {true, 0.f, 120.f - 8.f - PartnerButtonHalf + PartnerButtonY, 1.f, 1.f, false};
        return {true, 0.f, 0.f, 1.f, 1.f, false};
    }
    if (st.open) return {true, 0.f, (1.f - st.opened) * 60.f, big, st.opened, false};
    const int corner = P::map_place.load(std::memory_order_relaxed);
    if (name != "Cm_GBHMap_B" || corner == P::MapOff || st.message || st.hud_shown < .02f || !P::show_hud.load(std::memory_order_relaxed)) return {false, 0, 0, 1, 1, false};
    const float size = MapScale * P::map_size.load(std::memory_order_relaxed), margin = 8.f;
    const float wide = P::hud_within_16_9.load(std::memory_order_relaxed) ? std::min(WideWidth(), 240.f * P::WideAspect) : WideWidth();
    const float x = (wide / 2 - margin - MapW * size / 2) * (corner == P::MapTopRight ? 1.f : -1.f);
    const float y = (120.f - margin - MapH * size / 2) * (corner == P::MapBottomLeft ? 1.f : -1.f);
    return {true, x - MapX * size, y - MapY * size, size, P::map_opacity.load(std::memory_order_relaxed) * st.hud_shown, true};
}

/* The map's own panel where the view shows it, for the black line around it (overlay.cpp): the floor's green under the map (157
   or 187 wide: the floor's), as far as the part it is clipped to; dst in the view's pixels (240 high) from its middle, y down
   (2026-12-23, the user: "can you had a black line border around it so it's not just sitting in space?") */
// (the picture under a pane, a few deep, as high as it: its top left in the pane's place, y up)
bool Green(uint32_t pane, float high, float ox, float oy, int depth, float out[4]) {
    const uint32_t n = std::min<uint32_t>(rd32(pane + Children), 40), list = rd32(pane + ChildList);
    for (uint32_t i = 0; i < n && Mapped(list); i++) {
        const uint32_t q = rd32(list + 4 * i);
        if (!Mapped(q)) continue;
        const float x = ox + Rf(q + X), y = oy + Rf(q + Y), w = Rf(q + Width), h = Rf(q + Height);
        if (rd32(q) == PictureMethods && std::fabs(h - high) < 8.f) {   // (its anchor: 0 its left, top; 1 its middle; 2 its right, bottom)
            out[0] = x - w * g_mem[q + AnchorX] / 2.f; out[1] = y + h * g_mem[q + AnchorY] / 2.f; out[2] = w; out[3] = h;
            return true;
        }
        if (depth > 0 && Green(q, high, x, y, depth - 1, out)) return true;
    }
    return false;
}
void MapPanel(uint32_t view, const PlaceOf& at) {
    /* (none over the pause menu: the game draws the map under it, its line was drawn over it; 2026-12-24, the user: "the
       black bar you created shows up on this screen and shouldnt") */
    if (st.pause) return;
    const uint32_t clip = Find(view, "N_MapScissoring_00");
    if (!clip) return;
    float l = -Rf(clip + Width) / 2.f, r = -l, t = Rf(clip + Height) / 2.f, b = -t;   // (y up, around its place)
    if (float g[4]; Green(clip, t - b, 0.f, 0.f, 2, g)) { l = std::max(l, g[0]); r = std::min(r, g[0] + g[2]); t = std::min(t, g[1]); b = std::max(b, g[1] - g[3]); }
    if (r <= l || t <= b) return;
    float ox = 0.f, oy = 0.f;
    for (uint32_t q = clip; Mapped(q) && q != view + Root; q = rd32(q + Parent)) { ox += Rf(q + X); oy += Rf(q + Y); }
    map_now = {at.x + (ox + l) * at.scale, at.y - (oy + t) * at.scale, (r - l) * at.scale, (t - b) * at.scale, at.alpha};
}

/* An achievement's banner (Cm_SystemHUD's P_Achievement_00: a green bar, I_ItemBG_00, its left end at the 3DS screen's,
   sliding in from there, with its check and its name), from the view's left edge (or the middle 16:9's, as the HUD's
   corners), and a rectangle: the bar's texture (I_CoinBG_00, the money's box's too) ends slanted at its top right. The bar
   is drawn a little longer and clipped square at its end, by its parent made a clip rectangle that far (a clip is in the
   screen's pixels: the root's squeeze k across), the parent moved left and the bar right by as much to put its middle
   there (2026-12-24, the user: "have the achievement boxes from the game appear from the end of the screen for wide and
   ultrawide. also have it just be a rectangle"). (PWR_LM_BANNER_AS_GAME=1: as the game has it) */
constexpr float BannerLonger = 1.03f;   // (the bar's uniform part then reaches past its end as the game draws it)
constexpr float BannerEnd = .955f;      // (that end, of the bar's own width: its last 10 of 228 are clear)
void AchievementBanner(uint32_t view, float k) {
    static const bool as_game = [] { const char* e = std::getenv("PWR_LM_BANNER_AS_GAME"); return e && *e == '1'; }();
    if (as_game) return;
    const uint32_t p = Find(view, "P_Achievement_00");
    int left = 20;
    const uint32_t bar = p ? Find(p, Hash("I_ItemBG_00"), left) : 0;
    if (!bar || rd32(bar + Parent) != p || g_mem[bar + AnchorX] != 0 || g_mem[p + AnchorX] != 1 || k <= 0.f) return;
    const float edge_w = P::hud_within_16_9.load(std::memory_order_relaxed) ? std::min(WideWidth(), 240.f * P::WideAspect) : WideWidth();
    const float out = std::max(0.f, (edge_w - 400.f) / 2.f);
    const float ps = std::fabs(Rf(p + ScaleX)), bs = std::fabs(Rf(bar + ScaleX));
    if (ps < 1e-3f) return;
    const float px = Rf(p + X) - out, bx = Rf(bar + X), w = Rf(bar + Width);
    const float end = 200.f + k * (px + ps * (bx + bs * w * BannerEnd));   // (the bar's end in the screen's pixels)
    const float l = -400.f, mid = (l + end) / 2.f;                         // (the clip from far past the left edge)
    const float d = (200.f + k * px - mid) / k;                            // (the root's units)
    Set(bar + Width, w * BannerLonger);
    Set(p + X, px - d);
    Set(bar + X, bx + d / ps);
    Keep(p + Flags); wr16(p + Flags, rd16(p + Flags) | FlagClip);
    Set(p + Width, end - l);
    Set(p + Height, std::max(Rf(p + Height), 120.f));
    Dirty(p); Dirty(bar);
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
        Scale(p, size, size);
    };
    corner("N_HUD_02", 1, -1);        // Luigi's health
    corner("N_HUD_03", 1, -1);        // the element in the Poltergust
    corner("N_GetItem_00", 1, 1);     // the money found: below the map where that has the corner
    if (const uint32_t p = Find(view, "N_GetItem_00"); p && st.gbh && P::map_place.load(std::memory_order_relaxed) == P::MapTopRight)
        Set(p + Y, Rf(p + Y) - MapH * MapScale * P::map_size.load(std::memory_order_relaxed) - 4.f);
    corner("N_FloorOut_00", -1, 1);   // the floor's and the room's name
    corner("N_LocationOut_00", -1, 1);
    corner("P_TeresaRadar_00", -1, -1);
}

// Panes as wide as the 3DS's screen (fades, backgrounds), as wide as the view (by: across) and as high, where the layout is smaller
// and moved (high: down; up: its middle, in the pane's pixels)
constexpr uint32_t Smoke = Hash("N_Smog_00");   // (a menu's: at the screen's edges)
void FullWidth(uint32_t pane, float by, float high, float up, float screen, int& left) {
    if (!Mapped(pane) || left-- <= 0) return;
    const float w = Rf(pane + Width) * std::fabs(Rf(pane + ScaleX)), h = Rf(pane + Height) * std::fabs(Rf(pane + ScaleY));
    // (one picture, or half of one drawn twice, from the middle)
    const bool whole = rd32(pane) == PictureMethods && ((w >= screen - 8.f && h >= 120.f) || (w >= screen / 2 && h >= 236.f && g_mem[pane + AnchorX] != 0));
    if (whole || rd32(pane + NameHash) == Smoke) {
        Set(pane + ScaleX, Rf(pane + ScaleX) * by);
        if (high != 1.f) { Set(pane + ScaleY, Rf(pane + ScaleY) * high); Set(pane + Y, Rf(pane + Y) - up); }
        Dirty(pane);
        return;
    }
    const uint32_t n = std::min<uint32_t>(rd32(pane + Children), 400), p = rd32(pane + ChildList);
    if (n && !Mapped(p)) return;
    for (uint32_t i = 0; i < n; i++) FullWidth(rd32(p + 4 * i), by, high, up, screen, left);
}

/* The wipe into an area's results: a circle (I_Wipe_00, black outside it) closing on a point left of the middle, and four black
   panels closing in faster as a box, made for the 3DS's screen. On a wide view the panels at the sides jumped in at the 3DS's edges
   (2026-12-23, the user: "those black bars make the transition no longer appear smooth. i think that was helpful for the 3ds. it
   appears jarring here"): here the circle alone. The panels only cover what lies outside the circle's square; the circle starts
   past the view's corners and shrinks faster at first, to meet the game's at half its first size and at its speed. The black that
   covers it all at the end is as wide as the view; FullWidth is not used (it widened and moved the circle while large, not the
   panels). by: the root's squeeze across (its children's units then the view's, times scale) */
void PlaceRect(uint32_t p, float l, float r, float b, float t) {   // (y up; its anchor: 0 its left, top; 1 its middle; 2 its right, bottom)
    Set(p + Width, r - l); Set(p + Height, t - b);
    Set(p + X, l + (r - l) * g_mem[p + AnchorX] / 2.f); Set(p + Y, t - (t - b) * g_mem[p + AnchorY] / 2.f);
    Dirty(p);
}
void Wipe(uint32_t view, float by, float scale) {
    if (const uint32_t p = Find(view, "I_MatWhite_00")) { Set(p + ScaleX, Rf(p + ScaleX) / by); Dirty(p); }
    const uint32_t iris = Find(view, "I_Wipe_00");
    if (!iris) return;
    constexpr float Start = 4.f, Meet = 2.f;   // (the game's circle: 4 at first, .267 less each 30th of a second)
    const float ix = Rf(iris + X), iy = Rf(iris + Y), game = std::fabs(Rf(iris + ScaleX));
    const float radius = Rf(iris + Width) / 2.f;   // (the circle touches its square's sides)
    const float reach = std::hypot(WideWidth() / 2.f / scale + std::fabs(ix), 120.f / scale + std::fabs(iy)) * 1.04f / std::max(radius, 1.f);
    if (game > Meet && reach > Start) {
        const float u = std::min(1.f, (game - Meet) / (Start - Meet)), by_more = (game + (reach - Start) * u * u) / game;
        Set(iris + ScaleX, Rf(iris + ScaleX) * by_more); Set(iris + ScaleY, Rf(iris + ScaleY) * by_more); Dirty(iris);
    }
    const float hw = Rf(iris + Width) * std::fabs(Rf(iris + ScaleX)) / 2.f, hh = Rf(iris + Height) * std::fabs(Rf(iris + ScaleY)) / 2.f;
    const float l = ix - hw, r = ix + hw, b = iy - hh, t = iy + hh, far = 4000.f, in = .5f;   // (its square; the panels a little over it)
    if (const uint32_t p = Find(view, "I_MatWhite_02")) PlaceRect(p, -far, l + in, -far, far);   // left
    if (const uint32_t p = Find(view, "I_MatWhite_01")) PlaceRect(p, r - in, far, -far, far);    // right
    if (const uint32_t p = Find(view, "I_MatWhite_03")) PlaceRect(p, l, r, t - in, far);         // above
    if (const uint32_t p = Find(view, "I_MatWhite_04")) PlaceRect(p, l, r, -far, b + in);        // below
    static const bool trace = std::getenv("PWR_LM_WIPE_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "wipe: the game's circle %g at %g %g -> %g, its alpha %d\n", game, ix, iy, Rf(iris + ScaleX), g_mem[iris + Alpha]);
}

// ---- the movement style's choice (a new file's training) on a wide view: side by side ----
// The 3DS shows the choice on the top screen (E. Gadd's bubble, the two styles, "This can be changed in Options.") and what
// the chosen one does on the touch screen. Stacked in one view, both stayed small on a wide one; there, the choice on the
// left half and what it does on the right, each as large as its half allows, and "B Back" and "A Confirm" under them
// without their wooden plates (2026-12-21, the user's luigi2.png: "move the pieces like i said and thus can make them
// appear larger ... remove those wood colored backgrounds"). 16:9 too (the user, on a 16:9 TV: "you didn't move the
// objects here the way i described"), and the light's choice after it; narrower views (16:10, 4:3) keep the stack.
// E. Gadd's banner stays at the top in the middle, and "B Back" and "A Confirm" a little above the bottom and larger
// (the user: "keep the ... banner in the top center of the screen. and move up the Back and Confirm maybe 5-10% up from the
// bottom and make them larger. we have the room"). (PWR_LM_MOVE_STACKED=1: always stacked, as before)
// The note's box narrowed to the styles' width (its text as it is), and the width shared: the styles and what the chosen one
// does at one scale where the width decides (16:9), the gaps even (the user: "make the text blocks on the right also
// larger. we have the room")
constexpr float MoveW = 310.f, MoveH = 187.f, MoveMid = -27.5f;  // the styles and the note under them (the top screen's
                                                                 // pixels: the note's box narrowed to 310; middle, y up)
constexpr float MoveNoteW = 310.f;                                // W_AnnotationBase_00 (380 as the game has it)
constexpr float MoveBannerH = 58.f;                               // E. Gadd's banner, as tall as it shows (its pixels)
constexpr float MoveDescW = 300.f, MoveDescH = 194.f;           // the touch screen's P_Description_00
constexpr float MoveButtonsY = -93.f, MoveButtonsScale = .85f, MoveButtonsX = 51.5f * MoveButtonsScale / .62f;   // the
                                                                 // buttons (the stack's: -111, .62, 51.5)
constexpr float MoveMargin = 12.f;                               // from the edges
float MoveBannerY(float s) { return 120.f - 6.f - MoveBannerH * s / 2.f; }   // its middle, y up from the view's
float MoveTop(float s) { return MoveBannerY(s) - MoveBannerH * s / 2.f - 4.f; }   // the room between the banner and the
float MoveBottom() { return MoveButtonsY + 39.f * MoveButtonsScale / 2.f + 4.f; } // buttons
float MoveMidY(float s) { return (MoveTop(s) + MoveBottom()) / 2.f; }
float MoveScale() {   // the choice's scale side by side, 0: stacked
    static const bool stacked = [] { const char* e = std::getenv("PWR_LM_MOVE_STACKED"); return e && *e == '1'; }();
    if (stacked) return 0.f;
    if (lm_view_aspect() < 1.76f) return 0.f;   // (16:10, 4:3: stacked, larger there)
    const float by_height = (MoveTop(0.f) - MoveBottom()) / (MoveH + MoveBannerH);   // (the room's height with the banner's)
    return std::min({(WideWidth() - 3.f * MoveMargin) / (MoveW + MoveDescW), by_height, .85f});
}
constexpr float MoveDescTextH = 130.f;                          // its text's (T_Description_00): three lines at most
float MoveDescScale(float s) {   // what the chosen one does: the width the choice leaves; its box shorter where the room's
                                 // height decides (21:9), down to its text's
    return std::min({(WideWidth() - 3.f * MoveMargin - MoveW * s) / MoveDescW, (MoveTop(s) - MoveBottom()) / MoveDescTextH, 1.f});
}
float MoveDescBoxH(float s) { return std::min(MoveDescH, (MoveTop(s) - MoveBottom()) / MoveDescScale(s)); }   // (its pixels)
float MoveGap(float s) { return (WideWidth() - MoveW * s - MoveDescW * MoveDescScale(s)) / 3.f; }   // the three gaps, even
float MoveLeft() { const float s = MoveScale(); return -WideWidth() / 2.f + MoveGap(s) + MoveW * s / 2.f; }       // the choice's middle
float MoveRight() { const float s = MoveScale(); return WideWidth() / 2.f - MoveGap(s) - MoveDescW * MoveDescScale(s) / 2.f; }   // what it does

// ---- the pause menu on a wide view: side by side too ----
// As the movement style's choice (2026-12-22, the user: "its the pause menu. please redo this in the same way we did the
// menu where you select the movement style ... you have helper text on the pause menu"): the top screen's part (the photos
// and the menu, or the options' page over them) on the left, what the chosen entry does (the touch screen's box, with the
// options' picture in it) on the right, at one scale where the width decides, "B Return to Game" and "A Confirm" under them
// without their wooden plates, higher and larger. No banner: the room goes up to the view's top. (PWR_LM_PAUSE_STACKED=1:
// stacked, as before)
constexpr float PauseW = 300.f, PauseTop = 120.f, PauseBottom = -96.f;   // the top screen's part (its pixels, y up): the
                                // photos to the screen's top, down to the options' page's box (235 high at -2, its frame
                                // 24 clear a side); the menu's own box (126 at -40) is inside that
constexpr float PauseRoomTop = 120.f - 6.f;
float PauseBlockBottom() { return std::min(PauseBottom, st.pause_bottom); }   // (a box with more entries: lower)
float PauseMidY() { return (PauseRoomTop + MoveBottom()) / 2.f; }
float PauseScale() {   // the top part's scale side by side, 0: stacked
    static const bool stacked = [] { const char* e = std::getenv("PWR_LM_PAUSE_STACKED"); return e && *e == '1'; }();
    /* 16:10 too (2026-12-22, the user, in a window of about 1.53:1, its view 16:10: "fix the pause screen to be like we've
       done the others"): there both parts come out larger side by side (.58) than stacked (.56 and .45). 4:3: stacked */
    if (stacked || lm_view_aspect() < 1.55f) return 0.f;
    return std::min({(WideWidth() - 3.f * MoveMargin) / (PauseW + MoveDescW), (PauseRoomTop - MoveBottom()) / (PauseTop - PauseBlockBottom()), .85f});
}
float PauseDescScale(float s) {   // the box: the width the top part leaves, as tall as the room (its picture fills it)
    return std::min({(WideWidth() - 3.f * MoveMargin - PauseW * s) / MoveDescW, (PauseRoomTop - MoveBottom()) / MoveDescH, 1.f});
}
float PauseGap(float s) { return (WideWidth() - PauseW * s - MoveDescW * PauseDescScale(s)) / 3.f; }
float PauseLeft() { const float s = PauseScale(); return -WideWidth() / 2.f + PauseGap(s) + PauseW * s / 2.f; }
float PauseRight() { const float s = PauseScale(); return WideWidth() / 2.f - PauseGap(s) - MoveDescW * PauseDescScale(s) / 2.f; }

// ---- the save screen on a wide view: side by side too ----
// As the pause menu (2026-12-22, the user: "change this configuration to be like our others"): the top screen's part (the
// photo and "Save" / "Never mind", or "Saving..." and its spinner) on the left, the file's data (the touch screen's) on the
// right, at one scale where the width decides, "B Back" and "A Confirm" under them higher and larger (their plates: Parts).
// From a 1.55:1 view as the pause menu (a narrower window keeps a 5:3 view, so stacked only with the 4:3 option) (2026-12-25,
// the user's window at a 1.70:1 view: "this save is vertical and not like the horizontal it should be"; it was stacked below
// 1.76). (PWR_LM_SAVE_STACKED=1: stacked, as before)
constexpr float SaveW = 286.f, SaveTop = 104.f, SaveBottom = -87.f;   // the top screen's part as it shows (its pixels, y
                                // up): the photo's top to the menu's box (334 by 126, its frame 24 clear a side; "Saving..."'s
                                // spinner, in the menu's place, goes 9 lower)
constexpr float FileW = 284.f, FileTop = 118.f, FileBottom = -80.f;   // the file's data (N_Info_03's pixels): "File 1" to
                                                                      // its box's foot
float SaveScale() {   // the top part's scale side by side, 0: stacked
    static const bool stacked = [] { const char* e = std::getenv("PWR_LM_SAVE_STACKED"); return e && *e == '1'; }();
    if (stacked || lm_view_aspect() < 1.55f) return 0.f;
    return std::min({(WideWidth() - 3.f * MoveMargin) / (SaveW + FileW), (PauseRoomTop - MoveBottom()) / (SaveTop - SaveBottom), .85f});
}
float FileScale(float s) {   // the file's data: the width the top part leaves, as tall as the room allows
    return std::min({(WideWidth() - 3.f * MoveMargin - SaveW * s) / FileW, (PauseRoomTop - MoveBottom()) / (FileTop - FileBottom), 1.f});
}
float SaveGap(float s) { return (WideWidth() - SaveW * s - FileW * FileScale(s)) / 3.f; }
float SaveLeft() { const float s = SaveScale(); return -WideWidth() / 2.f + SaveGap(s) + SaveW * s / 2.f; }
float SaveRight() { const float s = SaveScale(); return WideWidth() / 2.f - SaveGap(s) - FileW * FileScale(s) / 2.f; }

// ---- the file select's Options on a wide view: side by side too ----
// As the pause menu's options (2026-12-26, the user at the file select's Options: "the bottom screen parts need to be move to
// the right side of the screen like we've done for all menus like this"): E. Gadd's photo and the options' box on the left,
// what the chosen option does (the touch screen's box, its picture in it) on the right, at one scale where the width decides,
// E. Gadd's banner at the top in the middle (as the movement style's), "B Back" and "A Confirm" higher and larger.
// (PWR_LM_OPTIONS_STACKED=1: stacked, as before)
constexpr float OptW = 394.f, OptH = 192.f;   // the photo's frame and the options' box (the top screen's pixels: -201 to 193
constexpr float OptMidX = -4.f, OptMidY = -27.f;   // across, -123 to 69 up, as the game has them; their middle)
float OptionScale() {   // the left part's scale side by side, 0: stacked
    static const bool stacked = [] { const char* e = std::getenv("PWR_LM_OPTIONS_STACKED"); return e && *e == '1'; }();
    if (stacked || lm_view_aspect() < 1.55f) return 0.f;
    const float by_height = (MoveTop(0.f) - MoveBottom()) / (OptH + MoveBannerH);   // (the room's height with the banner's)
    return std::min({(WideWidth() - 3.f * MoveMargin) / (OptW + MoveDescW), by_height, .85f});
}
float OptionDescScale(float s) {   // the description: the width the left part leaves, as tall as the room allows
    return std::min({(WideWidth() - 3.f * MoveMargin - OptW * s) / MoveDescW, (MoveTop(s) - MoveBottom()) / MoveDescH, 1.f});
}
float OptionGap(float s) { return (WideWidth() - OptW * s - MoveDescW * OptionDescScale(s)) / 3.f; }
float OptionLeft() { const float s = OptionScale(); return -WideWidth() / 2.f + OptionGap(s) + OptW * s / 2.f; }
float OptionRight() { const float s = OptionScale(); return WideWidth() / 2.f - OptionGap(s) - MoveDescW * OptionDescScale(s) / 2.f; }
bool OptionSide() { return st.files && st.option && !st.bright && OptionScale() > 0.f; }

// The touch screen's description box to (x, y) in the view at scale d, and the options' picture and text in it with it.
// The buttons higher and larger, as the movement style's.
void SideBySideLower(uint32_t view, float x, float y, float d, float box_h) {
    const uint32_t p = Find(view, "P_Description_00");
    if (!p) return;
    const float px = Rf(p + X), py = Rf(p + Y), was = Rf(p + ScaleX);
    if (was <= 0.f) return;
    if (const uint32_t t = Find(view, "N_Traning_00")) {   // (where Parts put it beside the box, by as much)
        Set(t + X, x + (Rf(t + X) - px) * d / was);
        Set(t + Y, y + (Rf(t + Y) - py) * d / was);
        Scale(t, d / was, d / was);
    }
    Set(p + X, x);
    Set(p + Y, y);
    Scale(p, d / was, d / was);
    if (box_h < MoveDescH - .5f) if (const uint32_t w = Find(view, "W_Description_00")) Set(w + Height, Rf(w + Height) * box_h / MoveDescH);
    for (const char* b : {"P_ButtonReturn_00", "P_ButtonDecade_00"})   // higher, larger (after Parts' place and .62)
        if (const uint32_t q = Find(view, b)) {
            Set(q + X, b[8] == 'R' ? -MoveButtonsX : MoveButtonsX);
            Set(q + Y, MoveButtonsY);
            Scale(q, MoveButtonsScale / .62f, MoveButtonsScale / .62f);
        }
}

// A touch screen's "B ..." and "A Confirm" (N_ButtonOp_00, after Parts' place and size) as large as the pause menu's, their
// middle at y (the view's pixels, up from its middle): by default where the pause menu's are, higher than the stack's
void ButtonsUp(uint32_t view, float y = MoveButtonsY) {
    const uint32_t b = Find(view, "N_ButtonOp_00"), q = Find(view, "P_ButtonReturn_00");
    if (!b || !q || Rf(b + ScaleX) <= 0.f) return;
    const float was = Rf(b + ScaleX);
    Set(b + Y, y - Rf(q + Y) * MoveButtonsScale);
    Scale(b, MoveButtonsScale / was, MoveButtonsScale / was);
}

void Arrange(uint32_t view, std::string_view name) {
    for (const Part& part : Parts) {
        if (part.layout != name || (part.when == Bright && !st.bright) || (part.when == NotBright && st.bright)) continue;
        int left = 2000;
        const uint32_t p = Find(part.under.empty() ? view + Root : Find(view, part.under), Hash(part.pane), left);
        if (!p) continue;
        if (part.scale == 0.f) { Hide(p); continue; }
        Set(p + X, Rf(p + X) + part.x); Set(p + Y, Rf(p + Y) + part.y);
        Scale(p, part.scale, part.scale);
    }
    if (name == "Tr_Traning_T" && st.move_style) {   // (its root scaled by MoveScale: ViewHook)
        if (const float s = MoveScale(); s > 0.f) {
            if (const uint32_t p = Find(view, "N_Info_00")) {   // the styles and the note: the left part
                Set(p + X, Rf(p + X) + MoveLeft() / s);
                Set(p + Y, Rf(p + Y) + MoveMidY(s) / s - MoveMid);
            }
            if (const uint32_t p = Find(view, "W_AnnotationBase_00")) Set(p + Width, MoveNoteW);   // (narrower, its text as it is)
            if (const uint32_t p = Find(view, "P_MessegeNotes_00")) Set(p + Y, MoveBannerY(s) / s);   // the banner: top, middle
        }
    }
    if (name == "Cm_Pose_T" && st.pause && !st.bright) {   // (its root scaled by PauseScale: ViewHook)
        if (const float s = PauseScale(); s > 0.f)
            for (const char* n : {"N_Photo_00", "N_PoseMenu_00"})   // the photos and the menu: the left part
                if (const uint32_t p = Find(view, n)) {
                    Set(p + X, Rf(p + X) + PauseLeft() / s);
                    Set(p + Y, Rf(p + Y) + PauseMidY() / s - (PauseTop + PauseBlockBottom()) / 2.f);
                }
    }
    if (name == "Cm_Save_T" && st.save) {   // (its root scaled by SaveScale: ViewHook)
        if (const float s = SaveScale(); s > 0.f)
            for (const char* n : {"I_Photo_00", "N_Info_00", "N_SaveMenu_00", "P_Slover_00", "P_Feed_00"})   // the left part
                if (const uint32_t p = Find(view, n)) {
                    Set(p + X, Rf(p + X) + SaveLeft() / s);
                    Set(p + Y, Rf(p + Y) + PauseMidY() / s - (SaveTop + SaveBottom) / 2.f);
                }
    }
    if (name == "Tl_Option_T" && OptionSide()) {   // (its root scaled by OptionScale: ViewHook)
        const float s = OptionScale();
        if (const uint32_t p = Find(view, "N_Option_00")) {   // the photo and the options' box: the left part
            Set(p + X, Rf(p + X) + OptionLeft() / s - OptMidX);
            Set(p + Y, Rf(p + Y) + MoveMidY(s) / s - OptMidY);
            if (const uint32_t b = Find(view, "P_MessegeNotes_00")) {   // E. Gadd's banner (under it): top, middle
                Set(b + X, -Rf(p + X));
                Set(b + Y, MoveBannerY(s) / s - Rf(p + Y));
            }
        }
    }
    if (name == "Cm_FileSelect_B" && OptionSide()) {   // what the option does: the right part (after Parts)
        const float s = OptionScale(), d = OptionDescScale(s);
        const uint32_t p = Find(view, "N_Description_00"), w = Find(view, "W_Description_00");
        if (p && w && Rf(p + ScaleX) > 0.f) {   // (its box's middle there: the box is a child, away from its pane's own)
            const float was = Rf(p + ScaleX);
            Set(p + X, OptionRight() - Rf(w + X) * d);
            Set(p + Y, MoveMidY(s) - Rf(w + Y) * d);
            Scale(p, d / was, d / was);
        }
        ButtonsUp(view);
    }
    if (name == "Cm_FileSelect_B" && st.save && !st.bright) {   // (after Parts: the stack's place and size)
        if (const float s = SaveScale(); s > 0.f) {
            const float d = FileScale(s);
            if (const uint32_t p = Find(view, "N_Info_03"); p && Rf(p + ScaleX) > 0.f) {   // the file's data: the right part
                const float was = Rf(p + ScaleX);
                Set(p + X, SaveRight());
                Set(p + Y, PauseMidY() - (FileTop + FileBottom) / 2.f * d);
                Scale(p, d / was, d / was);
            }
            ButtonsUp(view);
        }
    }
    const bool pause = st.pause && !st.bright;
    if (name == "Cm_Pose_B" && (st.move_style || pause)) {
        // (the buttons' wooden plates, as the file select's)
        for (const char* b : {"P_ButtonReturn_00", "P_ButtonDecade_00"})
            if (const uint32_t under = Find(view, b))
                for (const char* n : {"W_Button_00", "W_OperationButton_01__00", "W_OperationButton_01__02"}) { int left = 200; Hide(Find(under, Hash(n), left)); }
        if (pause) {
            if (const float s = PauseScale(); s > 0.f) SideBySideLower(view, PauseRight(), PauseMidY(), PauseDescScale(s), MoveDescH);
        } else if (const float s = MoveScale(); s > 0.f)   // to the right part, as tall as the room
            SideBySideLower(view, MoveRight(), MoveMidY(s), MoveDescScale(s), MoveDescBoxH(s));
    }
    if (name == "Lb_GalleryPicture_B" && PictureSide()) {   // (the root at PictureScale, in the middle of its part: Place)
        const float s = PictureScale();
        if (const uint32_t p = Find(view, "P_LaboBG_00")) Scale(p, PictureSideW() / s / 320.f, 240.f / s / 240.f);   // its part, top to bottom
        Hide(Find(view, "P_LaboAdd_00"));   // (its glows, the touch screen's size)
    }
    if (name == "Lb_Labo_B" && PartnerPanel(view)) Hide(Find(view, "W_Com2P_00"));   // (co-op's partner: Place)
    if (name == "Lb_Labo_B") {   // the lab's menu
        /* Only while the lab's menu takes a choice (its "A Confirm" up: flag 0x10 on, as the game shows it): before its list
           comes, and in the lab's scenes (Lb_Event_B, E. Gadd talking), the touch screen kept its empty parchment, and it
           stood over the scene beside Luigi (2026-12-21, the user: "the bottom screen is on screen in this scene and that
           doesn't make sense"). (PWR_LM_LAB_PANEL_ALWAYS=1: always, as before) */
        static const bool always = [] { const char* e = std::getenv("PWR_LM_LAB_PANEL_ALWAYS"); return e && *e == '1'; }();
        const uint32_t ok = Find(view, "P_ButtonDecade_00");
        const bool choosing = always || (ok && (rd16(ok + Flags) & 0x10));
        /* its button bar too: in the lab's scenes the game leaves its two wooden plates up, empty, and they stood over the
           bottom of the scene (2026-12-21, the user: "why are there bars on the bottom of the screen") */
        if (!choosing) Hide(Find(view, "N_ButtonOp_00"));
        /* (at the stack's place they ran past the view's foot) below the list's green box (Cm_Message's W_Mes_00: down to
           -100 with its six entries), above the view's foot (-120): they are 11 tall (2026-12-22, the user: "move the title
           screen and confirm buttons down so theyre below the green box"; at the pause menu's -93 they stood over its foot) */
        else ButtonsUp(view, -110.f);
        /* What the chosen entry does and the file's data (the touch screen's box) not shown: they stood beside the list
           (2026-12-22, the user: "you can remove the lower screen box on the right"). (PWR_LM_LAB_BOX=1: beside the list,
           as large as the room there, as before) */
        static const bool box = [] { const char* e = std::getenv("PWR_LM_LAB_BOX"); return e && *e == '1'; }();
        const float room = WideWidth() / 2 - 112.f, size = std::min(.6f, room / 292.f);
        for (const char* n : {"P_Description_00", "N_Data_00"}) {
            const uint32_t p = Find(view, n);
            if (!p) continue;
            if (size < .3f || !choosing || !box) { Hide(p); continue; }
            Set(p + X, Rf(p + X) + 112.f + room / 2); Set(p + Y, Rf(p + Y) * size - 30.f);
            Scale(p, size, size);
        }
    }
}

// The Game Boy Horror held up to look around (the search, Cm_Search_T): its layout darkens the room beside it with two strips,
// I_BlackMask_01 from the 3DS screen's left edge (38 wide) and I_BlackMask_02 under it to the right edge (34 wide). On a wider
// view the room past the 3DS screen's edges stayed bright (2026-12-22, the user: "the darkened outer bars only fit the 3ds
// scale. reset it for 16:9, 16:10 and ultra wide"): both run on to the view's edges. (Their middles are their places, a
// pane's place is from its parent's. After FullWidth: past 3:1 the left one, 200 wide, was taken for a background and
// widened again, and the right one went off the view.)
void SearchMask(uint32_t view) {
    const float more = WideWidth() / 2.f - 200.f + 4.f;
    const uint32_t l = Find(view, "I_BlackMask_01"), r = Find(view, "I_BlackMask_02");
    if (more <= 0.f || !l || !r || rd32(r + Parent) != l || g_mem[l + AnchorX] != 1 || g_mem[r + AnchorX] != 1) return;
    Set(l + Width, Rf(l + Width) + more); Set(l + X, Rf(l + X) - more / 2.f);
    Set(r + Width, Rf(r + Width) + more); Set(r + X, Rf(r + X) + more);
}

// A clip rectangle is the pane's own size in the screen's pixels, whatever the panes above scale it by
void Clips(uint32_t pane, float sx, float sy, int& left) {
    if (!Mapped(pane) || left-- <= 0) return;
    if (rd16(pane + Flags) & FlagClip) { Set(pane + Width, Rf(pane + Width) * sx); Set(pane + Height, Rf(pane + Height) * sy); }
    const uint32_t n = std::min<uint32_t>(rd32(pane + Children), 400), p = rd32(pane + ChildList);
    if (n && !Mapped(p)) return;
    for (uint32_t i = 0; i < n; i++) Clips(rd32(p + 4 * i), sx, sy, left);
}

// ---- what can be touched on the panels shown: the controller's cursor goes over them ----
struct Target { float x, y, w, h; uint32_t pane, name; };   // on the touch screen
std::vector<Target> targets_now;
std::mutex targets_lock;
std::vector<Target> targets;      // the last frame's (targets_lock)
std::atomic<uint32_t> focus{0};   // the pane the cursor is on
void Touchable(uint32_t pane, const PlaceOf& at, float k, int& left) {
    if (!Mapped(pane) || left-- <= 0 || g_mem[pane + WorldAlpha] == 0) return;
    if (rd16(pane + Flags) & FlagTouch) {
        const float w = Rf(pane + Width) * std::fabs(Rf(pane + ScaleX)), h = Rf(pane + Height) * std::fabs(Rf(pane + ScaleY));
        const float ax = Rf(Anchors + 4u * std::min<uint32_t>(g_mem[pane + AnchorX], 2)), ay = Rf(Anchors + 12u + 4u * std::min<uint32_t>(g_mem[pane + AnchorY], 2));
        targets_now.push_back({160.f + (Rf(pane + WorldX) - 200.f - at.x * k) / (at.scale * k) + w * ax, 120.f + (Rf(pane + WorldY) - 120.f - at.y) / at.scale - h * ay, w, h, pane, rd32(pane + NameHash)});
    }
    const uint32_t n = std::min<uint32_t>(rd32(pane + Children), 400), p = rd32(pane + ChildList);
    if (n && !Mapped(p)) return;
    for (uint32_t i = 0; i < n; i++) Touchable(rd32(p + 4 * i), at, k, left);
}

/* The block of the game's heap that holds an address (its header; 0: none found). A block in use has 'UD' at its head, its
   size, and the blocks before and after it in the heap's list, which name it back: a header left behind in freed memory is
   named by none */
struct Block { uint32_t head = 0, size = 0; };
bool InUse(const Block& b) {
    if (!b.head || !Mapped(b.head) || rd16(b.head) != 0x5544 || rd32(b.head + 4) != b.size) return false;
    const uint32_t before = rd32(b.head + 8), after = rd32(b.head + 12);
    if (!before && !after) return false;
    return (!before || (Mapped(before) && rd32(before + 12) == b.head)) && (!after || (Mapped(after) && rd32(after + 8) == b.head));
}
Block BlockOf(uint32_t at) {
    constexpr uint32_t Header = 0x10, Far = 0x10000;   // (the furthest seen: 0x6414, the gallery's rematch page)
    for (uint32_t h = (at & ~3u) - Header; h > at - Far && Mapped(h); h -= 4) {
        if (rd16(h) != 0x5544) continue;
        const Block b{h, rd32(h + 4)};
        if (b.size > at - h - Header && InUse(b)) return b;
    }
    return {};
}
struct Moved { uint32_t view; Block block; };
std::vector<Moved> moved;   // the touch screen's views drawn elsewhere this frame, and the memory each is in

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

bool Under(uint32_t root, uint32_t pane) {
    for (int i = 0; i < 40 && Mapped(pane); i++, pane = rd32(pane + Parent)) if (pane == root) return true;
    return false;
}

// Under top only these panes drawn, and the panes they hang from (none of their other parts): the rest hidden, the kept ones
// shown whatever the game's own fades have them at
void Only(uint32_t top, const uint32_t* keep, int n, int& left) {
    const uint32_t count = std::min<uint32_t>(rd32(top + Children), 400), list = rd32(top + ChildList);
    if (count && !Mapped(list)) return;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t q = rd32(list + 4 * i);
        if (!Mapped(q) || left-- <= 0) continue;
        bool kept = false, above = false;
        for (int j = 0; j < n; j++) { if (keep[j] == q) kept = true; else if (keep[j] && Under(q, keep[j])) above = true; }
        if (!kept && !above) { Hide(q); continue; }
        Keep(q + Alpha); g_mem[q + Alpha] = 255;
        if (above) Only(q, keep, n, left);
    }
}
// a pane's place and size in its view's root's pixels (x, y up from its middle), whatever the panes above it are moved and
// scaled by
void PutAt(uint32_t view, uint32_t pane, float x, float y, float size) {
    uint32_t up[40];
    int n = 0;
    for (uint32_t q = rd32(pane + Parent); Mapped(q) && q != view + Root && n < 40; q = rd32(q + Parent)) up[n++] = q;
    float ox = 0.f, oy = 0.f, sx = 1.f, sy = 1.f;
    while (n-- > 0) { ox += Rf(up[n] + X) * sx; oy += Rf(up[n] + Y) * sy; sx *= Rf(up[n] + ScaleX); sy *= Rf(up[n] + ScaleY); }
    const float own_x = Rf(pane + ScaleX), own_y = Rf(pane + ScaleY);
    if (sx <= 0.f || sy <= 0.f || own_x <= 0.f || own_y <= 0.f) return;
    Set(pane + X, (x - ox) / sx); Set(pane + Y, (y - oy) / sy);
    Scale(pane, size / sx / own_x, size / sy / own_y);
}

/* ---- The file select across the view ----
   The three files' pictures larger, at the middles of the view's thirds; under them, across the view, what the touch screen's
   box says of the file the cursor is on: the game's own tabs (or the one mode's name), how far it got, its keys, its money and
   its Boos, each where the game shows it and in its own pictures and lettering, the box's frame not drawn; "B Back" and
   "A Confirm" larger, nearer the middle. L or R (the pad's LB and RB, the triggers too) turns the tabs, as a touch on one
   would (2026-12-26, the user, with a drawing over the file select: "the bottom screen part can be removed ... you should be
   able to greatly increase and spread out the file selects", then "what I had envisioned is all the icons, gold, keys things
   like that are spread across the 4/5th layer thats there between the file selects and the confirm/back. then what I wanted
   was the confirm and back to simply be larger. maybe like 30% larger and more centered. a player can use r1/l1 to cycle
   between the mansion data and hidden mansion data on this screen"). Choosing the mansion to play stays the lab's, as in the
   game: the tabs show a mode's record. (PWR_LM_FILES_AS_GAME=1: as the game's, the box under the pictures) */
constexpr float FilePicY = 28.f;          // the pictures' middle (the view's pixels up from its middle)
constexpr float FilePic = 128.f, FilePicUp = 11.f;   // a picture (I_Data_00): its width and its middle above its pane's, in its layout
constexpr float FileSpread = 118.f;       // the layout's own, from one file's pane to the next
constexpr float FileDataSelectY = -22.f;  // (N_DataSelect_00, the three, in its layout)
constexpr float FileGap = 16.f;           // between two pictures, at the least
constexpr float FileBandY = -64.f;        // the band's middle (between the pictures and the buttons)
constexpr float FileBandSize = .62f;      // its pieces' size (the box's: .45 at the 3DS's size)
constexpr float FileButtonsSize = 1.3f, FileButtonsIn = .55f, FileButtonsUp = 10.f;   // "B Back" and "A Confirm": larger,
    // a little over half a column out, up a little (2026-12-26, the user's luigi6.png: "moved a little more to the center and
    // up more. not as dramatic i made it in the picture"; they were three quarters out, at the stack's height)
constexpr float FileButtonsBack = 8.f, FileButtonsConfirm = 9.7f;   // their middles left of their panes' (in their layout)
/* A file chosen, the game's menu for it (Start Game, Copy Data...: N_MenuSelect_00) comes in beside its picture, which goes left
   of it as the others go (their N_InOut_00 to nothing), and the header (N_Info_00) goes; Copy Data's "Where do you want to copy
   to?" (N_DataCopy_00) puts the three where the game has them for it. As either comes, the pictures go back to the game's
   places and sizes. From Tl_FileSelect_T's draw */
float file_menu = 0.f;     // how far the game's own places have come back (0 to 1)
bool file_copying = false; // Copy Data's "Where do you want to copy to?" up (the cursor on the file to copy to)
int file_chosen = -1;      // the file it is for (-1: not yet known)
bool FilesWanted() {
    static const bool as_game = [] { const char* e = std::getenv("PWR_LM_FILES_AS_GAME"); return e && *e == '1'; }();
    return !as_game && st.files && !st.bright && !st.save;
}
float FileColumn() { return std::min(WideWidth() / 3.f, 200.f); }   // from one file's middle to the next
float FilePicScale() { return std::clamp((FileColumn() - FileGap) / (FilePic * FileDeck), 1.f, 1.25f); }

// Tl_FileSelect_T's pictures (before its root is made FileDeck and moved up FileDeckUp: ViewHook), from where the game has them
// (they move with its own animations still)
void FilePictures(uint32_t view) {
    uint32_t pics[3];
    for (int i = 0; i < 3; i++) {
        const char n[] = {'P', '_', 'D', 'a', 't', 'a', '_', '0', static_cast<char>('0' + i), 0};
        pics[i] = Find(view, n);
    }
    float w = 0.f;   // (the menu, the copy's "Where do you want to copy to?", the header gone: between the two, the game's own)
    for (const char* n : {"N_MenuSelect_00", "N_DataCopy_00"}) if (const uint32_t q = Find(view, n)) w = std::max(w, g_mem[q + Alpha] / 255.f);
    { const uint32_t q = Find(view, "N_DataCopy_00"); file_copying = q && g_mem[q + Alpha] > 0; }
    if (const uint32_t q = Find(view, "N_Info_00")) w = std::max(w, 1.f - g_mem[q + Alpha] / 255.f);
    const float across = 1.f - w;
    if (w <= 0.f) file_chosen = -1;
    else {   // (the one whose N_InOut_00 stays: while all three are still there, the one already known)
        int most = -1, best = -1;
        bool same = true;
        for (int i = 0; i < 3; i++) {
            int left = 40;
            const uint32_t io = pics[i] ? Find(pics[i], Hash("N_InOut_00"), left) : 0;
            const int a = io ? g_mem[io + Alpha] : -1;
            if (most >= 0 && a != most) same = false;
            if (a > most) { most = a; best = i; }
        }
        if (!same) file_chosen = best;
    }
    file_menu = w;
    const float f = 1.f + (FilePicScale() - 1.f) * across, col = FileColumn() / FileDeck;
    if (const uint32_t d = Find(view, "N_DataSelect_00"))
        Set(d + Y, Rf(d + Y) + ((FilePicY - FileDeckUp) / FileDeck - FilePicUp * f - FileDataSelectY) * across);
    for (int i = 0; i < 3; i++)
        if (const uint32_t p = pics[i]) { Set(p + X, Rf(p + X) + static_cast<float>(i - 1) * (col - FileSpread) * across); Scale(p, f, f); }
}

/* The tabs turned by L or R (FileBand): the game's own way, as when one is touched. Its file select's update (0x3768A4, given
   the file select's owner: its view - 0x6310) reads two bytes, owner + 0x8D09 and + 0x8D0A, a touch on the mansion's tab and
   on the hidden mansion's, shows that mode's record of the file the cursor is on (owner + 0x2E72) through 0x2454F4, plays
   the tabs' sound (0x10002E5) and clears them. Only with both modes kept for that file (its records, 16 bytes each from
   owner + 0x8C40, the hidden mansion's 0x30 on: the file at 4, the mode at 5, kept at 0xB), the tabs shown, not while Copy
   Data asks where to (the cursor on the other file then), no box of the game's over them (Delete File's question) and the
   port's menu closed. The tab up is the one whose name is
   full (the other's at half) */
constexpr uint32_t FileOwner = 0x6310, FileRecords = 0x8C40, FileRecord = 0x10, FileHidden = 0x30, FileCursor = 0x2E72, FileTouchTab = 0x8D09;
constexpr uint32_t FileTurn = 1u << 9 | 1u << 8 | 1u << 14 | 1u << 15;   // L, R, ZL, ZR
// (the game takes ZL and ZR there as A, the file's menu's Start Game too: kept from it while the file select is up,
// lm_ui_withhold)
std::atomic<int64_t> files_turn_until{0};   // (TurnClock's)
int64_t TurnClock() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void FileTabs(uint32_t view, uint32_t tabs) {
    constexpr uint32_t Turn = FileTurn;
    files_turn_until.store(TurnClock() + 250);
    static uint32_t was;
    const uint32_t now = input_buttons() & Turn, pressed = now & ~was;
    was = now;
    if (!pressed || file_copying || st.dialog || lm_overlay_visible() || !tabs || g_mem[tabs + WorldAlpha] == 0) return;
    const uint32_t owner = view - FileOwner, records = owner + FileRecords;
    const int f = static_cast<int8_t>(g_mem[owner + FileCursor]);
    if (f < 0 || f > 2) return;
    for (uint32_t m = 0; m < 2; m++) {
        const uint32_t r = records + m * FileHidden + static_cast<uint32_t>(f) * FileRecord;
        if (!Mapped(r) || g_mem[r + 4] != f || g_mem[r + 5] != m) {
            static int told; if (!told++) std::fprintf(stderr, "lm: ui: the file select's records are not where expected (%08x): no tabs by L and R\n", r);
            return;
        }
        if (!g_mem[r + 0xB]) return;
    }
    int up = 0, a[2] = {0, 0};
    for (int m = 0; m < 2; m++) {
        const char n[] = {'P', '_', 'B', 't', 'n', 'M', 'o', 'd', 'e', '_', '0', static_cast<char>('0' + m), 0};
        int left = 40;
        const uint32_t tab = Find(view, n), word = tab ? Find(tab, Hash("T_Mode_00"), left) : 0;
        a[m] = word ? g_mem[word + Alpha] : 0;
    }
    up = a[1] > a[0] ? 1 : 0;
    g_mem[owner + FileTouchTab + static_cast<uint32_t>(1 - up)] = 1;
    std::fprintf(stderr, "[input] file select: %s to the %s's record\n", now & (1u << 8 | 1u << 15) ? "R" : "L", up ? "mansion" : "hidden mansion");
}

// Cm_FileSelect_B at the file select (after Arrange): the box's pieces across the band, the box's frame and header not drawn,
// the game's own fades kept; the buttons larger, nearer the middle
void FileBand(uint32_t view) {
    const float col = FileColumn(), s = FileBandSize;
    for (const char* n : {"W_Area_00", "W_Area_01", "W_Head_00", "W_Head_02", "W_Mode_00", "T_Header_00"}) Hide(Find(view, n));
    if (const uint32_t q = Find(view, "W_BtnCm_00_LT_03")) Hide(rd32(q + Parent));   // (the frame's corners)
    const uint32_t tabs = Find(view, "N_Mode_00");
    // the file's mode: the tabs, or the one mode's name; how far it got under it
    const float tabs_s = std::min(s, (col - 12.f) / 256.f);
    if (tabs) PutAt(view, tabs, -col, FileBandY + 16.f + 16.f * tabs_s, tabs_s);
    if (const uint32_t q = Find(view, "T_DataMode_00")) PutAt(view, q, -col, FileBandY + 16.f, s);
    if (const uint32_t q = Find(view, "T_Area_00")) PutAt(view, q, -col, FileBandY - 14.f, s);
    if (const uint32_t q = Find(view, "N_Key_00")) PutAt(view, q, 0.f, FileBandY - 4.f, s);   // the four keys
    if (const uint32_t q = Find(view, "W_Gold_00")) PutAt(view, q, col, FileBandY + 12.f, s);   // its money and its Boos
    if (const uint32_t q = Find(view, "W_Teresa_00")) PutAt(view, q, col, FileBandY - 16.f, s);
    if (const uint32_t q = Find(view, "T_NoData_00")) PutAt(view, q, 0.f, FileBandY, s);
    FileTabs(view, tabs);
    const uint32_t ops = Find(view, "N_ButtonOp_00");
    const float bs = ops ? Rf(ops + ScaleX) : 0.f;
    if (bs > 0.f) {
        const float out = col * FileButtonsIn / bs;
        if (const uint32_t q = Find(view, "P_ButtonReturn_00")) {
            Set(q + X, Rf(q + X) + (-out + FileButtonsBack * FileButtonsSize) - (-83.f));
            Set(q + Y, Rf(q + Y) + FileButtonsUp / bs);
            Scale(q, FileButtonsSize, FileButtonsSize);
        }
        if (const uint32_t q = Find(view, "P_ButtonDecade_00")) {
            Set(q + X, Rf(q + X) + (out + FileButtonsConfirm * FileButtonsSize) - 83.f);
            Set(q + Y, Rf(q + Y) + FileButtonsUp / bs);
            Scale(q, FileButtonsSize, FileButtonsSize);
        }
    }
}

/* ---- The lab's amiibo entry as a list of the game's own ----
   On the 3DS the entry asks for an amiibo on the NFC reader, which a PC has none of. Here choosing it turns the lab's menu into
   the game's four amiibo functions (lm/amiibo.cpp) in the same box, words, font, glove and sounds: up and down move the game's
   own cursor, the choose button (Cross, A) turns the row's function on or off (a check box at the row's end with the game's
   check in it: overlay.cpp DrawAmiiboChecks), Back goes back to the lab's menu with amiibo chosen; E. Gadd's box says what the
   row's function does, the lab's "To Title Screen" says the game's "Back". The game is never told amiibo was chosen: its menu
   waits all along (2026-12-23, the user: "when you click amiibo, the same green box appears, and in the game's own font it
   lists Luigi, Boo, Toad, and Mario like you have. with the pointing glove and everything. in the bluegreen box at the top
   still has egadd's face and the text displays what you said. and there is either a checkbox or slider that the X confirm
   clicks on or off").
   The game's pieces: the message box (Cm_Message's body; 0x49E7B4 + 4 holds where it is) keeps its count of choices at +0x3F34
   and its choice unit at +0x17A0 (made by 0x3A1570): +8 its state (2: waiting for a choice), +0x23B8 the cursor, its rows from
   +0x10, 0x3F4 each (+4 the row's pane, +8 its text). 0x3A17E0 (unit, count, cursor) opens the unit again with that many rows
   (its box sized for them by its own animation); 0x3A1774 (unit, row) moves the cursor without a sound. A text pane's text (its
   object at +0x160: +8 the font, +0x68 the message) is laid out from a message by 0x29165C (text, message, font, 0); the
   port's words are lent a message's number for that call (texts.cpp lm_texts_lend). 0x299000 plays a sound (0x10002F1: the
   menus' choose). (PWR_NFC_AMIIBO, services.c's test reader: the game's own amiibo screen, as on the 3DS) */
namespace Ami {
constexpr GameAddr Holder{0x49E7B4}, OpenRows{0x3A17E0}, SetCursor{0x3A1774}, SetText{0x29165C}, Sound{0x299000};
constexpr uint32_t BoxCount = 0x3F34, Unit = 0x17A0, UnitState = 0x08, Cursor = 0x23B8, Rows = 0x10, RowSize = 0x3F4, RowPane = 0x04, RowText = 0x08;
constexpr uint32_t Glove = 0x1BBC + 0x3EC;   // the unit's glove (0x398C78): 0 put away (opening the unit brings it in), 1 coming, 2 there
constexpr uint32_t TextObject = 0x160, TextFont = 0x08, TextMessage = 0x68, None = 0xFFFFFFFF;
constexpr uint32_t Entry = 501;      // the lab's "amiibo"
constexpr uint32_t BackWords = 4;    // the game's "(B) Back"
constexpr uint32_t Choose = 0x10002F1;
constexpr const char* Names[4] = {"Luigi", "Boo", "Toad", "Mario"};
constexpr const char* Does[4] = {   // (E. Gadd's box: two lines, 330 of its units wide)
    "Revive once when Health reaches zero,\nand Speedy Spirit furniture lights up.",
    "The map shows where up to three\nBoos that escaped capture are.",
    "Talk to Toad to have Luigi's\nHealth restored.",
    "Poison Mushrooms become Super\nMushrooms, which restore Health."};
enum Ask { Open = 1, Switch = 2, Leave = 3 };   // (a click's row: + (row + 1) << 4)
}
struct AmiiboList {   // (kept in the game's memory, lm_texts_kept: a save state has it as the game's menu was then)
    bool on = false;
    uint32_t box = 0, count = 0, back = 0;                                 // the message box; its count of choices and cursor before
    uint32_t rows[4]{}, row_words[4]{};                                    // the rows' text panes; their messages before
    uint32_t say = 0, say_words = Ami::None, label = 0, label_words = Ami::None;   // E. Gadd's text, the lab's "To Title Screen"
    uint32_t note = 0, note_words = Ami::None;   // the lab's description of its entries (the touch screen's, seen in 3DS mode)
    int told = -1;                                                         // the row E. Gadd's box is about
} ami;
std::atomic<int> ami_ask{0};                             // the input's (Ami::Ask), taken on the game's thread
std::atomic<bool> ami_ready{false}, ami_on{false};       // amiibo chosen in the lab's menu; the list up

/* The gallery's boxes of words (Cm_Dialog without choices: its buttons not shown) are not drawn, and closed for the player with
   their A (once each, when the box waits for it: its arrow shown), as they would be read and closed: the Portrait Battle's
   (message 271, over the portrait, its words drawn too large and running off the view) and any like it (2026-12-23, the user:
   "you can remove the screen messaging that's overlaying the screen when looking at this stuff. it's not needed"). A box with
   choices is shown as the game has it. */
bool tip = false;                         // (the game's thread: the box not drawn this frame)
std::atomic<bool> tip_waiting{false};     // ...and waiting for its A
void TipFrame() {
    tip = false;
    if (!st.gallery || !st.dialog) { tip_waiting.store(false); return; }
    const auto seen = [&](const char* name) { const uint32_t p = Find(st.dialog, name); return p && g_mem[p + Shown] && g_mem[p + WorldAlpha]; };
    tip = !seen("P_Button_00") && !seen("P_Button_01");
    tip_waiting.store(tip && seen("I_MesFeed_00"));
}
struct AmiNow { float x[4], y[4], a[4]; } ami_now{};     // the check boxes drawn this frame (P::amiibo_check_*)
struct AmiRects { float back[4], confirm[4]; bool on, touch; };   // the lab's Back and Confirm: in the view's pixels (240 high) from
                                                                  // its middle, or (touch) in the touch screen's (3DS mode)
AmiRects ami_rects_now{}, ami_rects{};                   // (ami_rects: targets_lock)

// a function of the game's, called from a hook
uint32_t Call(CPU* c, uint32_t fn, uint32_t a0 = 0, uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0) {
    const CPU at = *c;
    c->r[0] = a0; c->r[1] = a1; c->r[2] = a2; c->r[3] = a3;
    c->r[14] = EXIT_MAGIC; c->r[15] = fn; c->thumb = 0;
    rt_run(c);
    const uint32_t r0 = c->r[0];
    const uint64_t ticks = c->ticks, budget = c->budget;
    *c = at;
    c->ticks = ticks; c->budget = budget;
    return r0;
}
uint32_t Words(uint32_t pane) { return Mapped(pane) && rd32(pane) == TextMethods ? rd32(pane + Ami::TextObject + Ami::TextMessage) : Ami::None; }
// a text pane laid out again: from message `number`, or from `words` lent that number
void Say(CPU* c, uint32_t pane, uint32_t number, const char* words) {
    if (!Mapped(pane) || rd32(pane) != TextMethods || number == Ami::None) return;
    const uint32_t text = pane + Ami::TextObject;
    uint32_t saved[2];
    if (words && !lm_texts_lend(number, words, saved)) return;
    Call(c, Ami::SetText, text, number, rd32(text + Ami::TextFont), 0);
    if (words) lm_texts_return(number, saved);
}
uint32_t RowText(uint32_t unit, uint32_t i) { return rd32(unit + Ami::Rows + Ami::RowSize * i + Ami::RowText); }

constexpr uint32_t AmiMagic = 0x4C494D41;   // "AMIL"
void AmiLoad() {
    const uint32_t at = lm_texts_kept();
    ami = {};
    if (rd32(at) != AmiMagic) return;
    ami.on = true;
    ami.box = rd32(at + 4); ami.count = rd32(at + 8); ami.back = rd32(at + 12);
    for (uint32_t i = 0; i < 4; i++) { ami.rows[i] = rd32(at + 16 + 4 * i); ami.row_words[i] = rd32(at + 32 + 4 * i); }
    ami.say = rd32(at + 48); ami.say_words = rd32(at + 52); ami.label = rd32(at + 56); ami.label_words = rd32(at + 60);
    ami.told = static_cast<int>(rd32(at + 64));
    ami.note = rd32(at + 68); ami.note_words = rd32(at + 72);
}
void AmiStore() {
    const uint32_t at = lm_texts_kept();
    if (!ami.on) { wr32(at, 0); return; }
    wr32(at + 4, ami.box); wr32(at + 8, ami.count); wr32(at + 12, ami.back);
    for (uint32_t i = 0; i < 4; i++) { wr32(at + 16 + 4 * i, ami.rows[i]); wr32(at + 32 + 4 * i, ami.row_words[i]); }
    wr32(at + 48, ami.say); wr32(at + 52, ami.say_words); wr32(at + 56, ami.label); wr32(at + 60, ami.label_words);
    wr32(at + 64, static_cast<uint32_t>(ami.told));
    wr32(at + 68, ami.note); wr32(at + 72, ami.note_words);
    wr32(at, AmiMagic);
}

void AmiOpen(CPU* c, uint32_t box) {
    const uint32_t unit = box + Ami::Unit;
    ami = {};
    ami.box = box; ami.count = rd32(box + Ami::BoxCount); ami.back = g_mem[unit + Ami::Cursor];
    for (uint32_t i = 0; i < 4; i++) { ami.rows[i] = RowText(unit, i); ami.row_words[i] = Words(ami.rows[i]); }
    ami.say = st.message_view ? Find(st.message_view, "T_Messege_00") : 0;
    ami.say_words = Words(ami.say);
    if (const uint32_t r = st.labo ? Find(st.labo, "P_ButtonReturn_00") : 0) { int left = 100; ami.label = Find(r, Hash("T_Button_00"), left); }
    ami.label_words = Words(ami.label);
    if (const uint32_t d = st.labo ? Find(st.labo, "P_Description_00") : 0) { int left = 100; ami.note = Find(d, Hash("T_Description_00"), left); }
    ami.note_words = Words(ami.note);
    Call(c, Ami::Sound, Ami::Choose);
    for (int i = 0; i < 4; i++) Say(c, ami.rows[i], ami.row_words[i], Ami::Names[i]);
    if (ami.label_words != Ami::None) Say(c, ami.label, Ami::BackWords, nullptr);
    wr32(box + Ami::BoxCount, 4);
    /* (the glove to the first row first: opening with fewer rows hides the rows left out, and all under them, the glove there too;
       then it comes in again with the rows) */
    Call(c, Ami::SetCursor, unit, 0);
    g_mem[unit + Ami::Glove] = 0;
    Call(c, Ami::OpenRows, unit, 4, 0, 0);
    ami.on = true;
    ami_on.store(true);
    AmiStore();
    std::fprintf(stderr, "[state] the lab's amiibo list\n");
}
void AmiLeave(CPU* c) {
    for (int i = 0; i < 4; i++) Say(c, ami.rows[i], ami.row_words[i], nullptr);
    Say(c, ami.say, ami.say_words, nullptr);
    Say(c, ami.label, ami.label_words, nullptr);
    Say(c, ami.note, ami.note_words, nullptr);
    wr32(ami.box + Ami::BoxCount, ami.count);
    g_mem[ami.box + Ami::Unit + Ami::Glove] = 0;
    Call(c, Ami::OpenRows, ami.box + Ami::Unit, ami.count, ami.back, 0);
    ami = {};
    ami_on.store(false);
    AmiStore();
    std::fprintf(stderr, "[state] the lab's menu (from the amiibo list)\n");
}
// the game's thread, each frame (CollectHook): what the input asked, E. Gadd's words for the row the cursor is on
void AmiFrame(CPU* c) {
    const uint32_t holder = rd32(Ami::Holder + 4);
    const uint32_t box = Mapped(holder) ? rd32(holder) : 0;
    const bool up = box && Mapped(box) && box == st.message_body && st.labo;
    const uint32_t unit = box + Ami::Unit;
    AmiLoad();
    if (ami.on && (!up || box != ami.box)) { ami = {}; AmiStore(); }   // (gone from under it: the game's own doing)
    ami_on.store(ami.on);
    const int ask = ami_ask.exchange(0);
    if (!ami.on) {
        const uint32_t cursor = up ? g_mem[unit + Ami::Cursor] : 7;
        const bool ready = !PWR_NFC_TEST() && up && g_mem[unit + Ami::UnitState] == 2 && cursor < 7 && Words(RowText(unit, cursor)) == Ami::Entry;
        ami_ready.store(ready);
        if ((ask & 15) == Ami::Open && ready) AmiOpen(c, box);
        return;
    }
    ami_ready.store(false);
    if ((ask & 15) == Ami::Leave) { AmiLeave(c); return; }
    if ((ask & 15) == Ami::Switch) {
        const int cursor = g_mem[unit + Ami::Cursor], row = (ask >> 4) ? (ask >> 4) - 1 : cursor;
        if (row >= 0 && row < 4) {
            if (row != cursor) Call(c, Ami::SetCursor, unit, static_cast<uint32_t>(row));
            lm_amiibo_set(P::amiibo.load(std::memory_order_relaxed) ^ (1 << row));
            Call(c, Ami::Sound, Ami::Choose);
        }
    }
    if (const int now = g_mem[unit + Ami::Cursor]; now != ami.told && now < 4) {   // (the lab's own description too: it sets its entry's as the cursor moves)
        Say(c, ami.say, ami.say_words, Ami::Does[now]);
        Say(c, ami.note, Words(ami.note), Ami::Does[now]);
        ami.told = now;
        AmiStore();
    }
    // (the lab sets its buttons' words again as its cursor moves: Back kept)
    if (ami.label_words != Ami::None && Words(ami.label) != Ami::BackWords) Say(c, ami.label, Ami::BackWords, nullptr);
}
// a pane's place from its view's middle, y up, and its scale, by its own and its parents' (3DS mode: the port draws nothing moved)
void Local(uint32_t pane, uint32_t root, float out[3]) {
    float x = 0.f, y = 0.f, s = 1.f;
    for (uint32_t q = pane; Mapped(q) && q != root; q = rd32(q + Parent)) {   // (a pane's scale is its children's places' too)
        const float qs = std::fabs(Rf(q + ScaleX));
        x = Rf(q + X) + x * qs; y = Rf(q + Y) + y * qs; s *= qs;
    }
    out[0] = x; out[1] = y; out[2] = s;
}
// after the message box's draw (3DS mode: before, by its panes' own places): its rows' check boxes, at their bands' right ends
void AmiChecks(bool drawn) {
    if (!ami.on) return;
    const uint32_t unit = ami.box + Ami::Unit;
    const float k = Squeeze();
    for (int i = 0; i < 4; i++) {
        const uint32_t row = rd32(unit + Ami::Rows + Ami::RowSize * static_cast<uint32_t>(i) + Ami::RowPane);
        int left = 100;
        const uint32_t band = Mapped(row) ? Find(row, Hash("W_MesChoice_00"), left) : 0;
        if (!band) continue;
        float at[3] = {(Rf(band + WorldX) - 200.f) / k, 120.f - Rf(band + WorldY), 1.f};
        if (!drawn) Local(band, st.message_view + Root, at);
        ami_now.x[i] = at[0] + Rf(band + Width) * at[2] / 2.f - 12.f;
        ami_now.y[i] = -at[1];
        ami_now.a[i] = static_cast<float>(g_mem[row + WorldAlpha]) / 255.f;
    }
}
// 3DS mode: Back's and Confirm's places to touch on the touch screen, as the game has them
void AmiTouchButtons() {
    if (!ami.on || !st.labo) return;
    const auto rect = [&](const char* button, float out[4]) {
        const uint32_t b = Find(st.labo, button);
        int left = 100;
        const uint32_t t = b ? Find(b, Hash("B_Button_00"), left) : 0;
        if (!t) return;
        float at[3];
        Local(t, st.labo + Root, at);
        const float w = Rf(t + Width) * at[2], h = Rf(t + Height) * at[2];
        static constexpr float from[3] = {0.f, .5f, 1.f};
        out[0] = 160.f + at[0] - w * from[std::min<uint32_t>(g_mem[t + AnchorX], 2)];
        out[1] = 120.f - at[1] - h * from[std::min<uint32_t>(g_mem[t + AnchorY], 2)];
        out[2] = w; out[3] = h;
    };
    rect("P_ButtonReturn_00", ami_rects_now.back);
    rect("P_ButtonDecade_00", ami_rects_now.confirm);
    ami_rects_now.on = ami_rects_now.touch = true;
}
// after the lab's buttons' draw (where Place put them): Back's and Confirm's places to touch (the game's own), for the mouse
void AmiButtons(uint32_t view, const PlaceOf& at, float k) {
    if (!ami.on) return;
    const auto rect = [&](const char* button, float out[4]) {
        const uint32_t b = Find(view, button);
        int left = 100;
        const uint32_t t = b ? Find(b, Hash("B_Button_00"), left) : 0;
        if (!t) return;
        float sx = at.scale, sy = at.scale;   // (its size as drawn: the scales above it, the bar's under the list too)
        for (uint32_t q = t; Mapped(q) && q != view + Root; q = rd32(q + Parent)) { sx *= std::fabs(Rf(q + ScaleX)); sy *= std::fabs(Rf(q + ScaleY)); }
        const float w = Rf(t + Width) * sx, h = Rf(t + Height) * sy;
        static constexpr float from[3] = {0.f, .5f, 1.f};   // (its place is its anchor's corner: left or top, middle, right or bottom)
        out[0] = (Rf(t + WorldX) - 200.f) / k - w * from[std::min<uint32_t>(g_mem[t + AnchorX], 2)];
        out[1] = Rf(t + WorldY) - 120.f - h * from[std::min<uint32_t>(g_mem[t + AnchorY], 2)];
        out[2] = w; out[3] = h;
    };
    rect("P_ButtonReturn_00", ami_rects_now.back);
    rect("P_ButtonDecade_00", ami_rects_now.confirm);
    ami_rects_now.on = true;
}

/* The game's box of words over the scene (Cm_Dialog: an error, a question as "Is this OK?"). Its words are drawn at their font
   size alone: neither its view's scale nor the squeeze of a wide view reaches them, so with the other views' text correction
   (Texts) on them they stretched across a 21:9 view, a long question past both its edges (2026-12-26, the user, of "An error
   has occurred and the connection was lost.": "resize that font", smaller). Every text in it is squeezed as the view is; the
   message and its title smaller by DialogWords */
constexpr float DialogWords = .72f;
void DialogTexts(uint32_t pane, float k, int& left) {
    if (!Mapped(pane) || left-- <= 0) return;
    if (rd32(pane) == TextMethods) {
        const uint32_t h = rd32(pane + NameHash);
        const float f = h == Hash("T_Dialog_00") || h == Hash("T_Dialog_01") || h == Hash("T_Title_00") ? DialogWords : 1.f;
        Set(pane + FontX, Rf(pane + FontX) * f * k); Set(pane + FontY, Rf(pane + FontY) * f);
        Dirty(pane);
    }
    const uint32_t n = std::min<uint32_t>(rd32(pane + Children), 400), p = rd32(pane + ChildList);
    if (n && !Mapped(p)) return;
    for (uint32_t i = 0; i < n; i++) DialogTexts(rd32(p + 4 * i), k, left);
}
/* PWR_LM_TREE=<view>: that view's panes, once, as the game set them (PWR_LM_TREE_NAMES: a file of pane names, one a line, to
   name them by; the panes keep only their names' hashes) */
void TreeDump(uint32_t pane, int depth, int& left) {
    if (!Mapped(pane) || left-- <= 0) return;
    static std::vector<std::pair<uint32_t, std::string>> names = [] {
        std::vector<std::pair<uint32_t, std::string>> v;
        if (const char* f = std::getenv("PWR_LM_TREE_NAMES"))
            if (FILE* in = std::fopen(f, "r")) {
                char line[128];
                while (std::fgets(line, sizeof line, in)) {
                    std::string n(line); while (!n.empty() && (n.back() == '\n' || n.back() == '\r')) n.pop_back();
                    if (!n.empty()) v.push_back({Hash(n), n});
                }
                std::fclose(in);
            }
        return v;
    }();
    const uint32_t h = rd32(pane + NameHash), m = rd32(pane);
    std::string n = "?";
    for (const auto& [k, s] : names) if (k == h) n = s;
    std::fprintf(stderr, "tree: %*s%s (%s) %.0fx%.0f scale %.2f %.2f at %.1f %.1f, shown %d alpha %d (drawn %d), flags %04x\n", depth * 2, "",
                 n.c_str(), m == PictureMethods ? "picture" : m == TextMethods ? "text" : "other", Rf(pane + Width), Rf(pane + Height),
                 Rf(pane + ScaleX), Rf(pane + ScaleY), Rf(pane + X), Rf(pane + Y), g_mem[pane + Shown], g_mem[pane + Alpha],
                 g_mem[pane + WorldAlpha], rd16(pane + Flags));
    const uint32_t count = std::min<uint32_t>(rd32(pane + Children), 400), p = rd32(pane + ChildList);
    if (count && !Mapped(p)) return;
    for (uint32_t i = 0; i < count; i++) TreeDump(rd32(p + 4 * i), depth + 1, left);
}

void ViewHook(CPU* c) {
    static bool inside;
    if (inside || !lm_single()) return;
    const uint32_t view = c->r[0], context = c->r[1], root = view + Root;
    if (!Mapped(view) || !Mapped(context)) return;
    const std::string_view name = Name(view);
    const float k = Squeeze();
    kept.clear(); scaled.clear();
    if (static const char* tree = std::getenv("PWR_LM_TREE"); tree && name == tree) {
        static int calls;   // (its 20th draw: past its opening animation; PWR_LM_TREE_EVERY=<n>: and every n-th after)
        static const int every = [] { const char* e = std::getenv("PWR_LM_TREE_EVERY"); return e ? std::atoi(e) : 0; }();
        if (++calls == 20 || (every > 0 && calls % every == 0)) { std::fprintf(stderr, "tree: draw %d\n", calls); int left = 400; TreeDump(root, 0, left); }
    }
    if (g_mem[view + Screen] == 0) {
        if (name == "Cm_Hud_T") {
            if (!P::show_hud.load(std::memory_order_relaxed) || st.open)
                for (const char* n : {"N_HUD_01", "N_HUD_00", "P_Location_00"}) Hide(Find(view, n));

            if (st.opened > 0.f) {   // the game behind the Game Boy Horror darkened: the HUD's own black screen
                if (const uint32_t p = Find(view, "I_BlackMask_00")) {
                    const uint8_t dark = static_cast<uint8_t>(255.f * P::menu_backdrop.load(std::memory_order_relaxed) * st.opened);
                    if (dark > g_mem[p + Alpha]) { Keep(p + Alpha); g_mem[p + Alpha] = dark; }
                    Keep(p + Shown); g_mem[p + Shown] = 1;
                }
            }
            Edges(view);
        }
        Arrange(view, name);
        if (name == "Tl_FileSelect_T" && FilesWanted()) FilePictures(view);
        float scale = 1.f, up = 0.f;
        bool listed = false;
        for (const Deck& d : Decks) if (d.layout == name) { scale = d.scale; up = d.y; listed = true; }
        if (!listed && Paired(view)) { scale = .54f; up = 54.f; }
        if (name == "Tr_Traning_T" && st.move_style) if (const float s = MoveScale(); s > 0.f) { scale = s; up = 0.f; }   // (side by side: Arrange)
        if (name == "Cm_Pose_T" && st.pause && !st.bright) if (const float s = PauseScale(); s > 0.f) { scale = s; up = 0.f; }
        if (name == "Cm_Save_T" && st.save) if (const float s = SaveScale(); s > 0.f) { scale = s; up = 0.f; }
        if (name == "Tl_Option_T" && OptionSide()) { scale = OptionScale(); up = 0.f; }
        if (scale != 1.f || std::fabs(k - 1.f) > 1e-4f) {
            int left = 2000;
            if (name == "Rs_Wipe_T") Wipe(view, k * scale, scale);
            else FullWidth(root, 1.f / (k * scale), 1.f / scale, up / scale, 400.f, left);
            Scale(root, k * scale, scale);
            Set(root + Y, Rf(root + Y) - up);
        }
        if (name == "Cm_Search_T") SearchMask(view);
        if (name == "Cm_Dialog" && !listed) { int left = 400; DialogTexts(root, k, left); }
        if (name == "Cm_Dialog" && tip) Hide(root);
        /* the hint at the view's bottom left while the Poltergust aims (the game's 3DS turned, the port's right stick) went
           (2026-12-23, the user: "when you use the vacuum the little R stick appears in the bottom left. Remove that icon
           altogether. its not needed") */
        if (name == "Cm_SystemHUD" || name == "Cm_Search_T") Hide(Find(view, "P_Gyro_00"));
        if (name == "Cm_SystemHUD") AchievementBanner(view, k);
        if (name != "Cm_Dialog") { int left = 4000; Texts(root, 1.f, 1.f, left); }   // (the box of words': DialogTexts)
        Dirty(root);
        inside = true; Run(c); inside = false;
        if (name == "Cm_Message") AmiChecks(true);
        PutBack();
        if (name == "Cm_Hud_T" && !st.open) { const uint32_t p = Find(view, "N_HUD_00"); st.hud_shown = p ? g_mem[p + (P::show_hud.load(std::memory_order_relaxed) ? WorldAlpha : Alpha)] / 255.f : 0.f; }
        Dirty(root);
        Return(c);
        return;
    }
    const PlaceOf at = Place(view, name);
    if (!at.show) { Return(c); return; }
    Set(root + X, 200.f + at.x * k);
    Set(root + Y, 120.f + at.y);
    Scale(root, at.scale * k, at.scale);
    Fade(root, at.alpha);
    Arrange(view, name);
    if (name == "Cm_FileSelect_B" && FilesWanted() && !st.option) FileBand(view);   // (the Options' L and R are its pages)
    if (at.map) for (const char* n : {"N_Location_00", "N_Button_00", "I_MatWhite_04"}) Hide(Find(view, n));
    if (at.map) MapPanel(view, at);
    { int left = 2000; Clips(root, at.scale * k, at.scale, left); }
    if (!at.map && IsGbh(name)) {   // (its lines run on past the touch screen's edges)
        if (!(rd16(root + Flags) & FlagClip)) { Keep(root + Flags); wr16(root + Flags, rd16(root + Flags) | FlagClip); }
        Set(root + Width, 320.f * at.scale * k); Set(root + Height, 240.f * at.scale);
    }
    if (const uint32_t f = focus.load(std::memory_order_relaxed); f && !at.map) {   // the cursor's button a little larger
        const uint32_t p = Mapped(f) ? rd32(f + Parent) : 0;
        int left = 2000;
        if (p && p != root && Find(root, rd32(f + NameHash), left) && Under(root, f)) {
            const float by = 1.12f + .05f * std::sin(static_cast<float>(lm_test_clock(0.0)) * 6.f);
            Scale(p, by, by);
        }
    }
    Set(view + ViewW, 400.f);   // (the clip rectangles of its panes are the top screen's)
    { int left = 4000; Texts(root, 1.f, 1.f, left); }
    Dirty(root);
    const uint8_t screen = g_mem[context + 0x1018];
    g_mem[context + 0x1018] = 0;
    inside = true; Run(c); inside = false;
    g_mem[context + 0x1018] = screen;
    if (name == "Lb_Labo_B") AmiButtons(view, at, k);
    PutBack();
    moved.push_back({view, BlockOf(view)});
    if (!at.map) {
        int left = 2000;
        Touchable(root, at, k, left);
        panel_now = {at.x, at.y, at.scale, true};
    }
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
    State s; s.open = st.open; s.opened = st.opened; s.hud_shown = st.hud_shown;
    int n = 0;
    paired.clear();
    for (uint32_t b = rd32(head); b != head && Mapped(b) && n < 40; b = rd32(b), n++) {
        const uint32_t body = rd32(b + 8);
        if (!Mapped(body)) break;
        const bool hidden = g_mem[body + Hidden] != 0;
        if (rd32(body) == GbhBody) s.mansion = true;
        static const bool trace = std::getenv("PWR_LM_TRACE") != nullptr || std::getenv("PWR_TEST_PAD") != nullptr;   // (the tests read the bodies' methods too)
        if (trace) { char t[64]; std::snprintf(t, sizeof t, " [%06x%s", rd32(body), hidden ? " hidden" : ""); now += t; }
        else if (hidden) continue;
        else now += " [";
        if (rd32(body) == GbhBody && !hidden) { s.gbh = true; s.gbh_body = body; }
        std::vector<uint32_t> parts[2];
        for (int k = 0; k < 2; k++) {
            const uint32_t count = std::min<uint32_t>(rd32(body + (k ? LowerCount : UpperCount)), 16), list = rd32(body + (k ? LowerList : UpperList));
            for (uint32_t i = 0; i < count && Mapped(list); i++) {
                const uint32_t v = rd32(list + 4 * i);
                if (!Mapped(v)) continue;
                const std::string_view name = Name(v);
                const bool off = g_mem[v + ViewHidden] != 0 || hidden;
                now += k ? " L:" : " U:"; now += name; if (g_mem[v + ViewHidden]) now += "(hidden)";
                if (off) continue;
                if (std::find(std::begin(Never), std::end(Never), name) == std::end(Never)) parts[k].push_back(v);
                if (name == "Cm_GBHPhone_B") { s.phone = true; const uint32_t r = Find(v, "N_Phone_00"); s.call = r && g_mem[r + WorldAlpha] == 0; continue; }
                if (name == "Cm_OptionBright") s.bright = true;
                if (name == "Lb_Labo_B") s.labo = v;
                if (name == "Lb_GalleryPicture_B") s.picture = true;
                if (name.substr(0, 10) == "Lb_Gallery") s.gallery = true;
                if (name == "Cm_Dialog") s.dialog = v;
                if (name == "Cm_Save_T") s.save = true;
                if (name == "Tl_FileSelect_T") s.files = true;
                if (name == "Tl_Option_T") { const uint32_t o = Find(v, "N_Option_00"); s.option = o && g_mem[o + Alpha] != 0; }
                /* (N_Info_00: the styles or the lights and the note under them; the light's choice came next and stayed
                   stacked when this looked for the movement's N_Move_00 alone: the user, "as soon as you get to the next
                   menu it has the same problem") */
                if (name == "Tr_Traning_T") { int left = 2000; const uint32_t m = Find(v + Root, Hash("N_Info_00"), left); s.move_style = m && g_mem[m + WorldAlpha] != 0; }
                if (name == "Cm_Pose_T") {   // (its menu's box: its frame 24 clear a side)
                    s.pause = true;
                    const uint32_t m = Find(v, "N_PoseMenu_00"), b = Find(v, "W_PoseSelect_00");
                    s.pause_bottom = m && b ? Rf(m + Y) + Rf(b + Y) - Rf(b + Height) * std::fabs(Rf(b + ScaleY)) / 2.f + 24.f : 0.f;
                }
                if (name == "Cm_Hud_T") s.hud = true;
                else if (name.substr(0, 10) == "Cm_Message") { s.message = true; s.message_body = body; s.message_view = v; }
                else if (k && !IsGbh(name)) s.other_lower = true;
            }
        }
        now += "]";
        if (!parts[0].empty() && !parts[1].empty() && rd32(body) != GbhBody) for (const auto& part : parts) paired.insert(paired.end(), part.begin(), part.end());
    }
    st = s;
    if (now != last) { last = now; std::fprintf(stderr, std::getenv("PWR_TEST_PAD") ? "ui:%s\n" : "[state] the screens up:%s\n", now.c_str()); }
}

void CollectHook(CPU* c) {
    static bool inside;
    if (inside) return;
    lm_texts_frame();
    lm_player_frame();
    lm_amiibo_frame();
    Look();
    lm_achievements_frame(st.mansion);
    lm_boos_frame(st.mansion || st.labo);
    if (!st.gbh) want_open.store(false, std::memory_order_relaxed);
    {   // (opening and closing: about a sixth of a second at the game's 30 frames)
        const bool want = st.gbh && want_open.load(std::memory_order_relaxed);
        st.opened = std::clamp(st.opened + (want ? .2f : -.25f), 0.f, 1.f);
        if (!st.gbh) st.opened = 0.f;
        if (!want && st.opened > 0.f && st.opened < .8f) st.opened = 0.f;
        st.open = st.opened > 0.f;
        // closed, it goes back to the map (the one in play)
        if (!st.open && st.gbh && g_mem[st.gbh_body + GbhPage] == g_mem[st.gbh_body + GbhPageAsked] && (g_mem[st.gbh_body + GbhPage] == 1 || g_mem[st.gbh_body + GbhPage] == 2))
            g_mem[st.gbh_body + GbhPageAsked] = 0;
    }
    phone_up.store(st.phone, std::memory_order_relaxed);
    /* (the Game Boy Horror itself shown too: its phone's view stays, answered, through the save screen a call leads to, and
       the touch screen's copy showed there in the map's corner over the file's panel; 2026-12-24, the user's save state:
       "theres something weird going on") */
    P::call_up.store(st.call && st.gbh && !st.open, std::memory_order_relaxed);
    gbh_page.store(st.gbh ? g_mem[st.gbh_body + GbhPage] : -1, std::memory_order_relaxed);
    in_play.store(st.hud && !st.message && !st.other_lower && !st.open, std::memory_order_relaxed);
    {   /* the world beside the gallery's portrait panel (see PictureSide), eased in and out over about a fifth of a second */
        static float shift;
        const float want = st.picture && lm_single() && PictureSide() ? PictureShift() : 0.f;
        shift += (want - shift) * .4f;
        if (std::fabs(want - shift) < .002f) shift = want;
        g_pica_world_shift = shift;
    }
    AmiFrame(c);
    TipFrame();
    ami_now = {};
    ami_rects_now = {};
    if (!lm_single()) {   // (3DS mode: the game draws its screens as it does; the amiibo list's boxes by its panes' own places)
        P::map_frame_alpha.store(0.f, std::memory_order_relaxed);
        AmiChecks(false);
        AmiTouchButtons();
        for (int i = 0; i < 4; i++) {
            P::amiibo_check_x[i].store(ami_now.x[i], std::memory_order_relaxed); P::amiibo_check_y[i].store(ami_now.y[i], std::memory_order_relaxed);
            P::amiibo_check_alpha[i].store(ami_now.a[i], std::memory_order_relaxed);
        }
        { std::lock_guard<std::mutex> hold(targets_lock); ami_rects = ami_rects_now; }
        return;
    }
    panel_now.on = false;
    map_now = {};
    inside = true;
    Run(c);
    inside = false;
    {
        std::lock_guard<std::mutex> hold(targets_lock);
        targets.swap(targets_now);
        targets_now.clear();
    }
    panel_shown = panel_now;
    P::map_frame_x.store(map_now.x, std::memory_order_relaxed); P::map_frame_y.store(map_now.y, std::memory_order_relaxed);
    P::map_frame_w.store(map_now.w, std::memory_order_relaxed); P::map_frame_h.store(map_now.h, std::memory_order_relaxed);
    P::map_frame_alpha.store(map_now.alpha, std::memory_order_relaxed);
    for (int i = 0; i < 4; i++) {
        P::amiibo_check_x[i].store(ami_now.x[i], std::memory_order_relaxed); P::amiibo_check_y[i].store(ami_now.y[i], std::memory_order_relaxed);
        P::amiibo_check_alpha[i].store(ami_now.a[i], std::memory_order_relaxed);
    }
    { std::lock_guard<std::mutex> hold(targets_lock); ami_rects = ami_rects_now; }
    panel_up.store(panel_shown.on, std::memory_order_relaxed);
    Return(c);
}

/* a view still up, not one closed and freed since it was drawn: among the screens the game has up (its manager's bodies'
   lists), or in the same block of the heap still. The lists have only a body's own views: the Game Boy Horror's pages, tabs
   and box, and the gallery's rematch page, are kept by the body's content (with the lists alone, 0.0.1r to 0.0.1, their
   buttons stayed where the panel is drawn: the map's zoom and floors answered no touch; 2026-12-27, the user's save) */
bool Alive(uint32_t view, const Block& block) {
    if (InUse(block)) return true;
    const uint32_t head = Manager + 0xC8;
    int n = 0;
    for (uint32_t b = rd32(head); b != head && Mapped(b) && n < 40; b = rd32(b), n++) {
        const uint32_t body = rd32(b + 8);
        if (!Mapped(body)) break;
        for (int k = 0; k < 2; k++) {
            const uint32_t count = std::min<uint32_t>(rd32(body + (k ? LowerCount : UpperCount)), 16), list = rd32(body + (k ? LowerList : UpperList));
            for (uint32_t i = 0; i < count && Mapped(list); i++) if (rd32(list + 4 * i) == view) return true;
        }
    }
    return false;
}

// The interface's next update: the moved views' matrices as on the touch screen again (the game's touch code reads them; its
// draws of them are done). Only views still up: one closed since its draw is freed memory, which the game may already have
// given to something else (2026-12-25: after the ending's save the title came up without its logo and its file screen
// crashed: a heap block the title had been given was too small, its next block's header read as its list).
void UpdateHook(CPU* c) {
    if (moved.empty()) return;
    static bool inside;
    if (inside) return;
    inside = true;
    const CPU at = *c;
    for (const auto& [view, block] : moved) {
        if (!Mapped(view)) continue;
        if (!Alive(view, block)) {
            static int told;
            if (told++ < 20) std::fprintf(stderr, "lm: ui: a view closed since its draw (%08x), left alone\n", view);
            continue;
        }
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
/* E. Gadd's call: the 3DS shows him talking on the Game Boy Horror's screen, the touch screen's (a 3D scene of the game's,
   green, with its scan lines), which one screen never showed (2026-12-22, the user: "the game has a egadd on the game boy
   horror while he talks to me right? You can put his image where the minimap goes"). Where video.c draws that part of the
   touch screen's picture while a call is answered: dst in the view's pixels (240 high) from its middle, y down, at the
   map's size and in its corner (the top right with the map off); src the screen's in the touch screen's 320 x 240 */
extern "C" int lm_call_up(void) { return lm_single() && P::call_up.load(std::memory_order_relaxed); }   // (gsp.c: then the touch screen's copy is made)
extern "C" int lm_call_inset(float dst[4], float src[4]) {
    if (!lm_single() || !P::call_up.load(std::memory_order_relaxed)) return 0;
    constexpr float SrcX = 12.f, SrcY = 12.f, SrcW = 296.f, SrcH = 198.f, Margin = 8.f;
    int corner = P::map_place.load(std::memory_order_relaxed);
    if (corner == P::MapOff) corner = P::MapTopRight;
    const float h = MapH * MapScale * P::map_size.load(std::memory_order_relaxed), w = h * SrcW / SrcH;
    const float wide = P::hud_within_16_9.load(std::memory_order_relaxed) ? std::min(WideWidth(), 240.f * P::WideAspect) : WideWidth();
    const float x = (wide / 2 - Margin - w / 2) * (corner == P::MapTopRight ? 1.f : -1.f);
    const float y = (120.f - Margin - h / 2) * (corner == P::MapBottomLeft ? 1.f : -1.f);
    dst[0] = x - w / 2; dst[1] = y - h / 2; dst[2] = w; dst[3] = h;
    src[0] = SrcX; src[1] = SrcY; src[2] = SrcW; src[3] = SrcH;
    return 1;
}
namespace {
// A finger for the game: taps wait their turn (held 5 VBlanks, 4 between: the game reads the touch screen 30 times a second), and
// a drag follows the stick (the zoomed map)
struct Finger { int x = 0, y = 0, held = 0, rest = 0; } finger;
void Tap(const Target& t) { if (!finger.held && !finger.rest) finger = {static_cast<int>(t.x), static_cast<int>(t.y), 5, 4}; }
const Target* Named(const std::vector<Target>& all, uint32_t hash) {
    for (auto i = all.rbegin(); i != all.rend(); ++i) if (i->name == hash) return &*i;
    return nullptr;
}
const Target* Near(const std::vector<Target>& all, uint32_t hash, float x, float y, float within) {
    for (auto i = all.rbegin(); i != all.rend(); ++i) if (i->name == hash && std::fabs(i->x - x) < within && std::fabs(i->y - y) < within) return &*i;
    return nullptr;
}
constexpr uint32_t TabButton = Hash("B_GBHTab_00"), PlainButton = Hash("I_GBHBtn_00"), MapArea = Hash("N_MapScissoring_00"), CloseButton = Hash("B_ButtonClose_00");

bool page_is_map() { return gbh_page.load(std::memory_order_relaxed) == 0; }
// the button next to `from` in a direction: the nearest, straight ahead before to the side
const Target* Next(const std::vector<Target>& all, const Target* from, int dx, int dy) {
    const Target* best = nullptr; float least = 1e9f;
    for (const Target& t : all) {
        if (t.name == MapArea || t.name == TabButton || &t == from) continue;
        const float x = t.x - (from ? from->x : 160.f), y = t.y - (from ? from->y : 120.f);
        const float ahead = x * dx + y * dy, aside = std::fabs(x * dy) + std::fabs(y * dx);
        if (from && ahead < 4.f) continue;
        const float far = from ? ahead + aside * 2.5f : t.x + t.y * 4.f;   // (none yet: the first from the top left)
        if (far < least) { least = far; best = &t; }
    }
    return best;
}
}  // namespace

extern "C" uint32_t lm_ui_withhold(uint32_t held) {
    static std::atomic<uint32_t> taken{0};
    uint32_t t = taken.load() & held;   // (let go: the game's again)
    if (TurnClock() < files_turn_until.load()) t |= held & FileTurn;
    taken.store(t);
    return t;
}
extern "C" int lm_ui_input(uint32_t* buttons, int* cx, int* cy, int* x, int* y) {
    static uint32_t was; static int repeat;
    {   /* the lab's amiibo list: the choose button and Back are its own, and the press that opens it; a button it took stays away
           from the game until let go (else the game would see it pressed when given back) */
        static uint32_t raw_was, taken;
        const uint32_t raw = *buttons, down = raw & ~raw_was;
        raw_was = raw;
        taken &= raw;
        if (ami_on.load()) {
            if (down & A) ami_ask.store(Ami::Switch);
            else if (down & B) ami_ask.store(Ami::Leave);
            taken |= raw & (A | B);
        } else if (ami_ready.load() && (down & A) && !lm_overlay_visible()) {
            ami_ask.store(Ami::Open);
            taken |= A;
        }
        *buttons &= ~taken;
    }
    {   // the gallery's box not drawn: its A, pressed for the player (4 VBlanks, again after 1.5 s if it is still there)
        static int calls;
        if (tip_waiting.load()) { *buttons = (*buttons & ~A) | (calls % 90 < 4 ? A : 0u); calls++; }
        else calls = 0;
    }
    const bool flat = std::abs(*cx) < 90 && std::abs(*cy) < 90;
    const uint32_t stick = flat ? 0 : std::abs(*cx) > std::abs(*cy) ? (*cx > 0 ? Right : Left) : (*cy > 0 ? Up : Down);
    const uint32_t now = *buttons | (gbh_page.load() == 0 ? 0 : stick);
    uint32_t pressed = now & ~was;
    const uint32_t pad = now & (Up | Down | Left | Right);
    if (pad && pad == (was & (Up | Down | Left | Right))) { if (++repeat >= 24) { repeat = 18; pressed |= pad; } } else repeat = 0;
    was = now;
    static int sx, sy; static bool dragging;
    if (pressed & Gbh && !lm_overlay_visible()) {
        if (phone_up.load() && !want_open.load()) {   // a call: answered
            std::lock_guard<std::mutex> hold(targets_lock);
            if (const Target* t = Named(targets, Hash("B_Call_00"))) Tap(*t);
            else Tap({160.f, 112.f, 0.f, 0.f, 0, 0});
        } else if (gbh_page.load() >= 0) want_open.store(!want_open.load());
    }
    if (want_open.load()) {
        std::vector<Target> all;
        { std::lock_guard<std::mutex> hold(targets_lock); all = targets; }
        const uint32_t f = focus.load();
        const Target* on = nullptr;
        for (const Target& t : all) if (t.pane == f && t.name != TabButton) on = &t;
        const Target* close = Named(all, CloseButton);
        dialog_up.store(close != nullptr, std::memory_order_relaxed);
        zoomed.store(page_is_map() && Named(all, MapArea) && !Near(all, PlainButton, 40.f, 81.f, 16.f), std::memory_order_relaxed);
        const int page = gbh_page.load();
        if (pressed & B) { if (close) Tap(*close); else want_open.store(false); }
        if (pressed & (Zl | Zr | L | R) && !close) {   // the next page: its tab
            const int to = (page == 0 ? 1 : page == 1 ? 0 : 2) + (pressed & (Zr | R) ? 1 : -1);   // (the tabs' order: items, map, ghosts)
            if (const Target* t = Near(all, TabButton, 65.f + 95.f * static_cast<float>((to + 3) % 3), 207.f, 30.f)) Tap(*t);
            focus.store(0);
        }
        if (page == 0 && !close) {
            if (pressed & Up) if (const Target* t = Near(all, PlainButton, 40.f, 81.f, 16.f)) Tap(*t);
            if (pressed & Down) if (const Target* t = Near(all, PlainButton, 40.f, 145.f, 16.f)) Tap(*t);
            if (pressed & (A | X_)) if (const Target* t = Near(all, PlainButton, 284.f, 114.f, 20.f)) Tap(*t);
            // the zoomed map: the stick drags it
            const Target* map = Named(all, MapArea);
            if (map && (std::abs(*cx) > 30 || std::abs(*cy) > 30)) {
                if (!dragging) { dragging = true; sx = static_cast<int>(map->x); sy = static_cast<int>(map->y); }
                else { sx -= *cx / 40; sy += *cy / 40; }
                if (std::abs(sx - static_cast<int>(map->x)) > 60 || std::abs(sy - static_cast<int>(map->y)) > 45) dragging = false;   // (lifted, and again from the middle)
                else { *buttons = 0; *cx = *cy = 0; *x = sx; *y = sy; return 1; }
            } else dragging = false;
        } else {
            if (const uint32_t d = pressed & (Up | Down | Left | Right))
                if (const Target* t = Next(all, on, d & Right ? 1 : d & Left ? -1 : 0, d & Down ? 1 : d & Up ? -1 : 0)) { focus.store(t->pane); on = t; }
            if (pressed & A) { if (on) Tap(*on); else if (close) Tap(*close); }
        }
        *buttons = 0; *cx = *cy = 0;
    } else {
        focus.store(0); dragging = false;
    }
    if (finger.held) { finger.held--; *x = finger.x; *y = finger.y; return 1; }
    if (finger.rest) finger.rest--;
    return 0;
}

// the mouse while the lab's amiibo list is up: its own (1), the game's touches none. A row turns its function on or off; the lab's
// Back goes back, its Confirm is the choose button
extern "C" int lm_amiibo_list_click(float wx, float wy, const float top[4], const float bottom[4], int pressed) {
    if (!ami_on.load()) return 0;
    if (!pressed || top[2] <= 0.f || top[3] <= 0.f) return 1;
    const float vx = (wx - top[0] - top[2] / 2) * 240.f / top[3], vy = (wy - top[1] - top[3] / 2) * 240.f / top[3];
    for (int i = 0; i < 4; i++) {
        const float x = P::amiibo_check_x[i].load(std::memory_order_relaxed), y = P::amiibo_check_y[i].load(std::memory_order_relaxed);
        if (P::amiibo_check_alpha[i].load(std::memory_order_relaxed) > .5f && std::fabs(vy - y) < 10.f && vx > x - 190.f && vx < x + 12.f) {
            ami_ask.store(Ami::Switch | (i + 1) << 4);
            return 1;
        }
    }
    AmiRects r;
    { std::lock_guard<std::mutex> hold(targets_lock); r = ami_rects; }
    float px = vx, py = vy;   // (3DS mode: the touch screen's point)
    if (r.touch) {
        if (!bottom || bottom[2] <= 0.f || bottom[3] <= 0.f) return 1;
        px = (wx - bottom[0]) * 320.f / bottom[2]; py = (wy - bottom[1]) * 240.f / bottom[3];
    }
    const auto in = [&](const float b[4]) { return r.on && px >= b[0] && px < b[0] + b[2] && py >= b[1] && py < b[1] + b[3]; };
    if (in(r.back)) ami_ask.store(Ami::Leave);
    else if (in(r.confirm)) ami_ask.store(Ami::Switch);
    return 1;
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
