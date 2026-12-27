// Copyright 2026 Polterscreen
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <ctime>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <span>
#include <utility>
#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_vulkan.h>
#ifdef LM_OPENGL
#include <backends/imgui_impl_opengl3.h>
#endif
#include "common/logging/log.h"
#include "lm/button_glyphs.h"
#include "lm/cheats.h"
#include "lm/frame_rate.h"
#include "lm/overlay.h"
#include "lm/presentation.h"
#include "lm/retroach.h"
#include "lm/boos.h"

namespace LM {
namespace {

double Now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

struct LoaderData {
    VkInstance instance;
    PFN_vkGetInstanceProcAddr get_instance_proc_addr;
};

PFN_vkVoidFunction LoadVulkanFunction(const char* name, void* user_data) {
    const auto* data = static_cast<const LoaderData*>(user_data);
    return data->get_instance_proc_addr(data->instance, name);
}

void CheckResult(VkResult result) {
    if (result != VK_SUCCESS) {
        LOG_ERROR(Frontend, "Settings overlay Vulkan error {}", static_cast<int>(result));
    }
}

/// The menu's look, after Luigi's Mansion's own menus (its file select and its options: deep violet night panels, buttons with
/// a lavender rim, pale text): a dark violet panel with rounded corners and a soft lavender edge, lavender for headings, lines
/// and what is on, the flashlight's yellow marking what is chosen or focused, and switches for the on/off rows. Every color
/// here is multiplied by `alpha`: the menu fades in (DrawMenu).
namespace Theme {
constexpr ImU32 Accent = IM_COL32(176, 156, 246, 255);  // the rim of the game's buttons
constexpr ImU32 Chosen = IM_COL32(255, 216, 92, 255);   // what is chosen: the flashlight's light
constexpr ImU32 TextDim = IM_COL32(206, 200, 238, 255); // its pale text
constexpr ImU32 PanelTop = IM_COL32(46, 28, 92, 255);   // its night (opaque: in HDR the game behind is far brighter than a glass)
constexpr ImU32 PanelBottom = IM_COL32(15, 11, 42, 255);
ImFont* body_font = nullptr;    // the text's (Overlay::LoadFonts)
ImFont* title_font = nullptr;   // the UI font again at twice the size: the header's

ImU32 Fade(ImU32 col, float alpha) {
    const float a = static_cast<float>((col >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(alpha, 0.f, 1.f);
    return (col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a + .5f) << IM_COL32_A_SHIFT);
}
/// The six corners of a box from `a` to `b` with its top-left and bottom-right corners cut by `cut`.
void ChamferPoints(ImVec2 a, ImVec2 b, float cut, ImVec2 out[6]) {
    cut = std::min(cut, std::min(b.x - a.x, b.y - a.y) * .5f);
    out[0] = {a.x + cut, a.y};
    out[1] = {b.x, a.y};
    out[2] = {b.x, b.y - cut};
    out[3] = {b.x - cut, b.y};
    out[4] = {a.x, b.y};
    out[5] = {a.x, a.y + cut};
}
/// A panel of that shape: a vertical gradient, an edge with a soft glow outside it.
void Panel(ImDrawList* draw, ImVec2 a, ImVec2 b, float cut, ImU32 top, ImU32 bottom, ImU32 edge, float thickness) {
    if (b.x - a.x < 2.f || b.y - a.y < 2.f) return;
    const float r = std::min(cut * .7f, std::min(b.x - a.x, b.y - a.y) * .5f);   // rounded, as the game's menus are
    const int start = draw->VtxBuffer.Size;
    draw->AddRectFilled(a, b, top, r);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, start, draw->VtxBuffer.Size, a, {a.x, b.y}, top, bottom);
    for (int i = 3; i >= 1; --i) {   // a soft glow: wider and fainter outward
        const float o = thickness * 1.2f * static_cast<float>(i);
        draw->AddRect({a.x - o, a.y - o}, {b.x + o, b.y + o}, Fade(edge, .06f * static_cast<float>(4 - i)), r + o, 0, thickness * 1.5f);
    }
    draw->AddRect(a, b, edge, r, 0, thickness * 1.6f);
}
/// Horizontal lines every `step` pixels inside such a panel: the visor's scan lines.
void Scanlines(ImDrawList* draw, ImVec2 a, ImVec2 b, float cut, float step, ImU32 col) {
    step = std::max(2.f, step);
    for (float y = std::floor(a.y) + .5f; y < b.y; y += step) {
        const float l = a.x + std::max(0.f, cut - (y - a.y)), r = b.x - std::max(0.f, cut - (b.y - y));
        if (r > l) draw->AddLine({l, y}, {r, y}, col, 1.f);
    }
}
/// L-shaped brackets just outside the panel's whole corners (top right, bottom left).
void CornerBrackets(ImDrawList* draw, ImVec2 a, ImVec2 b, float length, ImU32 col, float thickness) {
    const float o = thickness * 2.5f;
    const ImVec2 tr[3] = {{b.x - length, a.y - o}, {b.x + o, a.y - o}, {b.x + o, a.y + length}};
    const ImVec2 bl[3] = {{a.x - o, b.y - length}, {a.x - o, b.y + o}, {a.x + length, b.y + o}};
    draw->AddPolyline(tr, 3, col, ImDrawFlags_None, thickness);
    draw->AddPolyline(bl, 3, col, ImDrawFlags_None, thickness);
}
/// The one of the two fonts nearest above `px`: small capitals from the header's larger letters came out soft.
ImFont* Pick(ImFont* font, float px) {
    if (!font) font = ImGui::GetFont();
    return font == title_font && body_font && px <= body_font->FontSize ? body_font : font;
}
/// Text `px` high with `tracking` pixels between letters, its left middle at `pos`; a `glow` haloes it. Its width.
float Text(ImDrawList* draw, ImFont* font, float px, ImVec2 pos, ImU32 col, const char* text, float tracking,
           ImU32 glow = 0) {
    font = Pick(font, px);
    const float h = font->CalcTextSizeA(px, FLT_MAX, 0.f, "A").y;
    const auto run = [&](ImVec2 at, ImU32 c) {
        float x = at.x;
        for (const char* p = text; *p; ++p) {
            draw->AddText(font, px, {std::floor(x + .5f), std::floor(at.y - h * .5f + .5f)}, c, p, p + 1);
            x += font->CalcTextSizeA(px, FLT_MAX, 0.f, p, p + 1).x + tracking;
        }
        return x - tracking - at.x;
    };
    if (glow) {
        const float r = std::max(1.f, px * .07f);
        for (int i = 0; i < 8; ++i) {
            const float t = static_cast<float>(i) * .7854f;
            run({pos.x + std::cos(t) * r, pos.y + std::sin(t) * r}, glow);
        }
    }
    return run(pos, col);
}
/// The width Text would draw.
float Measure(ImFont* font, float px, const char* text, float tracking) {
    font = Pick(font, px);
    float w = 0.f;
    for (const char* p = text; *p; ++p) w += font->CalcTextSizeA(px, FLT_MAX, 0.f, p, p + 1).x + (p[1] ? tracking : 0.f);
    return w;
}
/// A line fading out to both ends, `y` high, from `x0` to `x1`.
void Rule(ImDrawList* draw, float x0, float x1, float y, ImU32 col) {
    const float mid = (x0 + x1) * .5f;
    const ImU32 clear = Fade(col, 0.f);
    draw->AddRectFilledMultiColor({x0, y}, {mid, y + 1.f}, clear, col, col, clear);
    draw->AddRectFilledMultiColor({mid, y}, {x1, y + 1.f}, col, clear, clear, col);
}
} // namespace Theme

/// The menu's ImGui colors, in Theme's scheme: dark glass, accent lines, chosen for what is chosen or focused.
void ApplyStyle() {
    ImGui::StyleColorsDark();
    auto& style = ImGui::GetStyle();
    style.WindowRounding = 0.f;   // (the menu draws its own panel: Theme::Panel)
    style.ChildRounding = 0.f;
    style.FrameRounding = 2.f;
    style.PopupRounding = 2.f;
    style.GrabRounding = 2.f;
    style.ScrollbarRounding = 2.f;
    style.TabRounding = 0.f;
    style.WindowBorderSize = 0.f;
    style.FrameBorderSize = 0.f;
    style.PopupBorderSize = 1.f;
    style.TabBarBorderSize = 1.f;
    style.TabBarOverlineSize = 2.f;
    style.WindowPadding = {26.f, 18.f};
    style.FramePadding = {12.f, 7.f};
    style.ItemSpacing = {10.f, 9.f};
    style.ItemInnerSpacing = {10.f, 6.f};
    style.ScrollbarSize = 10.f;
    style.GrabMinSize = 14.f;
    auto* c = style.Colors;
    const ImVec4 accent{0.69f, .61f, .96f, 1.f}, chosen{1.f, .85f, .36f, 1.f};   // (the theme's yellow and red: Theme)
    const auto a = [](ImVec4 v, float alpha) { v.w = alpha; return v; };
    c[ImGuiCol_Text] = {.96f, .95f, 1.f, 1.f};
    c[ImGuiCol_TextDisabled] = {.70f, .67f, .86f, 1.f};
    c[ImGuiCol_WindowBg] = {0.f, 0.f, 0.f, 0.f};
    c[ImGuiCol_ChildBg] = {0.f, 0.f, 0.f, 0.f};
    c[ImGuiCol_PopupBg] = {.10f, .07f, .24f, 1.f};
    c[ImGuiCol_Border] = a(accent, .45f);
    c[ImGuiCol_BorderShadow] = {0.f, 0.f, 0.f, 0.f};
    c[ImGuiCol_FrameBg] = {.21f, .16f, .42f, .85f};
    c[ImGuiCol_FrameBgHovered] = a(accent, .25f);
    c[ImGuiCol_FrameBgActive] = a(accent, .40f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = {.15f, .10f, .32f, 1.f};
    c[ImGuiCol_ScrollbarBg] = {.06f, .04f, .16f, .40f};
    c[ImGuiCol_ScrollbarGrab] = a(accent, .30f);
    c[ImGuiCol_ScrollbarGrabHovered] = a(accent, .50f);
    c[ImGuiCol_ScrollbarGrabActive] = a(accent, .70f);
    c[ImGuiCol_CheckMark] = chosen;
    c[ImGuiCol_SliderGrab] = a(accent, .80f);
    c[ImGuiCol_SliderGrabActive] = chosen;
    c[ImGuiCol_Button] = {.27f, .20f, .54f, .90f};
    c[ImGuiCol_ButtonHovered] = a(accent, .40f);
    c[ImGuiCol_ButtonActive] = a(chosen, .70f);
    c[ImGuiCol_Header] = a(accent, .22f);
    c[ImGuiCol_HeaderHovered] = a(accent, .38f);
    c[ImGuiCol_HeaderActive] = a(accent, .55f);
    c[ImGuiCol_Separator] = a(accent, .35f);
    c[ImGuiCol_Tab] = {0.f, 0.f, 0.f, 0.f};
    c[ImGuiCol_TabHovered] = a(accent, .22f);
    c[ImGuiCol_TabSelected] = a(accent, .14f);
    c[ImGuiCol_TabSelectedOverline] = chosen;
    c[ImGuiCol_TabDimmed] = {0.f, 0.f, 0.f, 0.f};
    c[ImGuiCol_TabDimmedSelected] = a(accent, .10f);
    c[ImGuiCol_TabDimmedSelectedOverline] = a(chosen, .6f);
    c[ImGuiCol_NavCursor] = chosen;
    c[ImGuiCol_PlotHistogram] = accent;   // the launcher's build progress
    c[ImGuiCol_TextSelectedBg] = a(accent, .35f);
    c[ImGuiCol_ModalWindowDimBg] = {.02f, .01f, .08f, .60f};
}

/// A switch in place of a checkbox (the menu's on/off rows), as ImGui::Checkbox is called: a pill whose knob slides
/// right and lights it accent when on; text before a "##" follows it, wrapped to the width there is.
bool OnOff(const char* label, bool* value) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiID id = window->GetID(label);
    const float h = ImGui::GetFrameHeight(), w = h * 1.75f;
    const ImVec2 pos = window->DC.CursorPos;
    const char* label_end = ImGui::FindRenderedTextEnd(label);
    const float wrap = std::max(1.f, ImGui::GetContentRegionAvail().x - w - style.ItemInnerSpacing.x);
    const ImVec2 label_size = ImGui::CalcTextSize(label, label_end, false, wrap);
    const float height = std::max(h, label_size.y + style.FramePadding.y * 2.f);
    const ImRect bb(pos, {pos.x + w + (label_size.x > 0.f ? style.ItemInnerSpacing.x + label_size.x : 0.f), pos.y + height});
    ImGui::ItemSize(bb, style.FramePadding.y);
    if (!ImGui::ItemAdd(bb, id)) return false;
    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    if (pressed) {
        *value = !*value;
        ImGui::MarkItemEdited(id);
    }
    // the knob's place, eased toward on or off (kept with the switch's other state in ImGui's storage)
    float* t = ImGui::GetStateStorage()->GetFloatRef(id ^ 0x70661eu, *value ? 1.f : 0.f);
    *t += ((*value ? 1.f : 0.f) - *t) * std::min(1.f, ImGui::GetIO().DeltaTime * 16.f);
    ImDrawList* draw = window->DrawList;
    const float th = h * .64f, r = th * .5f;
    const ImVec2 a{pos.x + 1.f, pos.y + (h - th) * .5f}, b{pos.x + w - 1.f, a.y + th};
    const ImVec4 off = ImGui::GetStyleColorVec4(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    const ImVec4 on{0.69f, .61f, .96f, hovered ? .95f : .85f};
    const ImVec4 track{off.x + (on.x - off.x) * *t, off.y + (on.y - off.y) * *t, off.z + (on.z - off.z) * *t,
                       off.w + (on.w - off.w) * *t};
    draw->AddRectFilled(a, b, ImGui::GetColorU32(track), r);
    draw->AddRect(a, b, ImGui::GetColorU32({0.69f, .61f, .96f, .35f + .3f * *t}), r, 0, 1.f);
    const ImVec2 knob{a.x + r + (b.x - a.x - 2.f * r) * *t, a.y + r};
    draw->AddCircleFilled(knob, r - 2.5f, ImGui::GetColorU32(ImVec4{.96f + .04f * *t, .95f - .1f * *t, 1.f - .6f * *t, .85f + .15f * *t}));
    ImGui::RenderNavCursor(bb, id);
    if (label_size.x > 0.f) {
        ImGui::RenderTextWrapped({pos.x + w + style.ItemInnerSpacing.x, pos.y + style.FramePadding.y}, label, label_end, wrap);
    }
    return pressed;
}

#ifdef LM_NATIVE
extern "C" void dsp_levels(float peak[2], float rms[2]);   // runtime/dsp.c: the sound going out since the last look
/// Under the Volume slider, while the game runs: what its sound is doing now (2026-12-22, the user: "add a volume meter in the
/// menu"). The left and right channels as heard (after the volume), each a bar to its loudness (RMS: up at once, down at 1.5
/// of the scale a second) with a mark at its loudest of the last 1.5 s, from -48 dB at the left to 0 at the right: the
/// theme's accent, its yellow from -6 dB. It sits under the slider, as wide as it.
void VolumeMeter() {
    static float level[2], hold[2], held[2];
    float peak[2], rms[2];
    dsp_levels(peak, rms);
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.f, .1f);
    const auto scale = [](float v) { return v > 1e-5f ? std::clamp(1.f + 20.f * std::log10(v) / 48.f, 0.f, 1.f) : 0.f; };
    for (int c = 0; c < 2; c++) {
        const float r = scale(rms[c]), p = scale(peak[c]);
        level[c] = r >= level[c] ? r : std::max(r, level[c] - dt * 1.5f);
        if (p >= hold[c]) { hold[c] = p; held[c] = 1.5f; }
        else if ((held[c] -= dt) <= 0.f) hold[c] = std::max(p, hold[c] - dt * .8f);
    }
    const float x0 = ImGui::GetItemRectMin().x, x1 = ImGui::GetItemRectMax().x;
    const float bar = std::max(4.f, ImGui::GetFontSize() * .28f), gap = bar * .6f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float y0 = at.y - ImGui::GetStyle().ItemSpacing.y * .4f;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec4 accent{0.69f, .61f, .96f, .9f}, yellow{1.f, .85f, .36f, 1.f};
    const float loud = 1.f - 6.f / 48.f;   // (-6 dB)
    for (int c = 0; c < 2; c++) {
        const float y = y0 + c * (bar + gap), w = x1 - x0;
        draw->AddRectFilled({x0, y}, {x1, y + bar}, ImGui::GetColorU32(ImGuiCol_FrameBg), bar * .5f);
        const float fill = level[c] * w, split = loud * w;
        if (fill > 0.f) draw->AddRectFilled({x0, y}, {x0 + std::min(fill, split), y + bar}, ImGui::GetColorU32(accent), bar * .5f);
        if (fill > split) draw->AddRectFilled({x0 + split, y}, {x0 + fill, y + bar}, ImGui::GetColorU32(yellow), bar * .5f);
        if (hold[c] > 0.f) {
            const float hx = x0 + hold[c] * w;
            draw->AddRectFilled({hx - 1.5f, y}, {hx + 1.5f, y + bar}, ImGui::GetColorU32(hold[c] >= loud ? yellow : ImVec4{.96f, .95f, 1.f, .9f}));
        }
    }
    ImGui::Dummy({0.f, 2.f * bar + gap - ImGui::GetStyle().ItemSpacing.y * .4f});
}
#endif

/// A heading inside a page: its title in small spaced capitals, a rule running on to the right edge.
void Section(const char* title) {
    const float px = ImGui::GetFontSize() * .72f, tracking = px * .18f, h = ImGui::GetFontSize() * 1.6f;
    if (ImGui::GetCursorPosY() > ImGui::GetStyle().ItemSpacing.y * 2.f) ImGui::Dummy({0.f, ImGui::GetFontSize() * .35f});
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float right = at.x + ImGui::GetContentRegionAvail().x, mid = at.y + h * .5f;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float w = Theme::Text(draw, Theme::title_font, px, {at.x, mid}, ImGui::GetColorU32(ImVec4{0.69f, .61f, .96f, .9f}), title, tracking);
    const ImU32 line = ImGui::GetColorU32(ImVec4{0.69f, .61f, .96f, .35f}), clear = ImGui::GetColorU32(ImVec4{0.69f, .61f, .96f, 0.f});
    draw->AddRectFilledMultiColor({at.x + w + px, mid}, {right, mid + 1.f}, line, clear, clear, line);   // fading out to the right
    ImGui::Dummy({0.f, h});
}

/// The menu's card for the chosen row (DrawMenu, on a view wide enough for it): a row's notes go there instead of under it,
/// those of the row the pad or keyboard is on (the mouse's while it is used), with the row's label over them. A note that
/// follows no row (a page's own words, under a heading or a line of text) stays where it is.
struct NoteCard {
    bool on = false;
    ImGuiID item = 0;            // the row the card shows, this frame
    std::string title, text;
    std::string row_label;       // the last row's label (Label), and the top of its line in the view
    float row_y = -1.f;
    std::vector<std::pair<float, std::string>> labels;   // every row's this frame, by that line (for a row without a note)
} note_card;

/// A row's label, wrapped before `column` (window local) so no font runs it under the row's
/// control, which follows at `column`.
void Label(const char* text, float column) {
    note_card.row_label = text;
    note_card.row_y = ImGui::GetCursorScreenPos().y;
    if (note_card.on) note_card.labels.emplace_back(note_card.row_y, text);
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(column - ImGui::GetStyle().ItemSpacing.x);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::SameLine(column);
}

/// Explanatory text, dimmed and wrapped to the width available; with the menu's card, a row's goes on the card when that row
/// is the one chosen (NoteCard), else nowhere.
void Note(const char* text) {
    // (the item above it: a row's control; not a disabled one, which is never chosen: its note says why, under it)
    if (note_card.on && ImGui::GetItemID() != 0 && !(GImGui->LastItemData.ItemFlags & ImGuiItemFlags_Disabled)) {
        const bool chosen = GImGui->NavCursorVisible ? ImGui::IsItemFocused() : ImGui::IsItemHovered();
        if (chosen) {
            const ImGuiID id = ImGui::GetItemID();
            if (note_card.item != id) {
                note_card.item = id;
                note_card.text.clear();
                const float y0 = ImGui::GetItemRectMin().y, y1 = ImGui::GetItemRectMax().y;
                note_card.title = note_card.row_y >= y0 - 4.f && note_card.row_y <= y1 ? note_card.row_label : std::string{};
            }
            if (!note_card.text.empty()) note_card.text += "\n\n";
            note_card.text += text;
        }
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

/// The card's title for the item just drawn when it is the one chosen (a row with no label of its own: an achievement's)
void CardTitle(const char* title) {
    if (!note_card.on || ImGui::GetItemID() == 0) return;
    if (!(GImGui->NavCursorVisible ? ImGui::IsItemFocused() : ImGui::IsItemHovered())) return;
    if (note_card.item != ImGui::GetItemID()) { note_card.item = ImGui::GetItemID(); note_card.text.clear(); }
    note_card.title = title;
}

/// The height Note(text) takes, spacing included.
float NoteHeight(const char* text) {
    return ImGui::CalcTextSize(text, nullptr, false, ImGui::GetContentRegionAvail().x).y +
           ImGui::GetStyle().ItemSpacing.y;
}

/// A video preset's internal resolution, within what the menu offers.
int PresetResolution(const VideoPreset& preset, const EmulatorSettings& e) {
    return std::clamp(preset.resolution, 1, std::max(e.max_resolution, 1));
}

/// The video preset (VideoPresets) the Display tab's settings make, or -1: Custom.
int VideoPresetOf(const PlayerSettings& p, const EmulatorSettings& e) {
    for (std::size_t i = 0; i < VideoPresets.size(); ++i) {
        const auto& preset = VideoPresets[i];
        const bool rate = preset.frame_rate <= 30 ? p.frame_rate == preset.frame_rate
                                                  : p.frame_rate >= preset.frame_rate;
        // power-saving waits count only for the preset that turns them on (Minimum); the others leave them
        if (rate && e.resolution == PresetResolution(preset, e) &&
            (!e.aniso_option || e.aniso == preset.aniso) &&
            (!e.performance_options ||
             (e.fsr == preset.fsr && (!preset.power_saving || e.power_saving)))) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void ApplyVideoPreset(const VideoPreset& preset, PlayerSettings& p, EmulatorSettings& e) {
    e.resolution = PresetResolution(preset, e);
    if (e.aniso_option) {
        e.aniso = preset.aniso;
    }
    if (e.performance_options) {
        e.fsr = preset.fsr;
        e.power_saving = e.power_saving || preset.power_saving;
    }
    if (preset.frame_rate <= 30 || p.frame_rate < preset.frame_rate) {
        p.frame_rate = preset.frame_rate;
    }
}

/// What a video preset sets, for the note under the Video preset row.
std::string VideoPresetNote(const VideoPreset& preset, const EmulatorSettings& e) {
    std::string note = std::string(ResolutionNames[PresetResolution(preset, e)]) + " internal resolution";
    if (e.aniso_option) {
        const auto aniso = std::find(AnisoChoices.begin(), AnisoChoices.end(), preset.aniso);
        note += preset.aniso > 1 ? std::string(", ") + AnisoNames[aniso - AnisoChoices.begin()] +
                                       " anisotropic filtering"
                                 : ", no anisotropic filtering";
    }
    if (e.performance_options) {
        note += preset.fsr ? ", FSR 1 upscaling" : ", linear upscaling";
    }
    note += ", " + std::to_string(preset.frame_rate) + " FPS (a faster rate you chose stays)";
    if (e.performance_options && preset.power_saving) note += "; power-saving waits (below)";
    return note + ".";
}

} // namespace

PlayerSettings PlayerSettings::AsPlayed() const {
    PlayerSettings s = *this;
    if (s.aspect_4_3) {   // 4:3 mode: the 3DS's width (the player's widescreen settings kept for when it is off)
        s.widescreen = s.ultrawide = s.fill_16_10 = false;
    }
    if (!Presentation::original.load(std::memory_order_relaxed)) return s;
    // 3DS mode: the 3DS's 5:3 view at the game's own camera (the screens are video.c's, set by main.c at the start)
    s.widescreen = s.ultrawide = s.fill_16_10 = s.aspect_4_3 = false;
    s.camera_zoom = 1.f;
    return s;
}

void PlayerSettings::Publish() const {
    namespace P = Presentation;
    const PlayerSettings s = AsPlayed();
    P::widescreen = s.widescreen;
    P::ultrawide = s.ultrawide;
    P::fill_16_10 = s.fill_16_10;
    P::aspect_4_3 = s.aspect_4_3;
    /* The camera zoom is not offered any more (2026-12-22, the user: "remove things that don't apply (like camera zoom)"):
       the game's own framing, whatever an older settings file holds */
    P::zoom = 1.f;
    P::amiibo = (amiibo_luigi ? 1 : 0) | (amiibo_boo ? 2 : 0) | (amiibo_toad ? 4 : 0) | (amiibo_mario ? 8 : 0);
    P::gyro = gyro_aim ? gyro_sensitivity : 0.f;
    P::mouse = mouse_sensitivity;
    P::show_hud = s.show_hud;
    P::hud_size = s.hud_size;
    P::hud_within_16_9 = s.hud_within_16_9;
    P::map_place = s.map_place;
    P::map_size = s.map_size;
    P::map_opacity = s.map_opacity;
    P::panel_scale = s.panel_scale;
    P::menu_backdrop = s.menu_backdrop;
    P::hdr = s.hdr;
    P::hdr_peak = s.hdr_peak;
    P::hdr_paper = s.hdr_paper;
    P::fxaa = s.fxaa;
    P::smooth_packs = s.smooth_packs;
    P::gc_colors = s.gc_colors;
    P::brightness = s.brightness;
    P::contrast = s.contrast;
    P::saturation = s.saturation;
    P::stereo = s.stereo;
    P::stereo_depth = s.stereo_depth;
    P::stereo_swap = s.stereo_swap;
    FrameRate::target = s.frame_rate;
    Cheats::enabled = (s.infinite_health ? Cheats::InfiniteHealth : 0u) |
                      (s.infinite_element ? Cheats::InfiniteElement : 0u) |
                      (s.fast_walk ? Cheats::FastWalk : 0u) | (s.no_fright ? Cheats::NoFright : 0u) |
                      (s.instant_capture ? Cheats::InstantCapture : 0u) | (s.biff_swings ? Cheats::BiffSwings : 0u);
}

Overlay::Overlay() {
    context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    // The game's layout, Nintendo's: its A is the right face button (Xbox B) and chooses, its B
    // the bottom one (Xbox A) and goes back. polterscreen gives the pad's choosing button as the
    // right one (overlay_host.cpp PadKeyOf: an Xbox or PlayStation pad chooses with the bottom one).
    io.ConfigNavSwapGamepadButtons = true;
    io.ConfigNavCursorVisibleAuto = true;
    ApplyStyle();

    LoadFonts(font_size);
}

#ifdef __SWITCH__
extern "C" const void* lm_nx_font(size_t* size);   // the console's own font (native/runtime/nx.c)
#endif

/// The menu's font at `size` pixels, and at twice that for its header.
void Overlay::LoadFonts(float size) {
    auto& io = ImGui::GetIO();
    io.Fonts->Clear();
    Theme::body_font = Theme::title_font = nullptr;
    font_size = size;
#ifdef __SWITCH__
    if (std::size_t bytes = 0; const void* own = lm_nx_font(&bytes)) {   // the console's own, as in its menus
        ImFontConfig config;
        config.FontDataOwnedByAtlas = false;
        config.OversampleH = 1;
        void* const data = const_cast<void*>(own);
        Theme::body_font = io.Fonts->AddFontFromMemoryTTF(data, static_cast<int>(bytes), size, &config);
        if (Theme::body_font) Theme::title_font = io.Fonts->AddFontFromMemoryTTF(data, static_cast<int>(bytes), size * 2.f, &config);
    }
#endif
    // Bahnschrift first (Windows 10 and later), the menus' face in the other ports (Theme). Linux distributions keep the same
    // fonts in different folders: SteamOS and Arch, Debian and Ubuntu, then Fedora. Then Android, then a Mac.
    for (const char* path : {"C:/Windows/Fonts/bahnschrift.ttf",
                             "C:/Windows/Fonts/segoeui.ttf",
                             "C:/Windows/Fonts/arial.ttf",
                             "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                             "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
                             "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",
                             "/usr/share/fonts/google-noto-vf/NotoSans[wght].ttf",
                             "/usr/share/fonts/TTF/DejaVuSans.ttf",
                             "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                             "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
                             "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
                             "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
                             "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
                             "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf",
                             "/system/fonts/Roboto-Regular.ttf",
                             "/system/fonts/DroidSans.ttf",
                             "/System/Library/Fonts/Supplemental/Arial.ttf",
                             "/Library/Fonts/Arial.ttf"}) {
        if (Theme::body_font) break;
        std::error_code error;
        if (!std::filesystem::exists(path, error)) continue;
        Theme::body_font = io.Fonts->AddFontFromFileTTF(path, size);
        if (!Theme::body_font) continue;
        Theme::title_font = io.Fonts->AddFontFromFileTTF(path, size * 2.f);
    }
    if (!Theme::body_font) {
        ImFontConfig config;
        config.SizePixels = size;
        io.Fonts->AddFontDefault(&config);
    }
    check_rect = -1;   // (the game's check lives in the same texture)
    PackCheckPicture();
}

extern "C" void video_menu_queue(int take);   // video.c: the graphics queue, shared with the game's renderer

/// The fonts made again when the text's size changed (the window's or the menu's size), once it has stayed the same for a
/// moment: letters made at another size and stretched are soft (32 pixels shown at 64 on a 4K display). Between two frames.
void Overlay::FitFonts(float size) {
    if (size != font_wanted) {
        font_wanted = size;
        font_steady = 0;
    } else if (font_steady < 15) {
        ++font_steady;
    }
    if (size == font_size || (fonts_fitted && font_steady < 15)) return;
    fonts_fitted = true;
#ifdef LM_OPENGL
    if (opengl) {
        ImGui_ImplOpenGL3_DestroyFontsTexture();   // (its NewFrame makes the new one)
        LoadFonts(size);
        return;
    }
#endif
    LoadFonts(size);
    video_menu_queue(1);
    ImGui_ImplVulkan_CreateFontsTexture();   // (waits for the frames drawn with the old one)
    video_menu_queue(0);
}

Overlay::~Overlay() {
    if (context) {
        ImGui::DestroyContext(context);
    }
}

void Overlay::SetVisible(bool show) {
    if (!show && launcher_active.load()) {
        return;   // the launcher is this menu: it stays open
    }
    visible = show;
    // Input goes back to the game only once the closing button is released (InputBridge).
    if (show) {
        }
    if (!show) {
        // Persist anything changed while the menu was open.
        Act(OverlayAction::Kind::Player);
    }
}

void Overlay::ShowStartupHint() {
    hint_started = Now();
}

void Overlay::StartNamePrompt(const std::string& initial, int max_length) {
    {
        std::scoped_lock lock{mutex};
        name_text.fill(0);
        std::snprintf(name_text.data(), name_text.size(), "%s", initial.c_str());
        name_max = std::clamp(max_length, 1, static_cast<int>(name_text.size()) / 3 - 1);
    }
    name_state = 1;
    SetVisible(true);
}

int Overlay::NamePromptResult(std::string* name) {
    const int state = name_state.load();
    if (state < 2) return 0;
    {
        std::scoped_lock lock{mutex};
        if (name) *name = name_text.data();
    }
    name_state = 0;
    return state == 2 ? 1 : 2;
}

// The name box: the game's question in the menu's look, a field holding the name the game offered (typed with the
// keyboard; on a Steam Deck, Steam + X brings up Steam's keyboard), OK (Enter, A) and Cancel (Esc, B)
void Overlay::DrawNamePrompt(float scale, bool appearing) {
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 size{560.f * scale, 250.f * scale};
    ImGui::SetNextWindowPos({io.DisplaySize.x * .5f, io.DisplaySize.y * .5f}, ImGuiCond_Always, {.5f, .5f});
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::Begin("##nameprompt", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                 ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoScrollbar);
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetWindowPos(), b{a.x + size.x, a.y + size.y};
        draw->PushClipRectFullScreen();
        Theme::Panel(draw, a, b, 22.f * scale, Theme::PanelTop, Theme::PanelBottom, Theme::Fade(Theme::Accent, .75f), 1.5f * scale);
        draw->PopClipRect();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, Theme::Accent);
    ImGui::TextUnformatted("Your name");
    ImGui::PopStyleColor();
    ImGui::Spacing();
    bool ok = false, cancel = false;
    {
        std::scoped_lock lock{mutex};
        if (appearing) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        // (name_max counts letters, as the game does: an accented one or a kana takes two or three bytes)
        const auto fit = [](ImGuiInputTextCallbackData* data) {
            int at = 0, letters = 0;
            const int most = *static_cast<const int*>(data->UserData);
            while (at < data->BufTextLen) {
                if ((data->Buf[at] & 0xC0) != 0x80 && ++letters > most) { data->DeleteChars(at, data->BufTextLen - at); break; }
                at++;
            }
            return 0;
        };
        if (ImGui::InputText("##name", name_text.data(), name_text.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackEdit, fit, &name_max)) ok = true;
    }
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, Theme::TextDim);
    ImGui::TextWrapped("Up to %d letters. Enter or OK keeps it, Esc or Cancel goes back. On a Steam Deck, Steam + X opens a keyboard.", name_max);
    ImGui::PopStyleColor();
    ImGui::Spacing();
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f;
    if (ImGui::Button("OK", {half, 0.f})) ok = true;
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {-FLT_MIN, 0.f})) cancel = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight)) cancel = true;
    ImGui::End();
    if (ok || cancel) {
        {
            std::scoped_lock lock{mutex};
            if (ok && !name_text[0]) ok = false, cancel = true;   // (an empty name: as Cancel)
        }
        name_state = ok ? 2 : 3;
        visible = false;   // (as SetVisible(false), without saving settings: nothing of them changed)
    }
}

void Overlay::SetAmiibo(int mask) {
    {
        std::scoped_lock lock{mutex};
        player.amiibo_luigi = (mask & 1) != 0; player.amiibo_boo = (mask & 2) != 0;
        player.amiibo_toad = (mask & 4) != 0; player.amiibo_mario = (mask & 8) != 0;
        player.Publish();
    }
    Act(OverlayAction::Kind::Player);   // (saved: the host's)
}

void Overlay::SetCheckPicture(int width, int height, std::vector<std::uint8_t> rgba) {
    if (width <= 0 || height <= 0 || rgba.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u) return;
    check_w = width; check_h = height;
    check_rgba = std::move(rgba);
}

// The game's check into the font's texture (ImGui's own rectangle there), before the renderer makes it
void Overlay::PackCheckPicture() {
    if (check_rgba.empty() || check_rect >= 0) return;
    ImGuiIO& io = ImGui::GetIO();
    const int id = io.Fonts->AddCustomRectRegular(check_w, check_h);
    io.Fonts->Build();
    unsigned char* pixels = nullptr;
    int tw = 0, th = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &tw, &th);
    const ImFontAtlasCustomRect* r = io.Fonts->GetCustomRectByIndex(id);
    if (!pixels || !r || !r->IsPacked()) return;
    for (int y = 0; y < check_h; y++)
        std::memcpy(pixels + (static_cast<std::size_t>(r->Y + y) * static_cast<std::size_t>(tw) + r->X) * 4u,
                    check_rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(check_w) * 4u, static_cast<std::size_t>(check_w) * 4u);
    ImVec2 uv0, uv1;
    io.Fonts->CalcCustomRectUV(r, &uv0, &uv1);
    check_uv[0] = uv0.x; check_uv[1] = uv0.y; check_uv[2] = uv1.x; check_uv[3] = uv1.y;
    check_rect = id;
}

void Overlay::SetEmulatorSettings(const EmulatorSettings& settings) {
    std::scoped_lock lock{mutex};
    emulator = settings;
}

void Overlay::SetPlayerSettings(const PlayerSettings& settings) {
    std::scoped_lock lock{mutex};
    player = settings;
    player.Publish();
}

PlayerSettings Overlay::GetPlayerSettings() {
    std::scoped_lock lock{mutex};
    return player;
}

void Overlay::Push(const Event& event) {
    std::scoped_lock lock{mutex};
    events.push_back(event);
}

void Overlay::Key(int key, bool down) {
    Push({Event::Type::Key, key, down, 0.f, 0.f});
}

void Overlay::Analog(int key, bool down, float value) {
    Push({Event::Type::Analog, key, down, value, 0.f});
}

void Overlay::MousePosition(float x, float y) {
    Push({Event::Type::Position, 0, false, x, y});
}

void Overlay::MouseButton(int button, bool down) {
    Push({Event::Type::Button, button, down, 0.f, 0.f});
}

void Overlay::MouseWheel(float delta) {
    Push({Event::Type::Wheel, 0, false, 0.f, delta});
}

void Overlay::Text(const char* utf8) {
    std::scoped_lock lock{mutex};
    while (utf8 && *utf8) {
        unsigned int c = 0;
        const int n = ImTextCharFromUtf8(&c, utf8, nullptr);
        if (n <= 0) break;
        utf8 += n;
        events.push_back({Event::Type::Text, static_cast<int>(c), false, 0.f, 0.f});
    }
}

std::vector<OverlayAction> Overlay::TakeActions() {
    std::scoped_lock lock{mutex};
    return std::exchange(actions, {});
}

void Overlay::Act(OverlayAction::Kind kind, int value, std::string text) {
    std::scoped_lock lock{mutex};
    actions.push_back({kind, emulator, value, std::move(text)});
}

void Overlay::SetLauncher(const LauncherSnapshot& snapshot) {
    {
        std::scoped_lock lock{mutex};
        launcher = snapshot;
    }
    launcher_active = snapshot.active;
    if (snapshot.active) {
        visible = true;
    }
}

void Overlay::SetControls(const ControlsSnapshot& snapshot) {
    std::scoped_lock lock{mutex};
    controls = snapshot;
}

void Overlay::SetMods(const ModsSnapshot& snapshot) {
    std::scoped_lock lock{mutex};
    mods = snapshot;
}

void Overlay::PlayerChanged(bool layout) {
    std::scoped_lock lock{mutex};
    player.Publish();
    if (layout) {
        actions.push_back({OverlayAction::Kind::Layout, emulator});
    }
}

void Overlay::EmulatorChanged() {
    std::scoped_lock lock{mutex};
    actions.push_back({OverlayAction::Kind::Emulator, emulator});
}

void Overlay::Init(const OverlayHook::VulkanContext& vulkan) {
    ImGui::SetCurrentContext(context);
    LoaderData loader{vulkan.instance, vulkan.get_instance_proc_addr};
    if (!ImGui_ImplVulkan_LoadFunctions(vulkan.api_version, LoadVulkanFunction, &loader)) {
        LOG_ERROR(Frontend, "Settings overlay: Vulkan functions unavailable");
        return;
    }
    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = vulkan.api_version;
    info.Instance = vulkan.instance;
    info.PhysicalDevice = vulkan.physical_device;
    info.Device = vulkan.device;
    info.QueueFamily = vulkan.queue_family;
    info.Queue = vulkan.queue;
    info.RenderPass = vulkan.render_pass;
    if (!vulkan.render_pass) {
        // polterscreen draws its presentation with dynamic rendering
        info.UseDynamicRendering = true;
        info.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
        info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
        info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &vulkan.color_format;
    }
    info.MinImageCount = 2;
    // One spare vertex buffer set beyond the frames the presenter keeps in flight.
    info.ImageCount = std::max(3u, vulkan.image_count + 1);
    info.DescriptorPoolSize = 8;
    info.CheckVkResultFn = CheckResult;
    if (!ImGui_ImplVulkan_Init(&info)) {
        LOG_ERROR(Frontend, "Settings overlay: initialization failed");
        return;
    }
    PackCheckPicture();
    {
        // Upload the font now; NewFrame would otherwise submit from inside command recording.
        std::scoped_lock lock{*vulkan.queue_mutex};
        ImGui_ImplVulkan_CreateFontsTexture();
    }
    backend_ready = true;
    previous_time = Now();
}

void Overlay::InitOpenGL() {
#ifdef LM_OPENGL
    ImGui::SetCurrentContext(context);
    PackCheckPicture();
    if (!ImGui_ImplOpenGL3_Init("#version 330 core")) {
        LOG_ERROR(Frontend, "Settings overlay: OpenGL initialization failed");
        return;
    }
    opengl = true;
    backend_ready = true;
    previous_time = Now();
#endif
}

void Overlay::Shutdown() {
    if (!backend_ready) {
        return;
    }
    ImGui::SetCurrentContext(context);
#ifdef LM_OPENGL
    if (opengl) {
        ImGui_ImplOpenGL3_Shutdown();
        opengl = backend_ready = false;
        return;
    }
#endif
    ImGui_ImplVulkan_Shutdown();
    backend_ready = false;
}

void Overlay::Draw(VkCommandBuffer command, std::uint32_t width, std::uint32_t height) {
    if (!backend_ready || opengl) {
        return;
    }
    BuildFrame(width, height, ImGui_ImplVulkan_NewFrame);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), command);
}

void Overlay::DrawOpenGL(std::uint32_t width, std::uint32_t height) {
#ifdef LM_OPENGL
    if (!backend_ready || !opengl) {
        return;
    }
    BuildFrame(width, height, ImGui_ImplOpenGL3_NewFrame);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
#else
    (void)width;
    (void)height;
#endif
}

/// Over the dark screen while the renderer builds its saved shaders again (native/runtime/pica_vk.c: once after an update whose
/// shaders changed, or a driver update; up to two minutes on a Steam Deck), how far it is
extern "C" int pica_vk_preload_progress(int* done, int* all);
#if defined(LM_NATIVE) && !defined(__ANDROID__)
extern "C" int lm_discord_configured(void);   // runtime/lm/discord.cpp: a Discord application in this build
#endif
static void DrawShaderBuild(float scale, float width, float height) {
    int done = 0, all = 0;
    if (!pica_vk_preload_progress(&done, &all) || all <= 0) return;
    const float part = std::clamp(static_cast<float>(done) / static_cast<float>(all), 0.f, 1.f);
    auto* draw = ImGui::GetForegroundDrawList();
    ImFont* font = ImGui::GetFont();
    ImFont* big = Theme::title_font ? Theme::title_font : font;
    const float w = std::min(width * .8f, 520.f * scale), pad = 22.f * scale, head = 20.f * scale, num = 44.f * scale, small = 15.f * scale;
    const float bar = 14.f * scale, h = pad * 2.f + head + num + bar + small * 2.f + 26.f * scale;
    const ImVec2 a{(width - w) * .5f, (height - h) * .5f}, b{a.x + w, a.y + h};
    Theme::Panel(draw, a, b, 14.f * scale, Theme::PanelTop, Theme::PanelBottom, Theme::Accent, std::max(1.f, scale));
    const auto centered = [&](ImFont* f, float size, float y, ImU32 color, const char* s) {
        const ImVec2 t = f->CalcTextSizeA(size, FLT_MAX, 0.f, s);
        draw->AddText(f, size, {(width - t.x) * .5f, y}, color, s);
    };
    float y = a.y + pad;
    centered(big, head, y, Theme::Accent, "PREPARING SHADERS");
    y += head + 4.f * scale;
    char pct[16];
    std::snprintf(pct, sizeof pct, "%d%%", static_cast<int>(part * 100.f));
    centered(big, num, y, Theme::TextDim, pct);
    y += num + 8.f * scale;
    const ImVec2 ba{a.x + pad, y}, bb{b.x - pad, y + bar};
    draw->AddRectFilled(ba, bb, IM_COL32(18, 10, 5, 255), bar * .5f);
    if (part > 0.f) draw->AddRectFilled(ba, {ba.x + std::max(bar, (bb.x - ba.x) * part), bb.y}, Theme::Accent, bar * .5f);
    draw->AddRect(ba, bb, Theme::Fade(Theme::Accent, .55f), bar * .5f, 0, std::max(1.f, scale));
    y += bar + 10.f * scale;
    centered(font, small, y, Theme::Fade(Theme::TextDim, .85f), "Only the first time after an update or a driver update.");
    centered(font, small, y + small + 2.f * scale, Theme::Fade(Theme::TextDim, .85f), "The game starts as soon as this is done.");
}

void Overlay::BuildFrame(std::uint32_t width, std::uint32_t height, void (*new_frame)()) {
    ImGui::SetCurrentContext(context);
    auto& io = ImGui::GetIO();
    io.DisplaySize = {static_cast<float>(width), static_cast<float>(height)};
    const double now = Now();
    io.DeltaTime = static_cast<float>(std::clamp(now - previous_time, 1e-5, .25));
    previous_time = now;

    // The game's own frames: the display refreshes at least twice per frame at 30 FPS.
    const std::uint64_t frames = FrameRate::game_frames.load(std::memory_order_relaxed);
    if (now - fps_started >= 1.0) {
        fps = static_cast<float>(static_cast<double>(frames - fps_frames) / (now - fps_started));
        fps_frames = frames;
        fps_started = now;
    }

    const bool show = visible.load();
    bool pad_pressed = false;   // a controller's button down since the last frame
    {
        std::scoped_lock lock{mutex};
        for (const auto& event : events) {
            switch (event.type) {
            case Event::Type::Key:
                io.AddKeyEvent(static_cast<ImGuiKey>(event.code), event.down);
                pad_pressed |= event.down && event.code >= ImGuiKey_GamepadStart && event.code <= ImGuiKey_GamepadR3;
                break;
            case Event::Type::Analog:
                io.AddKeyAnalogEvent(static_cast<ImGuiKey>(event.code), event.down, event.x);
                break;
            case Event::Type::Position:
                io.AddMousePosEvent(event.x, event.y);
                break;
            case Event::Type::Button:
                io.AddMouseButtonEvent(event.code, event.down);
                break;
            case Event::Type::Wheel:
                io.AddMouseWheelEvent(0.f, event.y);
                break;
            case Event::Type::Text:
                io.AddInputCharacter(static_cast<unsigned int>(event.code));
                break;
            }
        }
        events.clear();
    }
    if (!show) {
        io.ClearInputKeys();
        io.AddMouseButtonEvent(0, false);
    }

    // Sizes follow the view: designed at 1080p, scaled by the menu size setting, and small enough
    // for the 780 x 700 menu to fit in the view with a margin.
    const float scale =
        std::min(std::clamp(static_cast<float>(height) / 1080.f, .6f, 3.f) *
                     GetPlayerSettings().menu_scale,
                 std::min(static_cast<float>(width) / (SwitchMenu() ? 1140.f : 820.f), static_cast<float>(height) / 740.f));
    static const ImGuiStyle base_style = ImGui::GetStyle();
    ImGui::GetStyle() = base_style;
    ImGui::GetStyle().ScaleAllSizes(scale);
    // whole pixels, the size the fonts are made at: each letter is shown as it was drawn (past 96, an 8K display, they are stretched)
    const float text = std::round(24.f * scale);
    FitFonts(std::min(text, 96.f));
    io.FontGlobalScale = text / font_size;

    // A controller's press shows the focus and acts at once: after the mouse moved over the menu, ImGui hid the focus
    // and took the next press only to show it again (the launcher's Play wanted A twice, 2026-12-05)
    if (pad_pressed) {
        ImGui::GetCurrentContext()->NavCursorVisible = true;
        static const bool trace = std::getenv("PWR_INPUT_TRACE") != nullptr;
        if (trace) std::fprintf(stderr, "overlay: pad press: nav id %08x, window %s, visible %d\n", ImGui::GetCurrentContext()->NavId,
                                ImGui::GetCurrentContext()->NavWindow ? ImGui::GetCurrentContext()->NavWindow->Name : "none", show);
    }
    new_frame();
    ImGui::NewFrame();
    const bool launching = launcher_active.load();   // the launcher: no game behind the menu
    int built = 0, to_build = 0;
    const bool building = !launching && pica_vk_preload_progress(&built, &to_build);   // (nothing to press while the shaders are built)
    if (!launching && !building) {
        DrawHint(scale, static_cast<float>(width), static_cast<float>(height));
        DrawFrames(static_cast<float>(width), static_cast<float>(height));
        DrawAmiiboChecks(static_cast<float>(width), static_cast<float>(height));
        if (!show) DrawCoopNotice(scale, static_cast<float>(width), static_cast<float>(height));
        // (the buttons of the Game Boy Horror's pages beside it went: 2026-12-23, the user: "turn off your helper text in
        // the game when you press select")
    }
    if (!launching) DrawShaderBuild(scale, static_cast<float>(width), static_cast<float>(height));
    if (GetPlayerSettings().show_fps && !launching) {
        DrawFps(scale, static_cast<float>(width));
    } else {
        fps_bottom = 0.f;
    }
    if (!launching) DrawAchievementToast(scale, static_cast<float>(width));
    if (show) {
        if (!was_visible) {
            ImGui::SetNextWindowFocus();
        }
        if (name_state.load() == 1) DrawNamePrompt(scale, !was_visible);
        else DrawMenu(scale, !was_visible);
    }
    was_visible = show;
    typing.store(show && ImGui::GetIO().WantTextInput);
    ImGui::Render();
}

void Overlay::DrawHint(float scale, float width, float height) {
    const double started = hint_started.load();
    if (started < 0.0) {
        return;
    }
    // Hold while the title comes up, then fade out over two seconds, as in DekUI.
    const float t = static_cast<float>(previous_time - started);
    const float fade = std::clamp((t - 7.f) / 2.f, 0.f, 1.f);
    const float alpha = 1.f - fade * fade * (3.f - 2.f * fade);
    if (alpha <= 0.f) {
        hint_started = -1.0;
        return;
    }
    const std::string hint = "F1 or Back + Start: settings";
    const char* label = hint.c_str();
    const float size = 22.f * scale;
    const ImVec2 text = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, label);
    const float pad = 10.f * scale;
    const ImVec2 pos{18.f * scale + pad, height - 18.f * scale - pad - text.y};
    auto* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled({pos.x - pad, pos.y - pad}, {pos.x + text.x + pad, pos.y + text.y + pad},
                        IM_COL32(16, 11, 40, static_cast<int>(200 * alpha)), 6.f * scale);
    draw->AddText(ImGui::GetFont(), size, pos, IM_COL32(240, 238, 255, static_cast<int>(255 * alpha)),
                  label);
    (void)width;
}

extern "C" int uds_dlp_phase(void);   // runtime/uds.c: 1 a co-op room open (Create a room), 2 Search for a room
extern "C" int uds_online_available(void);
extern "C" int uds_online_room(char* code, size_t n, int* players, int* max);

/// Online co-op's notice under the game's co-op screens (2026-12-25): while a room this copy created waits for its player,
/// its room code to give a friend; while the game searches for a room, where to type a friend's code. At the view's
/// bottom, under the game's box (E. Gadd's line is at the top), in the menu's colors.
void Overlay::DrawCoopNotice(float scale, float width, float height) {
#ifndef __SWITCH__
    const int phase = uds_dlp_phase();
    if (!phase || !uds_online_available()) return;
    const PlayerSettings& p = GetPlayerSettings();
    char line[160] = "";
    char room[8] = "";
    int players = 0, max = 0;
    if (phase == 1) {
        if (!p.online_mode || !uds_online_room(room, sizeof room, &players, &max) || players >= max) return;
        std::snprintf(line, sizeof line, "Online room code  %s", room);
    } else if (!p.online_mode) {
        std::snprintf(line, sizeof line, "Online co-op is off: turn it on in the menu (F1 or Back + Start), CO-OP > Online play.");
    } else if (p.room_code.empty()) {
        std::snprintf(line, sizeof line, "To join a friend online, type their room code in the menu (F1 or Back + Start), CO-OP > Room code.");
    } else {
        std::snprintf(line, sizeof line, "Looking for online room %s too", p.room_code.c_str());
    }
    ImFont* font = ImGui::GetFont();
    float size = (phase == 1 ? 30.f : 24.f) * scale;
    ImVec2 t = font->CalcTextSizeA(size, FLT_MAX, 0.f, line);
    if (t.x > width * .9f) { size *= width * .9f / t.x; t = font->CalcTextSizeA(size, FLT_MAX, 0.f, line); }
    const float pad = 14.f * scale, vp = 9.f * scale;
    const ImVec2 at{(width - t.x) * .5f, height - 26.f * scale - vp - t.y};
    auto* draw = ImGui::GetForegroundDrawList();
    const ImVec2 a{at.x - pad, at.y - vp}, b{at.x + t.x + pad, at.y + t.y + vp};
    const int start = draw->VtxBuffer.Size;
    draw->AddRectFilled(a, b, Theme::PanelTop, 8.f * scale);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, start, draw->VtxBuffer.Size, a, {a.x, b.y}, Theme::Fade(Theme::PanelTop, .92f),
                                                  Theme::Fade(Theme::PanelBottom, .92f));
    draw->AddRect(a, b, Theme::Fade(Theme::Accent, .85f), 8.f * scale, 0, 2.f * scale);
    if (phase == 1) {   // (the code in the flashlight's yellow, as the menu's chosen row)
        const char* code = std::strstr(line, room);
        const ImVec2 lead = font->CalcTextSizeA(size, FLT_MAX, 0.f, line, code);
        draw->AddText(font, size, at, Theme::TextDim, line, code);
        draw->AddText(font, size, {at.x + lead.x, at.y}, Theme::Chosen, code);
    } else {
        draw->AddText(font, size, at, Theme::TextDim, line);
    }
#else
    (void)scale; (void)width; (void)height;
#endif
}

extern "C" void lm_view_layout(float w, float h, float top[4]);   // runtime/lm/screen.cpp: the view in the window
extern "C" int lm_achievement_count(void);                         // runtime/lm/achievements.cpp
extern "C" int lm_achievement_info(int i, const char** title, const char** description, int* points, int* tracked, long long* when);
extern "C" int lm_achievement_toast(float* age);
extern "C" int lm_call_inset(float dst[4], float src[4]);          // runtime/lm/ui.cpp: E. Gadd's picture during a call

/// A black line around the map in the view's corner and around E. Gadd's picture there during a call, so neither just sits in
/// the scene (2026-12-23, the user: "in the minimap and when egadd appears in the top right. can you had a black line border
/// around it so it's not just sitting in space?"). Outside their edges, as their pixels are (video.c rounds the picture's to
/// whole ones), and as see-through as the map.
void Overlay::DrawFrames(float width, float height) {
    namespace P = Presentation;
    float view[4], src[4], call[4];
    lm_view_layout(width, height, view);
    const float unit = view[3] / 240.f, cx = view[0] + view[2] / 2.f, cy = view[1] + view[3] / 2.f;
    if (unit <= 0.f) return;
    const float line = std::max(2.f, std::round(1.25f * unit));
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto frame = [&](float x, float y, float w, float h, float alpha) {
        if (alpha <= .004f || w <= 0.f || h <= 0.f) return;
        const float x0 = std::floor(cx + x * unit + .5f), y0 = std::floor(cy + y * unit + .5f);
        const float x1 = x0 + std::floor(w * unit + .5f), y1 = y0 + std::floor(h * unit + .5f);
        const ImU32 black = IM_COL32(0, 0, 0, static_cast<int>(std::clamp(alpha, 0.f, 1.f) * 255.f + .5f));
        draw->AddRectFilled({x0 - line, y0 - line}, {x1 + line, y0}, black);   // (above, below, then the sides between)
        draw->AddRectFilled({x0 - line, y1}, {x1 + line, y1 + line}, black);
        draw->AddRectFilled({x0 - line, y0}, {x0, y1}, black);
        draw->AddRectFilled({x1, y0}, {x1 + line, y1}, black);
    };
    frame(P::map_frame_x.load(std::memory_order_relaxed), P::map_frame_y.load(std::memory_order_relaxed), P::map_frame_w.load(std::memory_order_relaxed),
          P::map_frame_h.load(std::memory_order_relaxed), P::map_frame_alpha.load(std::memory_order_relaxed));
    if (lm_call_inset(call, src)) frame(call[0], call[1], call[2], call[3], 1.f);
}

/* The lab's amiibo list (ui.cpp: the game's own menu, its rows the four amiibo functions): a check box at each row's end, the
   game's check in it while that function is on (the lab's achievements' I_Check_00, from the player's game files), as solid as
   its row. The box is the game's letters' look: a white rim inside their dark border (2026-12-23, the user: "there is either a
   checkbox or slider that the X confirm clicks on or off. I know for a fact the game has both checkboxes from achievements") */
extern "C" void video_top_rect(float w, float h, float out[4]);   // runtime/video.c: the top screen in the window, either layout
void Overlay::DrawAmiiboChecks(float width, float height) {
    namespace P = Presentation;
    float view[4];
    video_top_rect(width, height, view);
    const float unit = view[3] / 240.f, cx = view[0] + view[2] / 2.f, cy = view[1] + view[3] / 2.f;
    if (unit <= 0.f) return;
    const int on = P::amiibo.load(std::memory_order_relaxed);
    auto* draw = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < 4; i++) {
        const float a = std::clamp(P::amiibo_check_alpha[i].load(std::memory_order_relaxed), 0.f, 1.f);
        if (a <= .004f) continue;
        const ImVec2 c{cx + P::amiibo_check_x[i].load(std::memory_order_relaxed) * unit, cy + P::amiibo_check_y[i].load(std::memory_order_relaxed) * unit};
        const auto alpha = [&](float k) { return static_cast<int>(std::clamp(k * a, 0.f, 1.f) * 255.f + .5f); };
        const float half = 6.f * unit, round = 2.f * unit;
        const ImVec2 lo{c.x - half, c.y - half}, hi{c.x + half, c.y + half};
        draw->AddRectFilled(lo, hi, IM_COL32(10, 52, 34, alpha(.55f)), round);
        draw->AddRect(lo, hi, IM_COL32(36, 44, 58, alpha(.9f)), round, 0, 3.4f * unit);
        draw->AddRect(lo, hi, IM_COL32(255, 255, 255, alpha(1.f)), round, 0, 1.5f * unit);
        if (!(on & (1 << i))) continue;
        const float s = 9.5f * unit;   // (the check over the box, as a tick: larger, a little up and to the right)
        const ImVec2 at{c.x + 1.5f * unit, c.y - 2.f * unit};
        if (check_rect >= 0) {
            draw->AddImage(ImGui::GetIO().Fonts->TexID, {at.x - s, at.y - s}, {at.x + s, at.y + s}, {check_uv[0], check_uv[1]}, {check_uv[2], check_uv[3]}, IM_COL32(255, 255, 255, alpha(1.f)));
        } else {   // (no game files to take it from: one drawn in its colors)
            const ImVec2 p[3] = {{at.x - .55f * s, at.y + .05f * s}, {at.x - .15f * s, at.y + .5f * s}, {at.x + .6f * s, at.y - .45f * s}};
            draw->AddPolyline(p, 3, IM_COL32(20, 70, 20, alpha(1.f)), 0, .42f * s);
            draw->AddPolyline(p, 3, IM_COL32(90, 230, 60, alpha(1.f)), 0, .24f * s);
        }
    }
}

/// The launcher's backdrop, in shapes of its own: a clouded night sky with a moon, the mansion on its hill with lights that come and
/// go behind its windows, bare trees, and a flashlight's beam searching the ground; now and then, lightning.
static void DrawMansion(ImDrawList* draw, ImVec2 d, float t) {
    const float u = d.y / 100.f, cx = d.x * .5f;   // (a hundredth of the height)
    const float strike = std::fmod(t, 17.f), flash = strike < .12f ? .55f : strike > .22f && strike < .5f ? .4f * (1.f - (strike - .22f) / .28f) : 0.f;
    const auto mix = [&](int r, int g, int b) {
        const float k = flash;
        return IM_COL32(static_cast<int>(r + (190 - r) * k), static_cast<int>(g + (200 - g) * k), static_cast<int>(b + (225 - b) * k), 255);
    };
    draw->AddRectFilledMultiColor({0.f, 0.f}, d, mix(10, 22, 46), mix(16, 24, 52), mix(34, 92, 92), mix(26, 78, 84));
    const ImVec2 moon{cx + d.x * .27f, 22.f * u};
    for (int i = 8; i >= 1; --i) draw->AddCircleFilled(moon, 8.f * u + static_cast<float>(i * i) * .42f * u, IM_COL32(190, 225, 200, 7), 64);
    draw->AddCircleFilled(moon, 8.f * u, IM_COL32(236, 240, 205, 255), 64);
    draw->AddCircleFilled({moon.x - 2.6f * u, moon.y + 1.6f * u}, 1.5f * u, IM_COL32(214, 220, 184, 255), 32);
    draw->AddCircleFilled({moon.x + 2.2f * u, moon.y - 2.4f * u}, 1.1f * u, IM_COL32(218, 224, 188, 255), 32);
    for (int k = 0; k < 7; k++) {   // clouds drifting over it
        const float speed = .010f + .004f * static_cast<float>(k % 3), x = std::fmod(.17f * static_cast<float>(k) + t * speed, 1.35f) - .18f, y = 12.f + static_cast<float>(k * 37 % 29);
        for (int j = 0; j < 5; j++)
            draw->AddCircleFilled({x * d.x + (static_cast<float>(j) - 2.f) * 6.5f * u, (y + static_cast<float>(j % 2) * 1.8f) * u}, (5.5f - std::fabs(static_cast<float>(j) - 2.f) * 1.2f) * u, IM_COL32(30, 44, 74, 40), 40);
    }
    const ImU32 dark = mix(11, 14, 28), darker = mix(7, 9, 20);
    draw->AddEllipseFilled({cx, 104.f * u}, {d.x * .72f + 40.f * u, 30.f * u}, dark, 0.f, 96);   // the hill
    const float base = 80.f * u, hx = 1.75f * u, hy = 1.12f * u;   // (the house: wider than the menu's panel before it)
    const auto quad = [&](float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, ImU32 c) {
        const ImVec2 q[4] = {{cx + x0 * hx, base - y0 * hy}, {cx + x1 * hx, base - y1 * hy}, {cx + x2 * hx, base - y2 * hy}, {cx + x3 * hx, base - y3 * hy}};
        draw->AddConvexPolyFilled(q, 4, c);
    };
    // the house: two wings, the middle, steep roofs leaning a little, towers
    quad(-46, 0, -46, 24, -18, 26, -18, 0, darker);   quad(18, 0, 18, 26, 46, 24, 46, 0, darker);
    quad(-50, 23, -41, 36, -20, 38, -14, 25, darker); quad(14, 25, 20, 38, 41, 36, 50, 23, darker);
    quad(-20, 0, -20, 34, 20, 34, 20, 0, darker);     quad(-25, 33, -12, 50, 12, 50, 25, 33, darker);
    quad(-6, 46, -6, 58, 6, 58, 6, 46, darker);       draw->AddTriangleFilled({cx - 9 * hx, base - 57 * hy}, {cx + 1.5f * hx, base - 70 * hy}, {cx + 9 * hx, base - 57 * hy}, darker);
    for (const float s : {-1.f, 1.f}) {
        quad(s * 34 - 4, 30, s * 34 - 4, 44, s * 34 + 4, 44, s * 34 + 4, 30, darker);
        draw->AddTriangleFilled({cx + (s * 34 - 6) * hx, base - 43 * hy}, {cx + (s * 35) * hx, base - 58 * hy}, {cx + (s * 34 + 6) * hx, base - 43 * hy}, darker);
    }
    struct Window { float x, y, w, h; };
    static constexpr Window windows[] = {{-38, 13, 4, 6}, {-28, 13, 4, 6}, {-38, 3, 4, 6}, {-28, 3, 4, 6}, {38, 13, 4, 6}, {28, 13, 4, 6}, {38, 3, 4, 6}, {28, 3, 4, 6},
                                         {-12, 20, 5, 8}, {0, 20, 5, 8}, {12, 20, 5, 8}, {-12, 5, 5, 8}, {12, 5, 5, 8}, {0, 38, 5, 6}, {0, 50, 4, 5}, {-34, 36, 3, 4}, {34, 36, 3, 4}};
    int n = 0;
    for (const Window& w : windows) {
        const float f = static_cast<float>(n++), glow = std::clamp(.5f + .9f * std::sin(t * (.21f + .037f * std::fmod(f * 7.f, 5.f)) + f * 2.4f), 0.f, 1.f) * (.88f + .12f * std::sin(t * 9.f + f * 5.f));
        const ImVec2 a{cx + w.x * hx - w.w * .62f * u, base - (w.y + w.h) * hy}, b{cx + w.x * hx + w.w * .62f * u, base - w.y * hy};
        draw->AddRectFilled(a, b, IM_COL32(26, 32, 50, 255), w.w * .5f * u, ImDrawFlags_RoundCornersTop);
        if (glow > .02f) {
            draw->AddRectFilled({a.x - u, a.y - u}, {b.x + u, b.y + u}, IM_COL32(250, 200, 90, static_cast<int>(26 * glow)), w.w * .6f * u, ImDrawFlags_RoundCornersTop);
            draw->AddRectFilled(a, b, IM_COL32(250, 206, 104, static_cast<int>(220 * glow)), w.w * .5f * u, ImDrawFlags_RoundCornersTop);
        }
        draw->AddLine({(a.x + b.x) * .5f, a.y}, {(a.x + b.x) * .5f, b.y}, darker, .5f * u);
        draw->AddLine({a.x, (a.y + b.y) * .5f}, {b.x, (a.y + b.y) * .5f}, darker, .5f * u);
    }
    draw->AddRectFilled({cx - 4 * u, base - 11 * u}, {cx + 4 * u, base}, IM_COL32(40, 30, 40, 255), 4 * u, ImDrawFlags_RoundCornersTop);   // the door
    const auto tree = [&](float x, float h, float lean) {
        const std::function<void(ImVec2, float, float, float, int)> branch = [&](ImVec2 p, float a, float len, float w, int depth) {
            const ImVec2 q{p.x + std::cos(a) * len, p.y - std::sin(a) * len};
            draw->AddLine(p, q, mix(5, 7, 15), std::max(1.f, w));
            if (depth) { branch(q, a + .55f, len * .68f, w * .62f, depth - 1); branch(q, a - .42f, len * .74f, w * .62f, depth - 1); }
        };
        branch({x, 101.f * u}, 1.571f + lean + .012f * std::sin(t * .7f + x), h * u, 2.6f * u, 5);
    };
    tree(d.x * .06f, 22.f, -.08f); tree(d.x * .95f, 24.f, .1f); tree(d.x * .17f, 15.f, .12f); tree(d.x * .85f, 14.f, -.14f);
    {   // the flashlight, from below the view
        const float a = 1.571f + .5f * std::sin(t * .23f), spread = .16f, len = 95.f * u;
        const ImVec2 from{cx + d.x * .1f * std::sin(t * .11f), d.y + 8.f * u};
        for (int i = 0; i < 4; i++) {
            const float k = spread * (1.f - .2f * static_cast<float>(i));
            const ImVec2 q[3] = {from, {from.x + std::cos(a + k) * len, from.y - std::sin(a + k) * len}, {from.x + std::cos(a - k) * len, from.y - std::sin(a - k) * len}};
            const int start = draw->VtxBuffer.Size;
            draw->AddTriangleFilled(q[0], q[1], q[2], IM_COL32(255, 244, 170, 20));
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, start, draw->VtxBuffer.Size, from, {from.x + std::cos(a) * len, from.y - std::sin(a) * len}, IM_COL32(255, 246, 190, 255), IM_COL32(120, 170, 160, 255));
        }
    }
}

/// A text field chosen with the pad's choosing button starts typing (ImGui types only on the pad's top face button: the
/// Steam Deck's keyboard never came up). Not on the press that ended its typing (ImGui's own way out with the pad), which
/// had started it again at once: a pad could never leave a text field (2026-12-24, found on RetroAchievements' login)
static void ChooseToType() {
    const ImGuiKey choose = ImGui::GetIO().ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceRight : ImGuiKey_GamepadFaceDown;
    if (ImGui::IsItemFocused() && !ImGui::IsItemActive() && !ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(choose, false))
        ImGui::SetKeyboardFocusHere(-1);
}

/// The player's name field (co-op, as Recomp Force's): at most 10 characters, as a 3DS keeps a user name (whole UTF-8
/// characters)
static int LimitName(ImGuiInputTextCallbackData* d) {
    int chars = 0;
    for (int at = 0; at < d->BufTextLen; ++at) {
        if ((static_cast<unsigned char>(d->Buf[at]) & 0xC0) == 0x80) continue;
        if (chars++ == 10) {
            d->DeleteChars(at, d->BufTextLen - at);
            break;
        }
    }
    return 0;
}

extern "C" int uds_online_available(void);                                   // runtime/uds_online.c: built with WebRTC
extern "C" int uds_online_room(char* code, size_t n, int* players, int* max);   // the room this copy hosts, its code
extern "C" void uds_online_status(char* out, size_t n);                      // the room service's last refusal

/// polterscreen: a gamepad combo's capture (Quick save, Quick load) counting down to when it takes what is held. `until`
/// is on the host's clock (steady_clock, seconds).
static std::string ComboPrompt(double until, bool brief) {
    const double now =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const int left = std::max(0, static_cast<int>(std::ceil(until - now)));
    char text[96];
    std::snprintf(text, sizeof(text),
                  brief ? "Hold the buttons: %d" : "Hold two gamepad buttons or more: %d   (Esc cancels)", left);
    return text;
}

/// The Controls tab's face buttons (2026-12-10, the user: "make a grid for the button layouts on the controller face as
/// well. so X, square, triangle, circle (and their xbox counterpart) ... You can make it generic"): the pad's four in a
/// diamond as the pad in use names them (a PlayStation pad's symbols, an Xbox pad's letters, a Nintendo pad's by
/// position), what each does beside it. Pressing one gives it the next of the game's A, B, X and Y (the one that had it
/// taking its old place). Returns the button pressed (SDL's: 0 bottom, 1 right, 2 left, 3 top), or -1.
int FaceDiamond(const std::array<int, 4>& face, const std::function<std::string(int)>& does) {
    namespace G = ButtonGlyphs;
    const u32 dev = G::device.load();
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImDrawList* draw = window->DrawList;
    const float font = ImGui::GetFontSize(), r = std::round(font * 1.25f), step = std::round(r * 2.15f);
    const float label_w = font * 11.f, avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float h = 2.f * step + 2.f * r + font * .4f;
    const ImVec2 mid{at.x + std::max(label_w + r + font, (avail - 2.f * step) * .5f - font * 4.f), at.y + h * .5f};
    static constexpr ImVec2 dir[4] = {{0.f, 1.f}, {1.f, 0.f}, {-1.f, 0.f}, {0.f, -1.f}};   // bottom, right, left, top
    int pressed = -1;
    const ImU32 ink = ImGui::GetColorU32(ImVec4{.96f, .95f, 1.f, 1.f});
    for (int b = 0; b < 4; b++) {
        const ImVec2 c{mid.x + dir[b].x * step, mid.y + dir[b].y * step};
        ImGui::SetCursorScreenPos({c.x - r, c.y - r});
        ImGui::PushID(300 + b);
        if (ImGui::InvisibleButton("face", {2.f * r, 2.f * r}, ImGuiButtonFlags_EnableNav)) pressed = b;
        const bool lit = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        ImGui::PopID();
        draw->AddCircleFilled(c, r, ImGui::GetColorU32(lit ? ImVec4{.27f, .20f, .54f, 1.f} : ImVec4{.13f, .09f, .29f, .95f}), 40);
        draw->AddCircle(c, r, lit ? ImGui::GetColorU32(ImVec4{1.f, .85f, .36f, 1.f}) : ImGui::GetColorU32(ImVec4{0.69f, .61f, .96f, .7f}),
                        40, lit ? 3.f : 1.5f);
        // its mark: a PlayStation pad's symbol, else a letter (an Xbox pad's, colored; a Nintendo pad's by position)
        const float m = r * .48f, t = std::max(2.f, r * .14f);
        if (dev == G::PlayStation) {
            switch (b) {
            case 0: {   // cross
                const ImU32 col = ImGui::GetColorU32(ImVec4{.49f, .70f, .95f, 1.f});
                draw->AddLine({c.x - m, c.y - m}, {c.x + m, c.y + m}, col, t);
                draw->AddLine({c.x - m, c.y + m}, {c.x + m, c.y - m}, col, t);
                break;
            }
            case 1: draw->AddCircle(c, m * 1.05f, ImGui::GetColorU32(ImVec4{.95f, .36f, .38f, 1.f}), 32, t); break;   // circle
            case 2: draw->AddRect({c.x - m * .9f, c.y - m * .9f}, {c.x + m * .9f, c.y + m * .9f},                    // square
                                  ImGui::GetColorU32(ImVec4{.88f, .56f, .80f, 1.f}), 0.f, 0, t); break;
            default: draw->AddTriangle({c.x, c.y - m * 1.05f}, {c.x - m * 1.1f, c.y + m * .75f}, {c.x + m * 1.1f, c.y + m * .75f},   // triangle
                                       ImGui::GetColorU32(ImVec4{.30f, .82f, .70f, 1.f}), t); break;
            }
        } else {
            static constexpr const char* xbox[4] = {"A", "B", "X", "Y"};
            static constexpr const char* nintendo[4] = {"B", "A", "Y", "X"};
            static constexpr ImVec4 colors[4] = {{.45f, .80f, .30f, 1.f}, {.93f, .33f, .30f, 1.f}, {.35f, .60f, .95f, 1.f}, {.98f, .80f, .25f, 1.f}};
            const char* letter = dev == G::Nintendo ? nintendo[b] : xbox[b];
            const ImU32 col = dev == G::Nintendo ? ink : ImGui::GetColorU32(colors[b]);
            const float size = font * 1.25f;
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, letter);
            draw->AddText(ImGui::GetFont(), size, {c.x - ts.x * .5f, c.y - ts.y * .5f}, col, letter);
        }
        // what it does, beside it (outside the diamond: the left one's at its left)
        const std::string text = does(face[static_cast<std::size_t>(b)]);
        const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
        const ImVec2 tp = b == 2 ? ImVec2{c.x - r - font * .6f - ts.x, c.y - ts.y * .5f} : ImVec2{c.x + r + font * .6f, c.y - ts.y * .5f};
        draw->AddText(tp, lit ? ImGui::GetColorU32(ImVec4{0.69f, .61f, .96f, 1.f}) : ink, text.c_str());
    }
    ImGui::SetCursorScreenPos({at.x, at.y + h});
    ImGui::Dummy({avail, 0.f});
    return pressed;
}

bool Overlay::DrawControls(PlayerSettings& p, float scale, float label_width,
                           const std::function<void()>& default_focus) {
    ControlsSnapshot snapshot;
    {
        std::scoped_lock lock{mutex};
        snapshot = controls;
    }
    // One page that scrolls as a whole, in sections (2026-11-14, the user: "the controls is not right. I can't really see
    // much of what I'm seeing when I scroll down on the page": the bindings scrolled in a region two rows high, between
    // the options above and the reference below)
    const bool native = snapshot.profile == "polterscreen";
    if (!native) ImGui::TextDisabled("Profile: %s", snapshot.profile.c_str());
    Section("LAYOUT");
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2.f;
    ImGui::BeginDisabled(!snapshot.controller_connected);
    if (ImGui::Button("Gamepad layout", {half, 0.f})) {
        Act(OverlayAction::Kind::GamepadLayout);
    }
    ImGui::EndDisabled();
    if (snapshot.controller_connected) default_focus();
    ImGui::SameLine();
    if (ImGui::Button("Keyboard layout", {half, 0.f})) {
        Act(OverlayAction::Kind::KeyboardLayout);
    }
    if (!snapshot.controller_connected) default_focus();   // (focus stays off a disabled button)
    // Polterscreen: what each face button does, in play and in the game's menus alike
    if (snapshot.face_option) {
        Section("FACE BUTTONS");
        const auto does = [&](int control) -> std::string {
            switch (control) {
            case 0: return "A: flashlight, choose";
            case 1: return "B: walk sideways, back";
            case 2: return "X: open, shake, talk";
            case 3: return "Y: search";
            case -1: return "Nothing";
            }
            for (const auto& row : snapshot.rows) if (row.id == control) return row.label;
            return "Another button";
        };
        const int b = FaceDiamond(snapshot.face, does);
        if (b >= 0) {
            const int now = snapshot.face[static_cast<std::size_t>(b)];
            const int next = now >= 0 && now < 4 ? (now + 1) % 4 : 0;
            {
                std::scoped_lock lock{mutex};   // (shown at once; the host swaps the bindings and refreshes)
                for (auto& f : controls.face) if (f == next) f = now;
                controls.face[static_cast<std::size_t>(b)] = next;
            }
            Act(OverlayAction::Kind::FaceButton, b << 8 | next);
        }
        const float third = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2.f;
        const bool nintendo = ButtonGlyphs::device.load() == ButtonGlyphs::Nintendo;   // (#29: by its letters; input.c face_auto)
        if (ImGui::Button(nintendo ? "Default (by the pad's letters)" : "Default (A at the bottom)", {third, 0.f})) {
            Act(OverlayAction::Kind::FaceButton, OverlayAction::FaceDefault);
        }
        ImGui::SameLine();
        if (ImGui::Button("As on the 3DS (A at the right)", {third, 0.f})) {
            Act(OverlayAction::Kind::FaceButton, OverlayAction::Face3ds);
        }
        Note(ButtonGlyphs::Keys("Press a button above to change what it does (the button that did that takes its old job). The "
                                "game's menus follow it as play does. This settings menu always chooses with {MenuChoose} and goes "
                                "back with {MenuBack}.").c_str());
        Section("OPTIONS");
    }
    bool changed = false;
    if (native) {
        Label("Gyro aiming", label_width);
        changed |= OnOff("##gyro", &p.gyro_aim);
        ImGui::BeginDisabled(!p.gyro_aim);
        Label("Gyro sensitivity", label_width);
        ImGui::SetNextItemWidth(-FLT_MIN);
        changed |= ImGui::SliderFloat("##gyrospeed", &p.gyro_sensitivity, AimScaleMin, AimScaleMax, "%.2fx");
        ImGui::EndDisabled();
        Label("Mouse sensitivity", label_width);
        ImGui::SetNextItemWidth(-FLT_MIN);
        changed |= ImGui::SliderFloat("##mousespeed", &p.mouse_sensitivity, AimScaleMin, AimScaleMax, "%.2fx");
    }
    // the controller's rumble (the 3DS has none: lm/rumble.cpp)
    if (snapshot.rumble_option) {
        static const char* const levels[] = {"Off", "Low", "Medium", "High"};
        int level = std::clamp(snapshot.rumble_level, 0, 3);
        Label("Rumble", label_width);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::SliderInt("##rumble", &level, 0, 3, levels[std::clamp(level, 0, 3)])) {
            Act(OverlayAction::Kind::RumbleLevel, level);
        }
        bool beat = snapshot.rumble_heartbeat;
        if (OnOff("Heartbeat rumble while Luigi's health is low", &beat)) {
            Act(OverlayAction::Kind::RumbleHeartbeat, beat ? 1 : 0);
        }
    }
    // polterscreen (#35): the triggers are buttons like the others below; how far one is pulled before it counts. It shows
    // at once and is saved when let go.
    if (snapshot.trigger_option) {
        int press = snapshot.trigger_press;
        Label("Trigger press point", label_width);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::SliderInt("##triggerpress", &press, 10, 90, "%d%% of its travel")) {
            std::scoped_lock lock{mutex};
            controls.trigger_press = press;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            Act(OverlayAction::Kind::TriggerPress, press);
        }
        // Polterscreen: the left stick's dead zone (round), shown at once and saved when let go
        int dead = snapshot.stick_deadzone;
        Label("Stick dead zone", label_width);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::SliderInt("##stickdead", &dead, 0, 30, "%d%% of its travel")) {
            std::scoped_lock lock{mutex};
            controls.stick_deadzone = dead;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            Act(OverlayAction::Kind::StickDeadzone, dead);
        }
    }

    // The reference, at the page's end: Polterscreen names the keys or buttons of the device in use (ButtonGlyphs::Keys).
    const std::vector<std::string> reference = {
        ButtonGlyphs::Keys("Move: {Stick}        Aim: the right stick, the mouse or the controller's gyro"),
        ButtonGlyphs::Keys("Poltergust: {R} draws in, {L} blows out        Flashlight off: hold {A}"),
        ButtonGlyphs::Keys("Open, shake, talk: {X}        Search with the Game Boy Horror: {Y}        Walk sideways: hold {B}        Pause: {Start}"),
        ButtonGlyphs::Keys("The Game Boy Horror: {Gbh} opens it, {Tabs} change its page, {Gbh} or {B} puts it away"),
        ButtonGlyphs::Keys("Settings: {Close}        Fullscreen: F11"),
        "Fast-forward, held: the right stick's click, or G",
    };
    const auto bind_row = [&](const ControlsSnapshot::Row& row) {
        ImGui::PushID(row.id);
        Label(row.label.c_str(), label_width);
        if (snapshot.capturing == row.id) {
            const std::string prompt = row.id >= ControlsSnapshot::ComboRow ? ComboPrompt(snapshot.combo_until, false)
                                       : row.id >= 100 ? "Move a stick...   (Esc cancels)"
                                                       : "Press a button, trigger or key...   (Esc cancels)";
            // The same ID whatever the label, so focus stays on the row while it changes.
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button((prompt + "###bind").c_str(), {-FLT_MIN, 0.f})) {
                Act(OverlayAction::Kind::CancelBind);
            }
            ImGui::PopStyleColor();
        } else if (ImGui::Button((row.binding + "###bind").c_str(), {-FLT_MIN, 0.f})) {
            Act(OverlayAction::Kind::Bind, row.id);
        }
        ImGui::PopID();
    };
    Section("BUTTONS");
    for (const auto& row : snapshot.rows) {
        if (row.id < ControlsSnapshot::ComboRow) bind_row(row);
    }
    if (native) {
        Section("QUICK SAVE AND LOAD");
        for (const auto& row : snapshot.rows) {
            if (row.id >= ControlsSnapshot::ComboRow) bind_row(row);
        }
    }
    Section("REFERENCE");
    for (const auto& line : reference) {
        Note(line.c_str());
    }
    return changed;
}

ModsSnapshot Overlay::ModsCopy() {
    std::scoped_lock lock{mutex};
    return mods;
}

bool Overlay::ModsTabShown() const {
    return was_visible && (tab == 5 || tab == 6);   // DrawMenu's Mods and Textures
}

void Overlay::ChangeMods(OverlayAction::Kind kind, int value,
                         const std::function<void(ModsSnapshot&)>& edit) {
    std::scoped_lock lock{mutex};
    edit(mods);
    actions.push_back({kind, emulator, value});
}

int Overlay::DrawModList(const ModsSnapshot& snapshot,
                         std::vector<ModsSnapshot::Entry> ModsSnapshot::*list,
                         OverlayAction::Kind toggle, OverlayAction::Kind up,
                         OverlayAction::Kind down, const std::function<void()>& default_focus) {
    const auto& entries = snapshot.*list;
    const int count = static_cast<int>(entries.size());
    for (int i = 0; i < count; ++i) {
        const auto& entry = entries[i];
        // By name, so the cursor stays with an entry as it moves.
        ImGui::PushID(entry.name.c_str());
        bool enabled = entry.enabled;
        if (OnOff(entry.name.c_str(), &enabled)) {
            ChangeMods(toggle, i,
                       [list, i, enabled](ModsSnapshot& m) { (m.*list)[i].enabled = enabled; });
        }
        if (i == 0) {
            default_focus();
        }
        // The details follow the name when they fit before the arrows, else go under it.
        const auto& style = ImGui::GetStyle();
        const float arrows_x =
            ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight() * 2.f - style.ItemSpacing.x;
        ImGui::SameLine();
        const float detail_end =
            ImGui::GetCursorPosX() + ImGui::CalcTextSize(entry.detail.c_str()).x;
        const bool beside = detail_end + style.ItemSpacing.x <= arrows_x;
        if (beside) {
            ImGui::TextDisabled("%s", entry.detail.c_str());
            ImGui::SameLine();
        }
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), arrows_x));
        ImGui::BeginDisabled(i == 0);
        if (ImGui::ArrowButton("##up", ImGuiDir_Up)) {
            ChangeMods(up, i, [list, i](ModsSnapshot& m) {
                std::swap((m.*list)[i], (m.*list)[i - 1]);
            });
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(i + 1 == count);
        if (ImGui::ArrowButton("##down", ImGuiDir_Down)) {
            ChangeMods(down, i, [list, i](ModsSnapshot& m) {
                std::swap((m.*list)[i], (m.*list)[i + 1]);
            });
        }
        ImGui::EndDisabled();
        if (!beside) {
            const float indent = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x;
            ImGui::Indent(indent);
            ImGui::PushTextWrapPos(arrows_x - style.ItemSpacing.x);
            Note(entry.detail.c_str());
            ImGui::PopTextWrapPos();
            ImGui::Unindent(indent);
        }
        ImGui::PopID();
    }
    return count;
}

void Overlay::DrawModsFooter(const ModsSnapshot& snapshot, const char* note) {
    if (snapshot.restart_needed) {
        ImGui::TextColored({.53f, .89f, .6f, 1.f}, "Restart the game to load the changes.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Restart now")) {
            Act(OverlayAction::Kind::Restart);
            SetVisible(false);
        }
    } else {
        Note(note);
    }
}

void Overlay::DrawGameMods(const std::function<void()>& default_focus) {
    const ModsSnapshot snapshot = ModsCopy();
    Note("Game mods, as 3DS emulators take them: romfs, exefs, code patches. The first one listed "
         "wins where mods overlap.");
    // Below the list: the folder button and a line about restarting.
    const char* const mods_note = "Mods load when the game starts.";
    const float footer =
        ImGui::GetFrameHeightWithSpacing() +
        (snapshot.restart_needed ? ImGui::GetTextLineHeightWithSpacing() : NoteHeight(mods_note));
    const float height = std::max(ImGui::GetFrameHeightWithSpacing() * 2.f,
                                  ImGui::GetContentRegionAvail().y - footer);
    ImGui::BeginChild("##mods", {0.f, height}, ImGuiChildFlags_NavFlattened);
    if (snapshot.mods.empty()) {
        ImGui::TextWrapped("No mods yet. Put each mod in its own folder in %s",
                           snapshot.mod_folder.c_str());
    }
    const int count = DrawModList(snapshot, &ModsSnapshot::mods, OverlayAction::Kind::GameMod,
                                  OverlayAction::Kind::GameModUp, OverlayAction::Kind::GameModDown,
                                  default_focus);
    ImGui::EndChild();

#if !defined(__ANDROID__) && !defined(__SWITCH__)   // polterscreen's Android app: the folder above, reached from a PC over USB
    if (ImGui::Button("Open the mods folder", {-FLT_MIN, 0.f})) {
        Act(OverlayAction::Kind::GameModsFolder);
    }
#endif
    if (count == 0) {
        default_focus();
    }
    DrawModsFooter(snapshot, mods_note);
}

void Overlay::DrawTexturePacks(float label_width, const std::function<void()>& default_focus) {
    const ModsSnapshot snapshot = ModsCopy();
    Note("Texture packs: the first one listed wins where packs overlap.");
    // Below the list: the folder button, two options and a line about restarting.
    const char* const packs_note =
        "Packs load when the game starts. Dumps go to user/dump/textures.";
    // polterscreen, while dumping (#64): how many so far, and a button to their folder
    char dump_note[160] = "";
    if (snapshot.dump && !snapshot.dump_folder.empty()) {
        std::snprintf(dump_note, sizeof(dump_note), "%u textures dumped so far, as the game draws them.", snapshot.dumped);
    }
    const float footer =
#ifdef __ANDROID__
        ImGui::GetFrameHeightWithSpacing() * 3.f + (*dump_note ? NoteHeight(dump_note) : 0.f) +
#else
        ImGui::GetFrameHeightWithSpacing() * (*dump_note ? 4.f : 3.f) + (*dump_note ? NoteHeight(dump_note) : 0.f) +
#endif
        (snapshot.restart_needed ? ImGui::GetTextLineHeightWithSpacing() : NoteHeight(packs_note));
    const float height = std::max(ImGui::GetFrameHeightWithSpacing() * 2.f,
                                  ImGui::GetContentRegionAvail().y - footer);
    ImGui::BeginChild("##packs", {0.f, height}, ImGuiChildFlags_NavFlattened);
    if (snapshot.packs.empty()) {
        ImGui::TextWrapped("No texture packs yet. Put each pack in its own folder in %s",
                           snapshot.folder.c_str());
    }
    const int count = DrawModList(snapshot, &ModsSnapshot::packs, OverlayAction::Kind::TexturePack,
                                  OverlayAction::Kind::TexturePackUp,
                                  OverlayAction::Kind::TexturePackDown, default_focus);
    ImGui::EndChild();

#if !defined(__ANDROID__) && !defined(__SWITCH__)   // polterscreen's Android app: the folder above, reached from a PC over USB
    if (ImGui::Button("Open the texture packs folder", {-FLT_MIN, 0.f})) {
        Act(OverlayAction::Kind::ModsFolder);
    }
#endif
    if (count == 0) {
        default_focus();
    }
    const auto toggle = [&](const char* label, const char* id, bool value, OverlayAction::Kind kind,
                            bool ModsSnapshot::*field) {
        Label(label, label_width);
        if (OnOff(id, &value)) {
            ChangeMods(kind, value ? 1 : 0, [field, value](ModsSnapshot& m) { m.*field = value; });
        }
    };
    ImGui::BeginDisabled(!snapshot.texture_options);
    toggle("Preload textures", "##preload", snapshot.preload, OverlayAction::Kind::PreloadTextures,
           &ModsSnapshot::preload);
    Note("Loads every texture of the packs in the background from the start and keeps them in memory (about 2 GB for "
         "a full 4K pack), so none shows the game's own texture first. Off: each loads the first time it's drawn.");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!snapshot.dump_option);
    toggle("Dump game textures", "##dump", snapshot.dump, OverlayAction::Kind::DumpTextures,
           &ModsSnapshot::dump);
    ImGui::EndDisabled();
    if (*dump_note) {
        Note(dump_note);
#ifndef __ANDROID__
        if (ImGui::Button("Open the dumped textures folder", {-FLT_MIN, 0.f})) {
            Act(OverlayAction::Kind::DumpFolder);
        }
#endif
    }
    DrawModsFooter(snapshot, packs_note);
}

/// An achievement just earned (runtime/lm/achievements.cpp): a card at the top of the window for six seconds, under the FPS
/// counter when it is shown, sliding in and fading out; the menus' night panel, its name in their capitals.
void Overlay::DrawAchievementToast(float scale, float width) {
    float age = 0.f;
    const int i = lm_achievement_toast(&age);
    if (i < 0 || age > 6.5f) return;
    const char *title = "", *description = "";
    int points = 0, tracked = 0;
    long long when = 0;
    if (!lm_achievement_info(i, &title, &description, &points, &tracked, &when)) return;
    const float in = std::clamp(age / .35f, 0.f, 1.f), out = std::clamp((6.5f - age) / .8f, 0.f, 1.f);
    const float alpha = std::min(in * in * (3.f - 2.f * in), out);
    if (alpha <= 0.f) return;
    char head[64];
    std::snprintf(head, sizeof head, points == 1 ? "ACHIEVEMENT  %d POINT" : "ACHIEVEMENT  %d POINTS", points);
    const float big = 26.f * scale, small = 19.f * scale, cap = 15.f * scale, track = 2.f * scale, pad = 16.f * scale;
    ImFont* font = ImGui::GetFont();
    const float w = std::min(width - 40.f * scale, 640.f * scale), wrap = w - 2.f * pad;
    const ImVec2 t = font->CalcTextSizeA(big, FLT_MAX, wrap, title), d = font->CalcTextSizeA(small, FLT_MAX, wrap, description);
    const float h = pad + cap + 8.f * scale + t.y + 4.f * scale + d.y + pad;
    const float x = (width - w) / 2.f, y = std::max(12.f * scale, fps_bottom + 8.f * scale) - (1.f - in) * 18.f * scale;
    auto* draw = ImGui::GetForegroundDrawList();
    Theme::Panel(draw, {x, y}, {x + w, y + h}, 10.f * scale, Theme::Fade(Theme::PanelTop, .96f * alpha),
                 Theme::Fade(Theme::PanelBottom, .96f * alpha), Theme::Fade(Theme::Accent, alpha), 2.f * scale);
    Theme::Text(draw, Theme::title_font, cap, {x + pad, y + pad + cap * .5f}, Theme::Fade(Theme::Chosen, alpha), head, track);
    draw->AddText(font, big, {x + pad, y + pad + cap + 8.f * scale}, Theme::Fade(IM_COL32(244, 241, 255, 255), alpha), title,
                  nullptr, wrap);
    draw->AddText(font, small, {x + pad, y + pad + cap + 12.f * scale + t.y}, Theme::Fade(Theme::TextDim, alpha), description,
                  nullptr, wrap);
}

/// Logging in from a phone (native/runtime/lm/ra_phone.cpp): its code over the menu while phone_code; when it goes, the pad
/// back on the RetroAchievements rows (phone_refocus: on the row Refocus is called after)
static bool phone_code = false, phone_refocus = false;
static int phone_opened = -1;   // (the frame: the press that opened it isn't one for the code)
static void Refocus() {
    if (!phone_refocus) return;
    phone_refocus = false;
    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
    ImGui::SetNavCursorVisible(true);
}

/// The code a phone's camera reads, on a card over the menu, with what's left of its 5 minutes. Its own window above the menu
/// takes the buttons and clicks: back (B, Esc, a click) closes it, choose (A, Enter) makes one for this computer's next address
/// when it has more than one (a phone that can't open the page may be on another of its networks). True while it is up.
static bool DrawPhoneCode(float scale, float ease) {
    if (!phone_code) return false;
    static LmRaPhone p;
    lm_ra_phone_now(&p);
    if (p.state == LM_RA_PHONE_DONE || p.state == LM_RA_PHONE_OFF) {
        phone_code = false;
        phone_refocus = true;
        return false;
    }
    auto& io = ImGui::GetIO();
    const ImVec2 view = io.DisplaySize;
    ImGui::SetNextWindowPos({0.f, 0.f});
    ImGui::SetNextWindowSize(view);
    ImGui::SetNextWindowFocus();
    ImGui::Begin("##phonecode", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled({0.f, 0.f}, view, IM_COL32(0, 0, 0, static_cast<int>(140 * ease)));
    ImFont* font = ImGui::GetFont();
    const float pad = 26.f * scale, title_px = 22.f * scale, body = ImGui::GetFontSize();
    const float side = std::min(340.f * scale, view.y * .48f);
    const float w = std::min(std::max(side + 2.f * pad, 560.f * scale), view.x - 32.f * scale), wrap = w - 2.f * pad;
    const char* about = "Scan it with your phone's camera, then type your RetroAchievements name and password on the page it opens. "
                        "The phone has to be on this computer's network (the same Wi-Fi).";
    const float about_h = font->CalcTextSizeA(body, FLT_MAX, wrap, about).y;
    const float problem_h = p.problem[0] ? font->CalcTextSizeA(body, FLT_MAX, wrap, p.problem).y + 6.f * scale : 0.f;
    const float h = pad + title_px * 1.4f + 14.f * scale + side + 14.f * scale + problem_h + about_h + 10.f * scale + body * 1.3f +
                    10.f * scale + body + pad;
    const ImVec2 a{(view.x - w) * .5f, std::max(8.f * scale, (view.y - h) * .5f)}, b{a.x + w, a.y + h};
    Theme::Panel(draw, a, b, 22.f * scale, Theme::Fade(Theme::PanelTop, ease), Theme::Fade(Theme::PanelBottom, ease),
                 Theme::Fade(Theme::Accent, .9f * ease), 2.f * scale);
    float y = a.y + pad;
    const char* title = "LOG IN WITH YOUR PHONE";
    const float track = 3.f * scale, tw = Theme::Measure(Theme::title_font, title_px, title, track);
    Theme::Text(draw, Theme::title_font, title_px, {(view.x - tw) * .5f, y + title_px * .5f}, Theme::Fade(Theme::Accent, ease), title,
                track, Theme::Fade(Theme::Accent, .12f * ease));
    y += title_px * 1.4f;
    Theme::Rule(draw, a.x + pad, b.x - pad, y, Theme::Fade(Theme::Accent, .4f * ease));
    y += 14.f * scale;
    const ImVec2 ca{std::floor((view.x - side) * .5f), std::floor(y)};
    draw->AddRectFilled(ca, {ca.x + side, ca.y + side}, Theme::Fade(IM_COL32(255, 255, 255, 255), ease), 8.f * scale);
    if (p.size && p.state == LM_RA_PHONE_WAITING) {
        // (whole pixels, with the free edge that readers need)
        const float one = std::max(1.f, std::floor(side / static_cast<float>(p.size + 8))), at = (side - one * p.size) * .5f;
        const ImVec2 o{std::floor(ca.x + at), std::floor(ca.y + at)};
        for (int r = 0; r < p.size; r++)
            for (int c = 0; c < p.size; c++) {
                int end = c;
                while (end < p.size && p.dark[r * p.size + end]) end++;
                if (end > c) draw->AddRectFilled({o.x + c * one, o.y + r * one}, {o.x + end * one, o.y + (r + 1) * one}, Theme::Fade(IM_COL32(0, 0, 0, 255), ease));
                c = end;
            }
    } else {
        const char* t = p.state == LM_RA_PHONE_LOGGING_IN ? "Logging in..." : p.state == LM_RA_PHONE_FAILED ? "No code" : "...";
        const ImVec2 ts = font->CalcTextSizeA(body * 1.3f, FLT_MAX, 0.f, t);
        draw->AddText(font, body * 1.3f, {ca.x + (side - ts.x) * .5f, ca.y + (side - ts.y) * .5f}, Theme::Fade(Theme::PanelBottom, ease), t);
    }
    y += side + 14.f * scale;
    if (p.problem[0]) {
        draw->AddText(font, body, {a.x + pad, y}, Theme::Fade(Theme::Chosen, ease), p.problem, nullptr, wrap);
        y += problem_h;
    }
    draw->AddText(font, body, {a.x + pad, y}, Theme::Fade(Theme::TextDim, ease), about, nullptr, wrap);
    y += about_h + 10.f * scale;
    if (p.state == LM_RA_PHONE_WAITING) {
        char left[48];
        std::snprintf(left, sizeof left, "%d:%02d left", p.seconds_left / 60, p.seconds_left % 60);
        const ImVec2 ts = font->CalcTextSizeA(body * 1.3f, FLT_MAX, 0.f, left);
        draw->AddText(font, body * 1.3f, {(view.x - ts.x) * .5f, y}, Theme::Fade(Theme::Chosen, ease), left);
    }
    y += body * 1.3f + 10.f * scale;
    const std::string help = ButtonGlyphs::Keys(p.addresses > 1 && p.state == LM_RA_PHONE_WAITING
                                                    ? "{MenuBack} close     {MenuChoose} a code for this computer's other address"
                                                    : "{MenuBack} close");
    const ImVec2 hs = ImGui::CalcTextSize(help.c_str());
    draw->AddText({(view.x - hs.x) * .5f, y}, ImGui::GetColorU32(ImGuiCol_TextDisabled), help.c_str());
    ImGui::End();

    const ImGuiKey choose = io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceRight : ImGuiKey_GamepadFaceDown;
    const ImGuiKey back = io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight;
    if (ImGui::GetFrameCount() == phone_opened) {
    } else if (ImGui::IsKeyPressed(back, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        phone_code = false;
        phone_refocus = true;
        lm_ra_phone_stop();
    } else if (ImGui::IsKeyPressed(choose, false) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        lm_ra_phone_start();
    }
    return true;
}

/// The account the achievements earned here go to (native/runtime/lm/retroach.cpp): logged out, its name and password (sent
/// once, for a token) and Log in; logged in, what is on the account and Log out. As PrimeRecomp's Achievements tab
/// (2026-12-24, the user: "where is the retro acheivements log in?")
static bool RetroAchievementsRows(const std::function<void()>& default_focus) {   // (true: it took the page's focus)
    static char user[64], pass[256];
    LmRaStatus st{};
    lm_ra_status(&st);
    Section("RETROACHIEVEMENTS");
    static constexpr const char* about =
        "Sends the achievements you earn here to your RetroAchievements account (retroachievements.org), to its Luigi's "
        "Mansion set for the GameCube, which these follow. They count there in Casual mode, as RetroAchievements allows for "
        "ports like this one; achievements you earned here before logging in go too. Only a login token is kept, in "
        "user/lm/retroachievements.txt, not your password.";
    if (st.state == LM_RA_UNAVAILABLE) {
        Note(about);
        Note(st.msg);
        return false;
    }
    const float label_width = ImGui::GetContentRegionAvail().x * .4f;
    if (!st.logged_in) {
        ImGui::Selectable("Not logged in", false);   // (a row the pad goes to: the words under it come into view with it)
        default_focus();
        Note(about);
        if (!user[0] && st.user[0] && !ImGui::IsAnyItemActive()) std::snprintf(user, sizeof user, "%s", st.user);
        Label("Username", label_width);
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##rauser", "Your RetroAchievements name", user, sizeof user);
        ChooseToType();
        Label("Password", label_width);
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool enter = ImGui::InputTextWithHint("##rapass", "Not filled in", pass, sizeof pass,
                                                    ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
        ChooseToType();
        const bool busy = st.state == LM_RA_WORKING, ready = user[0] && pass[0] && !busy;
        ImGui::BeginDisabled(!ready);
        const bool pressed = ImGui::Button(busy ? "Logging in..." : "Log in", {-FLT_MIN, 0.f});
        ImGui::EndDisabled();
        if ((pressed || enter) && ready) {
            lm_ra_login(user, pass);
            std::memset(pass, 0, sizeof pass);
        }
        if (st.msg[0] && !busy) Note(st.msg);
        ImGui::BeginDisabled(busy);
        if (ImGui::Button("Log in with your phone", {-FLT_MIN, 0.f})) {
            phone_code = true;
            phone_opened = ImGui::GetFrameCount();
            lm_ra_phone_start();
        }
        ImGui::EndDisabled();
        Refocus();
        Note("Shows a code for your phone's camera. It opens a page that this computer serves, where you type your name and "
             "password on the phone instead. The phone has to be on this computer's network (the same Wi-Fi).");
        Note("No account yet? Make one at retroachievements.org. On a Steam Deck, Steam + X opens a keyboard.");
        return true;
    }
    char line[512];
    std::snprintf(line, sizeof line, "Logged in as %s", st.user);
    ImGui::Selectable(line, false);   // (a row the pad goes to, as above)
    default_focus();
    Refocus();   // (logged in from the phone: the pad on this row)
    if (st.msg[0] && std::strcmp(st.msg, "Logged in.")) Note(st.msg);
    if (st.points) {
        std::snprintf(line, sizeof line, "%u points in Casual mode on the account.", static_cast<unsigned>(st.points));
        Note(line);
    }
    if (st.counted) {
        std::snprintf(line, sizeof line, "%d of the achievements earned here are on the account.", st.on_account);
        std::string more = line;
        if (st.waiting) more += " " + std::to_string(st.waiting) + " more still to send: " +
                                (st.state == LM_RA_OFFLINE ? "they go once RetroAchievements can be reached." : "on their way.");
        if (st.unplaced) more += " " + std::to_string(st.unplaced) + " earned here have no matching achievement in the set, so they aren't sent.";
        Note(more.c_str());
    } else {
        Note("What's on the account shows once you're playing: the game tells RetroAchievements you're playing it and sends what's yours.");
    }
    if (ImGui::Button("Log out", {-FLT_MIN, 0.f})) lm_ra_logout();
    Note("Forgets the login on this computer: user/lm/retroachievements.txt is deleted. Achievements earned here stay, and go "
         "to the next account you log in with.");
    return true;
}

/// The ACHIEVEMENTS page: RetroAchievements' login, then the set's 49, earned ones lit with the day, the ones not tracked
/// yet said so.
void Overlay::DrawAchievements(const std::function<void()>& default_focus) {
    bool focused = RetroAchievementsRows(default_focus);
    const int n = lm_achievement_count();
    int have = 0, points = 0, total = 0, tracked_count = 0;
    for (int i = 0; i < n; ++i) {
        const char *t, *d; int p, tr; long long when;
        if (!lm_achievement_info(i, &t, &d, &p, &tr, &when)) continue;
        total += p; tracked_count += tr;
        if (when) { ++have; points += p; }
    }
    char line[512];
    std::snprintf(line, sizeof line, "%d of %d earned, %d of %d points", have, n, points, total);
    Section(line);
    std::snprintf(line, sizeof line,
                  "RetroAchievements' set for the GameCube game, earned here as it happens in play (not for what a save "
                  "file already holds) and not while a cheat is on. %d of the %d are tracked so far.", tracked_count, n);
    Note(line);
    for (int i = 0; i < n; ++i) {
        const char *title, *description; int p, tracked; long long when;
        if (!lm_achievement_info(i, &title, &description, &p, &tracked, &when)) continue;
        ImGui::PushID(i);
        const ImVec4 lit = ImGui::ColorConvertU32ToFloat4(Theme::Chosen), dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        ImGui::PushStyleColor(ImGuiCol_Text, when ? lit : dim);
        char head[200];
        std::snprintf(head, sizeof head, p == 1 ? "%s  (%d point)" : "%s  (%d points)", title, p);
        ImGui::Selectable(head, false, ImGuiSelectableFlags_None);
        ImGui::PopStyleColor();
        CardTitle(head);
        if (!focused) { default_focus(); focused = true; }   // (RetroAchievements' rows had nothing to focus)
        char state[64] = "not tracked yet";
        if (when) {
            const std::time_t at = static_cast<std::time_t>(when);
            std::tm local{};
#ifdef _WIN32
            localtime_s(&local, &at);
#else
            localtime_r(&at, &local);
#endif
            std::strftime(state, sizeof state, "earned %Y-%m-%d", &local);
        } else if (tracked) {
            std::snprintf(state, sizeof state, "not earned yet");
        }
        std::snprintf(line, sizeof line, "%s  -  %s", description, state);
        Note(line);
        ImGui::PopID();
    }
}

/// The BOOS page (lm/boos.h): the file's 50 Boos, the mansion's 35 by floor then Boolossus, each with where it hides and a
/// box checked once it is caught (2026-12-25, the user: "add a boo checklist tab to the menu that shows which boos you
/// caught or didn't catch"). Names and rooms are the game's own words.
void Overlay::DrawBoos(bool launcher, const std::function<void()>& default_focus) {
    static LmBoo rows[LM_BOO_ROWS];
    int caught = 0;
    if (!lm_boos_get(rows, &caught)) {
        Section("BOOS");
        Note(launcher ? "Open this page in the game (F1, or Back + Start on a controller) to see which Boos the file you're "
                        "playing has caught."
                      : "Load a file to see which of its Boos are caught.");
        return;
    }
    char line[256];
    std::snprintf(line, sizeof line, "%d of 50 caught", caught);
    Section(line);
    const ImVec4 lit = ImGui::ColorConvertU32ToFloat4(Theme::Chosen), dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    const ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float h = ImGui::GetFrameHeight(), box = h * .62f, spacing = ImGui::GetStyle().ItemSpacing.x;
    bool focused = false;
    std::string floor;
    for (int i = 0; i < LM_BOO_ROWS; ++i) {
        const LmBoo& b = rows[i];
        const bool big = b.of > 1, done = b.caught >= b.of;
        if (big || floor != b.floor) {   // a floor's heading, then Boolossus's own
            floor = big ? std::string{} : b.floor;
            if (big) Section(b.name);
            else {
                int have = 0, all = 0;
                for (int j = i; j < LM_BOO_ROWS && rows[j].of == 1 && floor == rows[j].floor; ++j) { ++all; have += rows[j].caught; }
                std::snprintf(line, sizeof line, "%s  -  %d of %d", b.floor, have, all);
                Section(line);
            }
        }
        ImGui::PushID(i);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        ImGui::Selectable("##boo", false, ImGuiSelectableFlags_None, {w, h});
        if (!focused) { default_focus(); focused = true; }
        // the name, where it hides (dim), and its box at the right: the theme's chosen color, checked, once caught
        const float mid = at.y + h * .5f, ty = mid - ImGui::GetTextLineHeight() * .5f;
        char name[96];
        if (big) std::snprintf(name, sizeof name, "%s  (%d of %d)", b.name, b.caught, b.of);
        else std::snprintf(name, sizeof name, "%s", b.name);
        draw->AddText({at.x + spacing, ty}, ImGui::GetColorU32(done ? text : dim), name);
        const char* where = b.room;   // (the floor: its heading's)
        const float bx = at.x + w - spacing - box, wx = bx - spacing * 2.f - ImGui::CalcTextSize(where).x;
        draw->AddText({wx, ty}, ImGui::GetColorU32(dim), where);
        const ImVec2 b0{bx, mid - box * .5f}, b1{bx + box, mid + box * .5f};
        const float t = std::max(1.f, box * .1f);
        draw->AddRect(b0, b1, ImGui::GetColorU32(done ? lit : dim), box * .18f, 0, t);
        if (done) {
            draw->AddRectFilled(b0, b1, ImGui::GetColorU32(ImVec4{lit.x, lit.y, lit.z, .22f}), box * .18f);
            const ImVec2 p0{bx + box * .22f, mid + box * .02f}, p1{bx + box * .43f, mid + box * .24f}, p2{bx + box * .8f, mid - box * .26f};
            draw->AddLine(p0, p1, ImGui::GetColorU32(lit), t * 1.6f);
            draw->AddLine(p1, p2, ImGui::GetColorU32(lit), t * 1.6f);
        }
        CardTitle(b.name);
        if (big) std::snprintf(line, sizeof line, "%s split into %d Boos on the %s (%s). %d of them caught.", b.name, b.of, b.room, b.floor, b.caught);
        else std::snprintf(line, sizeof line, "Hides in the %s (%s). %s", b.room, b.floor, done ? "Caught." : "Not caught yet.");
        Note(line);
        ImGui::PopID();
    }
}

void Overlay::DrawFps(float scale, float width) {
    char label[32];
    std::snprintf(label, sizeof(label), "%.0f FPS", fps);
    const float size = 18.f * scale;
    const ImVec2 text = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, label);
    const ImVec2 pos{(width - text.x) / 2.f, 8.f * scale};
    auto* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled({pos.x - 6.f * scale, pos.y - 3.f * scale},
                        {pos.x + text.x + 6.f * scale, pos.y + text.y + 3.f * scale},
                        IM_COL32(0, 0, 0, 140), 4.f * scale);
    draw->AddText(ImGui::GetFont(), size, pos, IM_COL32(220, 240, 255, 255), label);
    fps_bottom = pos.y + text.y + 3.f * scale;
}

void Overlay::DrawMenu(float scale, bool appearing) {
    auto& io = ImGui::GetIO();
    // Snapshots edited by the widgets; changes are published or queued below.
    PlayerSettings p;
    EmulatorSettings e;
    LauncherSnapshot l;
    {
        std::scoped_lock lock{mutex};
        p = player;
        e = emulator;
        l = launcher;
    }
    const PlayerSettings before = p;
    bool player_changed = false;
    bool emulator_changed = false;

    // The last page, REPORT (a bug report sent to GitHub with a session's log): the launcher's, and the game's menu's
    const int TabCount = l.report_tab ? 11 : 10;
    if (tab >= TabCount) tab = 0;
    if (phone_code) {   // (the phone's code over the page: DrawPhoneCode)
    } else if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_PageUp, false)) {
        requested_tab = (tab + TabCount - 1) % TabCount;
    } else if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || ImGui::IsKeyPressed(ImGuiKey_PageDown, false)) {
        requested_tab = (tab + 1) % TabCount;
    }

    // The menu over the whole view, as Reluxe's (the New Super Mario Bros. U Deluxe port's) is: the tabs along a bar across
    // the top, LB and RB at its ends; the page's rows down the left; what the chosen row does on a card at the right; the
    // controls along the bottom (2026-12-24, the user: "you didn't make the menu like deluxe. it's still the small version.
    // it should be on the top of the screen and go across"), in the theme's own colors and font ("just have the colors
    // and font be like it was before"). A view too narrow for the card beside the rows (3DS mode's tall window) keeps the
    // notes under their rows. It fades in (0.18 s), the page rising a little; the view behind is dimmed.
    static double opened_at = 0.0;
    if (appearing) opened_at = Now();
    const float rise = static_cast<float>(std::clamp((Now() - opened_at) / .18, 0.0, 1.0));
    const float ease = rise * rise * (3.f - 2.f * rise);
    const ImVec2 view = io.DisplaySize;
    ImDrawList* back = ImGui::GetBackgroundDrawList();
    if (l.active) {   // the launcher, no game behind it: the mansion on its hill at night
        DrawMansion(back, view, static_cast<float>(Now()));
    }
    // (the night's darkest: opaque enough in HDR, where the game behind is far brighter than a glass)
    back->AddRectFilled({0.f, 0.f}, view, Theme::Fade(Theme::PanelBottom, (l.active ? .72f : .9f) * ease));

    ImGui::SetNextWindowPos({0.f, 0.f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(view, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ease);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::Begin("Polterscreen##settings", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    // the view's parts: the bar, the rows' column and the card beside it (in the middle of a wide view), the bottom line
    const float margin = std::max(16.f * scale, view.x * .03f), bar_h = 62.f * scale, foot_h = 54.f * scale;
    const bool card = view.x >= view.y * 1.25f && view.x - 2.f * margin >= 900.f * scale;
    float column_w = card ? std::min((view.x - 2.f * margin) * .56f, 1080.f * scale) : std::min(view.x - 2.f * margin, 1000.f * scale);
    const float gutter = std::max(24.f * scale, view.x * .02f);
    const float card_w = card ? std::min(view.x - 2.f * margin - column_w - gutter, 860.f * scale) : 0.f;
    const float block = column_w + (card ? gutter + card_w : 0.f);
    const float column_x = std::max(margin, (view.x - block) * .5f), card_x = column_x + column_w + gutter;
    const float top = bar_h + 24.f * scale + (1.f - ease) * 16.f * scale, bottom = view.y - foot_h - 6.f * scale;
    note_card.on = card;
    note_card.item = 0;
    note_card.title.clear();
    note_card.text.clear();
    note_card.row_y = -1.f;
    note_card.labels.clear();

    // Labels take 40% of the column and wrap when they need more. Each tab is a page that scrolls in its column.
    const float label_width = column_w * .4f;
    const auto row = [&](const char* label) {
        Label(label, label_width);
        ImGui::SetNextItemWidth(-FLT_MIN);
    };
    // The pages' tabs: their names in capitals along the bar across the top, the page shown lit with a chosen bar under
    // it, the keys that change it at the bar's ends. LB / RB, PageUp / PageDown (above) or a click change it; focus stays in
    // the page.
    if (requested_tab >= 0) tab = requested_tab;
    {
        static constexpr const char* names[11] = {"GAME", "CO-OP", "DISPLAY", "HUD", "CONTROLS", "MODS", "TEXTURES", "CHEATS", "ACHIEVEMENTS", "BOOS", "REPORT"};
        ImDrawList* draw = ImGui::GetWindowDrawList();
        {   // the bar: the panel's night, the theme's line under it with its glow
            const int start = draw->VtxBuffer.Size;
            draw->AddRectFilled({0.f, 0.f}, {view.x, bar_h}, Theme::Fade(Theme::PanelTop, ease));
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, start, draw->VtxBuffer.Size, {0.f, 0.f}, {0.f, bar_h},
                                                          Theme::Fade(Theme::PanelTop, ease), Theme::Fade(Theme::PanelBottom, ease));
            draw->AddRectFilledMultiColor({0.f, bar_h}, {view.x, bar_h + 12.f * scale}, Theme::Fade(Theme::Accent, .22f * ease),
                                          Theme::Fade(Theme::Accent, .22f * ease), Theme::Fade(Theme::Accent, 0.f), Theme::Fade(Theme::Accent, 0.f));
            draw->AddRectFilled({0.f, bar_h - 1.5f * scale}, {view.x, bar_h}, Theme::Fade(Theme::Accent, .8f * ease));
        }
        // the keys at its ends ("LB / RB", "PgUp / PgDn"), each on a small plate
        std::string keys = ButtonGlyphs::Keys("{Tabs}"), prev = keys, next;
        if (const std::size_t at = keys.find(" / "); at != std::string::npos) { prev = keys.substr(0, at); next = keys.substr(at + 3); }
        const float key_pad = 10.f * scale, key_h = 32.f * scale, mid_y = bar_h * .5f;
        const auto key_plate = [&](const std::string& k, float x, bool right) {   // its width
            if (k.empty()) return 0.f;
            const float w = ImGui::CalcTextSize(k.c_str()).x + 2.f * key_pad;
            const float x0 = right ? x - w : x;
            draw->AddRectFilled({x0, mid_y - key_h * .5f}, {x0 + w, mid_y + key_h * .5f}, Theme::Fade(Theme::Accent, .16f * ease), 6.f * scale);
            draw->AddRect({x0, mid_y - key_h * .5f}, {x0 + w, mid_y + key_h * .5f}, Theme::Fade(Theme::Accent, .7f * ease), 6.f * scale, 0, 1.5f * scale);
            const ImVec2 ts = ImGui::CalcTextSize(k.c_str());
            draw->AddText({x0 + key_pad, mid_y - ts.y * .5f}, Theme::Fade(Theme::TextDim, ease), k.c_str());
            return w;
        };
        const float left_w = key_plate(prev, margin, false), right_w = key_plate(next, view.x - margin, true);
        float px = 19.f * scale, track = 2.5f * scale;
        const float pad = 14.f * scale, h = bar_h - 14.f * scale;
        const float x0 = margin + left_w + 24.f * scale, avail = view.x - margin - right_w - 24.f * scale - x0;
        float widths[11], total = 0.f;
        for (int i = 0; i < TabCount; ++i) total += widths[i] = Theme::Measure(Theme::title_font, px, names[i], track);
        if (const float room = avail - TabCount * pad * 2.f; total > room && total > 0.f) {   // (a narrow view: smaller)
            const float k = std::max(.5f, room / total);
            px *= k;
            track *= k;
            for (int i = 0; i < TabCount; ++i) widths[i] *= k;
            total *= k;
        }
        const float gap = std::clamp((avail - total) / TabCount, pad * 2.f, 64.f * scale);
        float x = x0 + std::max(0.f, (avail - total - gap * TabCount) * .5f);   // (the strip in the bar's middle)
        const float y0 = (bar_h - h) * .5f;
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        for (int i = 0; i < TabCount; ++i) {
            const float w = widths[i] + gap;
            ImGui::SetCursorScreenPos({x, y0});
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##tab", {w, h})) tab = i;
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            const bool on = tab == i;
            if (on || hovered) {
                draw->AddRectFilledMultiColor({x, y0}, {x + w, y0 + h}, Theme::Fade(Theme::Accent, 0.f),
                                              Theme::Fade(Theme::Accent, 0.f), Theme::Fade(Theme::Accent, (on ? .22f : .10f) * ease),
                                              Theme::Fade(Theme::Accent, (on ? .22f : .10f) * ease));
            }
            if (on) draw->AddRectFilled({x + 4.f * scale, y0 + h - 3.f * scale}, {x + w - 4.f * scale, y0 + h},
                                        Theme::Fade(Theme::Chosen, ease));
            Theme::Text(draw, Theme::title_font, px, {x + gap * .5f, y0 + h * .5f},
                        Theme::Fade(on ? Theme::Accent : Theme::TextDim, ease), names[i], track,
                        on ? Theme::Fade(Theme::Accent, .12f * ease) : 0);
            x += w;
        }
        ImGui::PopItemFlag();
    }
    // A page newly shown (the menu opened, or another tab) focuses the row it names (default_focus). Opening the menu
    // starts its navigation; another tab moves the focus there itself (ImGui kept it near the old page's focused row).
    static int shown_tab = -1;
    const bool fresh = appearing || shown_tab != tab;
    shown_tab = tab;
    if (fresh && !appearing) ImGui::NavMoveRequestCancel();   // (ImGui's own PageUp / PageDown: a page up or down)
    ImGuiWindow* page_window = nullptr;
    const auto tab_item = [&](const char*, int index) {
        if (index != tab) return false;
        ImGui::SetCursorScreenPos({column_x, top});
        ImGui::BeginChild("##page", {column_w, std::max(1.f, bottom - top)}, ImGuiChildFlags_NavFlattened);
        page_window = ImGui::GetCurrentWindow();
        if (fresh && !appearing) ImGui::SetScrollY(0.f);   // (one scrolling region for every page: from its top)
        ImGui::Dummy({0.f, 0.f});   // (a page's first note follows no row: NoteCard)
        return true;
    };
    const auto end_tab_item = [] { ImGui::EndChild(); };

    // polterscreen's 3DS mode (PlayerSettings::original_3ds): in the launcher its setting, in the game what the game
    // started with (Presentation::original). The Display and HUD tabs' rows that it sets wait while it is on.
    const bool original_running = Presentation::original.load(std::memory_order_relaxed);
    const bool original = l.active ? p.original_3ds : original_running;
    const auto original_row = [&] {
#ifdef LM_NATIVE
        row("3DS mode");
        player_changed |= OnOff("##original3ds", &p.original_3ds);
        if (!l.active && p.original_3ds != original_running) {
            ImGui::TextColored({.53f, .89f, .6f, 1.f}, p.original_3ds ? "Restart the game to play in 3DS mode."
                                                                       : "Restart the game to leave 3DS mode.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Restart now##original3ds")) {
                Act(OverlayAction::Kind::Restart);
                SetVisible(false);
            }
        } else {
            Note("The game as the 3DS shows it: both screens, the top one above the touch screen, in the 3DS's 5:3 "
                 "view, with the game's own HUD and menus on the touch screen: the mouse (or a touch screen) is the "
                 "stylus. Your video and texture settings still apply; widescreen, 4:3 mode and the HUD tab wait "
                 "while it's on. Off by default.");
        }
#endif
    };
    // polterscreen's Skip the launcher (PlayerSettings::skip_launcher): the launcher's, under Play (not in the Android app)
    const auto skip_row = [&] {
#if defined(LM_NATIVE) && !defined(__ANDROID__) && !defined(__SWITCH__)   // (the Switch's game cannot go back to it)
        row("Skip the launcher");
        player_changed |= OnOff("##skiplauncher", &p.skip_launcher);
        Note("From the next start, Polterscreen goes straight into the game. Quit to the launcher in the game's menu "
             "comes back here; so does an update waiting, or the game failing to start or crashing. Off by default.");
#endif
    };
    // The note over the rows that wait while it is on
    const auto original_note = [&](const char* what) {
        if (!original) return;
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored({0.69f, .61f, .96f, 1.f}, "%s", l.active ? "3DS mode is on (GAME tab)." : "In 3DS mode (GAME tab).");
        ImGui::PopTextWrapPos();
        Note(what);
        ImGui::Spacing();
    };

    {
        const auto default_focus = [&] {
            if (appearing) {
                ImGui::SetItemDefaultFocus();
            } else if (fresh) {   // (near the page's top, where tab_item scrolled it)
                ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
                ImGui::SetNavCursorVisible(true);
            }
        };
        if (tab_item("Game", 0)) {
            if (l.active) {
                DrawLauncher(l, label_width, default_focus, [&] {
                    original_row();
                    skip_row();
                });
                // The game reads the language when it starts: in the launcher only, as in the emulator-based 1.x
                row("Language");
                std::array<const char*, Languages.size()> names{};
                int language = 0;
                for (std::size_t i = 0; i < Languages.size(); ++i) {
                    names[i] = Languages[i].name;
                    if (Languages[i].value == p.language) language = static_cast<int>(i);
                }
                if (ImGui::Combo("##language", &language, names.data(), static_cast<int>(names.size()))) {
                    p.language = Languages[static_cast<std::size_t>(language)].value;
                    player_changed = true;
                }
                Note("The game's text.");
            }
            row("Volume");
            emulator_changed |= ImGui::SliderInt("##volume", &e.volume, 0, 100, "%d%%");
#ifdef LM_NATIVE
            if (!l.active) VolumeMeter();   // (the game's sound, while it runs)
#endif
#if defined(LM_NATIVE) && !defined(__ANDROID__)
            // polterscreen: Discord Rich Presence (runtime/lm/discord.cpp), on and off at once; only in a build with a Discord
            // application (none yet: the row did nothing)
            if (lm_discord_configured()) {
                row("Discord Rich Presence");
                player_changed |= OnOff("##discord", &p.discord_presence);
                Note("Your Discord profile shows that you're playing and where you are in the mansion. "
                     "It needs the Discord app open on this computer.");
            }
#endif
            // (2026-12-26, the user: "make it easier to hit biff by default ... like if you get a good swing going it
            // registers a hit on him": lm/cheats.cpp BiffHook)
            row("Punching bags hit when swung");
            player_changed |= OnOff("##biffswings", &p.biff_swings);
            Note("A punching bag in the Rec Room that you swing into Biff Atlas with the Poltergust 3000 hits him, as a "
                 "punched one does. Off: only a punched bag hits him, as in the original game (walk up to a bag and press X). "
                 "On by default.");
            if (l.active) {   // (the launcher's only: the last of its GAME tab's settings, closed by a line)
                // The game's four amiibo functions without an amiibo (lm/amiibo.cpp; 2026-12-22, the user: "add in the luigi's
                // mansion amiibo support function ... just have the functions work as options in the launcher")
                Section("AMIIBO");
                Note("What the game's amiibo do, without one: as if a Luigi, Boo, Toad or Mario amiibo had been read in the "
                     "lab (the game takes any of the 20 or so figures and cards of the four), from the start of each play. "
                     "Off by default.");
                row("Luigi");
                player_changed |= OnOff("##amiiboluigi", &p.amiibo_luigi);
                Note("A chance to revive once when Luigi's Health reaches zero in the mansion, and the furniture a Speedy "
                     "Spirit hides in lights up.");
                row("Boo");
                player_changed |= OnOff("##amiiboboo", &p.amiibo_boo);
                Note("The map shows where up to three Boos that escaped capture are.");
                row("Toad");
                player_changed |= OnOff("##amiibotoad", &p.amiibo_toad);
                Note("Talk to Toad to have Luigi's Health restored.");
                row("Mario");
                player_changed |= OnOff("##amiibomario", &p.amiibo_mario);
                Note("The mansion's Poison Mushrooms become Super Mushrooms, which restore Health.");
                ImGui::Spacing();
                ImGui::Separator();
            }
            if (!l.active) {   // (the launcher's is under Play, and its Save sync under Saves)
                original_row();
                DrawSaveSync(l, label_width);
            }

            ImGui::Spacing();
            const ImVec2 button{-FLT_MIN, 0.f};
            if (l.active) {
#ifdef __ANDROID__
                // polterscreen's Android app: no folders to open; a PC reaches this one over USB
                Note(("The user folder (saves, settings, game mods, texture packs, the game file and the native "
                      "code): " + l.folder + ". From a PC over USB: Android/data/io.github.gminustwo.polterscreen/files/user.")
                         .c_str());
#elif defined(__SWITCH__)
                Note("The user folder (saves, settings, game mods, texture packs, the game file and the native code) is "
                     "switch/polterscreen/user on the SD card.");
#else
                if (ImGui::Button("Open the user folder", button)) {
                    Act(OverlayAction::Kind::LauncherFolder);
                }
                Note(("Saves, settings, game mods and texture packs: " + l.folder).c_str());
#endif
                if (!l.discord.empty()) {   // the project's Discord server
                    if (ImGui::Button("Join the Polterscreen Discord", button)) {
                        Act(OverlayAction::Kind::LauncherDiscord);
                    }
                    Note("Chat and news. Bug reports go on GitHub Issues, from the REPORT tab.");
                }
            } else {
                if (ImGui::Button("Resume", button)) {
                    SetVisible(false);
                }
                default_focus();
                ImGui::BeginDisabled(!e.quick_saves);
                // polterscreen: beside each, its gamepad combo (Back + RB, Back + LB by default); choosing it counts down
                // five seconds and takes what is held then (overlay_host.cpp)
                ControlsSnapshot c;
                {
                    std::scoped_lock lock{mutex};
                    c = controls;
                }
                const float spacing = ImGui::GetStyle().ItemSpacing.x;
                const float combo_width = std::floor((ImGui::GetContentRegionAvail().x - spacing) * 0.45f);
                const auto quick = [&](const char* label, OverlayAction::Kind kind, int i) {
                    if (ImGui::Button(label, {ImGui::GetContentRegionAvail().x - combo_width - spacing, 0.f})) {
                        Act(kind);
                        SetVisible(false);
                    }
                    ImGui::SameLine();
                    const int row = ControlsSnapshot::ComboRow + i;
                    ImGui::PushID(row);
                    if (c.capturing == row) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                        if (ImGui::Button((ComboPrompt(c.combo_until, true) + "###combo").c_str(), {-FLT_MIN, 0.f})) {
                            Act(OverlayAction::Kind::CancelBind);
                        }
                        ImGui::PopStyleColor();
                    } else {
                        const std::string text = c.combos[i].empty() ? "Set a gamepad combo" : "Gamepad " + c.combos[i];
                        if (ImGui::Button((text + "###combo").c_str(), {-FLT_MIN, 0.f})) {
                            Act(OverlayAction::Kind::Bind, row);
                        }
                    }
                    ImGui::PopID();
                };
                quick("Quick save", OverlayAction::Kind::QuickSave, 0);
                quick("Quick load", OverlayAction::Kind::QuickLoad, 1);
                ImGui::EndDisabled();
                if (ImGui::Button("Restart", button)) {
                    Act(OverlayAction::Kind::Restart);
                    SetVisible(false);
                }
                if (!l.discord.empty()) {   // the project's Discord server, as in the launcher
                    if (ImGui::Button("Join the Polterscreen Discord", button)) {
                        Act(OverlayAction::Kind::LauncherDiscord);
                    }
                    Note("Opens the invite in your browser. Bug reports go on GitHub Issues, from the REPORT tab.");
                }
                if (l.quit_to_launcher) {   // started by a launcher's process: Quit ends the program, this goes back to it
                    if (ImGui::Button("Quit to the launcher", button)) {
                        Act(OverlayAction::Kind::QuitToLauncher);
                        SetVisible(false);
                    }
                }
            }
            if (ImGui::Button("Quit", button)) {
                Act(OverlayAction::Kind::Quit);
            }
            end_tab_item();
        }
        if (tab_item("Co-op", 1)) {   // Gooigi's co-op with a second copy (2026-12-25): runtime/uds.c, uds_online.c
#ifdef __SWITCH__
            Note("Co-op isn't available in the Switch build.");
#else
            Note(uds_online_available()
                     ? "Play the lab's Play Co-op with a friend as Gooigi: on this network by itself, by the host's address, "
                       "or online through a room code. Choose Play Co-op in the lab, then Create a room or Search for a room."
                     : "Play the lab's Play Co-op with a friend as Gooigi: on this network by itself, or by the host's "
                       "address. Choose Play Co-op in the lab, then Create a room or Search for a room.");
            {   // The player's name: the one the other player sees. Typed only once chosen (A, Enter or a click): a Steam
                // Deck's keyboard comes up then; A or Enter keeps it, B or Esc puts it back
                static char name[64];
                static bool editing = false;
                if (!editing) std::snprintf(name, sizeof name, "%s", p.player_name.c_str());
                row("Player name");
                ImGui::InputTextWithHint("##playername", "Player", name, sizeof name, ImGuiInputTextFlags_CallbackEdit, LimitName);
                ChooseToType();
                default_focus();
                editing = ImGui::IsItemActive();
                if (ImGui::IsItemDeactivated()) {
                    std::string typed = name;
                    while (!typed.empty() && typed.back() == ' ') typed.pop_back();
                    while (!typed.empty() && typed.front() == ' ') typed.erase(typed.begin());
                    if (typed != p.player_name) {
                        p.player_name = typed;
                        player_changed = true;
                    }
                }
                Note("The name the other player sees in the co-op menus, up to 10 characters (empty: Player). A change "
                     "shows from the next room.");
            }
            {   // Local play over the internet: the hosts a search asks besides this network's (uds.c)
                static char addr[256];
                static bool editing = false;
                if (!editing) std::snprintf(addr, sizeof addr, "%s", p.join_address.c_str());
                row("Join address");
                ImGui::InputTextWithHint("##joinaddress", "the host's address", addr, sizeof addr);
                ChooseToType();
                editing = ImGui::IsItemActive();
                if (ImGui::IsItemDeactivated()) {
                    std::string typed = addr;
                    while (!typed.empty() && typed.back() == ' ') typed.pop_back();
                    while (!typed.empty() && typed.front() == ' ') typed.erase(typed.begin());
                    if (typed != p.join_address) {
                        p.join_address = typed;
                        player_changed = true;
                    }
                }
                Note("Search for a room finds the rooms on this network by itself. To join one over the internet without "
                     "a room code, type the host's address here (several: separate them with commas). The host's router "
                     "must forward UDP port 46130 to the host's computer.");
            }
            if (uds_online_available()) {   // online rooms through the port's room service: no router setup
                static const char* const modes[] = {"Off: this network only", "On: direct first, else the relay",
                                                    "On: private relay"};
                row("Online play");
                if (ImGui::Combo("##onlinemode", &p.online_mode, modes, 3)) player_changed = true;
                Note("Co-op over the internet with no router setup: a room you create gets a code to give your friend. "
                     "The private relay (Cloudflare's) carries both players' play and keeps your addresses private; "
                     "direct first connects the two copies straight to each other when it can (each can then see the "
                     "other's IP address) and may save a little ping. Private relay by default.");
                if (p.online_mode) {
                    static char code[16];
                    static bool editing = false;
                    if (!editing) std::snprintf(code, sizeof code, "%s", p.room_code.c_str());
                    row("Room code");
                    ImGui::InputTextWithHint("##roomcode", "a friend's room code", code, sizeof code, ImGuiInputTextFlags_CharsUppercase);
                    ChooseToType();
                    editing = ImGui::IsItemActive();
                    if (ImGui::IsItemDeactivated()) {
                        std::string typed;
                        for (const char* c = code; *c; ++c)
                            if ((*c >= '0' && *c <= '9') || (*c >= 'A' && *c <= 'Z')) typed += *c;
                        if (typed != p.room_code) {
                            p.room_code = typed;
                            player_changed = true;
                        }
                    }
                    Note("To join a friend's room, type the code their menu shows, then choose Search for a room: their "
                         "room shows up there. Leave it empty to see the public rooms instead.");
                    row("Public rooms");
                    player_changed |= OnOff("List the rooms I create for everyone##onlinepublic", &p.online_public);
                    Note("On: the rooms you create show up in every player's Search for a room. Off: only a player with "
                         "the code can join.");
                    char room[8] = "";
                    int players = 0, max = 0;
                    if (uds_online_room(room, sizeof room, &players, &max)) {
                        row("Your room");
                        ImGui::Text("%s   (%d of %d players)", room, players, max);
                        Note("Give this code to the friend you want to play with.");
                    }
                    char status[96] = "";
                    uds_online_status(status, sizeof status);
                    if (status[0]) Note((std::string("The room service: ") + status + ".").c_str());
                }
            }
#endif
            end_tab_item();
        }
        if (tab_item("Display", 2)) {
            original_note("It shows the 3DS's 5:3 view: widescreen, ultrawide, Fill 16:10 and 4:3 mode wait until it's "
                          "off.");
            if (e.deck_preset) {
                const bool in_use = e.resolution == 3 && e.vsync && p.frame_rate == 60;
                if (ImGui::Button("Steam Deck: 3x resolution, 60 FPS, V-Sync", {-FLT_MIN, 0.f})) {
                    e.resolution = 3;
                    e.vsync = true;
                    emulator_changed = true;
                    p.frame_rate = 60;
                    player_changed = true;
                }
                default_focus();
                Note(in_use ? "In use: 3x internal resolution, 60 FPS, V-Sync. For even frames, set the Deck's refresh "
                              "rate to 60 Hz (Quick Access menu, Performance)."
                            : "Sets 3x internal resolution (the Deck's 720p), 60 FPS and V-Sync. For even frames, set "
                              "the Deck's refresh rate to 60 Hz (Quick Access menu, Performance).");
                ImGui::Spacing();
            }
            // Minimum, Medium, High, Ultra, or Custom: the player's own values, brought back once a preset replaced them
            row("Video preset");
            const int preset = VideoPresetOf(p, e);
            if (ImGui::BeginCombo("##preset", preset >= 0 ? VideoPresets[preset].name : "Custom")) {
                for (int i = 0; i < static_cast<int>(VideoPresets.size()); ++i) {
                    if (ImGui::Selectable(VideoPresets[i].name, preset == i) && preset != i) {
                        ApplyVideoPreset(VideoPresets[i], p, e);
                        emulator_changed = player_changed = true;
                    }
                    if (preset == i) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::BeginDisabled(!p.custom_video);
                if (ImGui::Selectable("Custom", preset < 0) && preset >= 0) {
                    e.resolution = std::clamp(p.custom_resolution, 0, e.max_resolution);
                    if (e.aniso_option) {
                        e.aniso = AnisoChoice(p.custom_aniso);
                    }
                    if (e.performance_options) {
                        e.fsr = p.custom_fsr;
                        e.power_saving = p.custom_power_saving;
                    }
                    p.frame_rate = p.custom_frame_rate;
                    emulator_changed = player_changed = true;
                }
                ImGui::EndDisabled();
                if (preset < 0) {
                    ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            if (!e.deck_preset) {
                default_focus();
            }
            {
                const int shown = VideoPresetOf(p, e);
                Note(shown >= 0 ? VideoPresetNote(VideoPresets[shown], e).c_str()
                     : e.performance_options
                         ? "Custom: the internal resolution, anisotropic filtering, upscaling, frame rate and the "
                           "options for slower computers as you set them below. They are kept when you choose a "
                           "preset: Custom brings them back."
                         : "Custom: the internal resolution and frame rate as you set them below. They are kept when "
                           "you choose a preset: Custom brings them back.");
            }
            row("Fullscreen");
            emulator_changed |= OnOff("##fullscreen", &e.fullscreen);
            if (e.displays.size() > 1 || !e.display.empty()) {
                row("Display");
                std::string shown = "Automatic";
                if (!e.display.empty()) {
                    shown = e.display + " (not connected)";
                    for (const auto& [name, label] : e.displays) {
                        if (name == e.display) shown = label;
                    }
                }
                if (ImGui::BeginCombo("##display", shown.c_str())) {
                    if (ImGui::Selectable("Automatic", e.display.empty())) {
                        e.display.clear();
                        emulator_changed = true;
                    }
                    for (const auto& [name, label] : e.displays) {
                        if (ImGui::Selectable(label.c_str(), name == e.display)) {
                            e.display = name;
                            emulator_changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                Note("The display the game opens on, for a TV or a pair of glasses beside your main one. Automatic, "
                     "or when it isn't connected: your main display. The launcher stays on the main one.");
            }
            ImGui::BeginDisabled(original);
            ImGui::BeginDisabled(p.aspect_4_3);   // (4:3 mode has the 3DS's width: these wait while it is on)
            // Ultrawide widens the 16:9 view: on, it turns Widescreen on; Widescreen off turns it off
            row("Widescreen (16:9)");
            if (OnOff("##widescreen", &p.widescreen)) {
                player_changed = true;
                p.ultrawide = p.ultrawide && p.widescreen;
                p.fill_16_10 = p.fill_16_10 && p.widescreen;
            }
            if (e.ultrawide_option) {
                row("Ultrawide (up to 32:9)");
                if (OnOff("##ultrawide", &p.ultrawide)) {
                    player_changed = true;
                    p.widescreen = p.widescreen || p.ultrawide;
                }
                Note("In play, a window wider than 16:9 shows more of the room. It needs Widescreen "
                     "(16:9), which it turns on.");
                // #38: the same below 16:9, down to 16:10
                row("Fill 16:10 screens");
                if (OnOff("##fill1610", &p.fill_16_10)) {
                    player_changed = true;
                    p.widescreen = p.widescreen || p.fill_16_10;
                }
                Note("In play, a window taller than 16:9, down to 16:10 (Steam Deck, most laptops, a Mac in "
                     "fullscreen), shows more of the room above and below instead of bars. It needs Widescreen "
                     "(16:9), which it turns on.");
            }
            ImGui::EndDisabled();
            if (e.ultrawide_option) {
                row("4:3 mode");
                player_changed |= OnOff("##aspect43", &p.aspect_4_3);
                Note("A 4:3 view: the 3DS's width with a quarter more of the room above and below. It fills a 4:3 "
                     "screen, with bars at the sides of a wider one. Widescreen, ultrawide and Fill 16:10 wait while "
                     "it's on.");
            }
            ImGui::EndDisabled();
            if (e.hdr_option) {
                row("HDR");
                bool hdr = p.hdr && e.hdr_option == 2;
                ImGui::BeginDisabled(e.hdr_option < 2);
                if (OnOff("##hdr", &hdr)) {
                    p.hdr = hdr;
                    player_changed = true;
                }
                ImGui::EndDisabled();
                if (e.hdr_option < 2) {
                    Note("Turn on Use HDR in Windows' display settings first.");
                }
                if (hdr) {
                    row("HDR highlights");
                    int peak = static_cast<int>(p.hdr_peak > 0.f ? p.hdr_peak : e.display_peak);
                    if (ImGui::SliderInt("##hdrpeak", &peak, 400, 4000, "%d nits")) {
                        p.hdr_peak = static_cast<float>(peak);
                        player_changed = true;
                    }
                    row("HDR paper white");
                    int paper = static_cast<int>(p.hdr_paper > 0.f ? p.hdr_paper : e.display_paper);
                    if (ImGui::SliderInt("##hdrpaper", &paper, 80, 500, "%d nits")) {
                        p.hdr_paper = static_cast<float>(paper);
                        player_changed = true;
                    }
                    Note("Highlights: the brightest lights and glows. Paper white: the game's white, menus and HUD.");
                    // 2026-11-15, the user: a reset to the defaults (0: the display's peak up to 1000 nits, and the
                    // brightness Windows gives SDR content)
                    if (p.hdr_peak > 0.f || p.hdr_paper > 0.f) {
                        row("");
                        if (ImGui::Button("Reset HDR to the defaults", {ImGui::GetContentRegionAvail().x, 0.f})) {
                            p.hdr_peak = p.hdr_paper = 0.f;
                            player_changed = true;
                        }
                        char note[160];
                        std::snprintf(note, sizeof note,
                                      "The defaults: highlights at %d nits (the display's peak, up to 1000), paper white "
                                      "at %d nits (Windows' SDR content brightness).",
                                      static_cast<int>(e.display_peak), static_cast<int>(e.display_paper));
                        Note(note);
                    }
                }
            }
            if (e.stereo_option) {   // polterscreen: stereoscopic 3D (#17), the presenter's (video.c) with Vulkan only
                const bool vulkan = e.renderer_active != 2;
                row("Stereoscopic 3D");
                ImGui::BeginDisabled(!vulkan);
                if (ImGui::Combo("##stereo", &p.stereo, StereoNames.data(), static_cast<int>(StereoNames.size()))) {
                    player_changed = true;
                }
                ImGui::EndDisabled();
                Note(!vulkan ? "Needs Vulkan: set Graphics API to Automatic or Vulkan, then restart."
                             : "The game's own 3D, as a 3DS shows it with its 3D slider up, for 3D TVs, Acer SpatialLabs "
                               "displays and VR headsets. Half width squeezes each eye into half the screen (3D TVs, "
                               "SpatialLabs). Full width gives each eye half the window at its own shape (VR players, "
                               "a window twice as wide). The launcher itself stays flat.");
                if (p.stereo && vulkan) {
                    row("3D depth");
                    int depth = static_cast<int>(std::lround(p.stereo_depth * 100.f));
                    if (ImGui::SliderInt("##stereodepth", &depth, static_cast<int>(StereoDepthMin * 100.f),
                                         static_cast<int>(StereoDepthMax * 100.f), "%d%%")) {
                        p.stereo_depth = static_cast<float>(depth) / 100.f;
                        player_changed = true;
                    }
                    row("Swap eyes");
                    player_changed |= OnOff("##stereoswap", &p.stereo_swap);
                    Note("3D depth is the 3DS's 3D slider: 100% is its top, and up to 300% goes deeper than a 3DS can, "
                         "for large 3D displays and VR. Swap eyes puts the right eye's picture on the left, for "
                         "cross-eyed viewing or a display that takes the eyes the other way round.");
                }
            }
            if (e.bloom_option) {   // polterscreen's picture: anti-aliasing, texture packs' filtering, color (#51, #25)
                row("Anti-aliasing (FXAA)");
                player_changed |= OnOff("##fxaa", &p.fxaa);
                Note("Smooths the game's jagged edges, before the picture is scaled to the window. A higher internal "
                     "resolution smooths them too, at a higher cost.");
                row("Smooth texture packs");
                player_changed |= OnOff("##smoothpacks", &p.smooth_packs);
                Note("A texture pack's textures filtered smoothly, also where the game shows its own with sharp "
                     "pixels.");
                row("GameCube colors");
                player_changed |= OnOff("##gccolors", &p.gc_colors);
                Note("The rooms' warm light toward the GameCube game's colors: whites, skin and wood less yellow and "
                     "orange. Off: the colors as the 3DS game draws them. The menus and the HUD keep theirs.");
                auto percent = [&](const char* label, const char* id, float& value) {
                    row(label);
                    int v = static_cast<int>(std::lround(value * 100.f));
                    if (ImGui::SliderInt(id, &v, 50, 150, "%d%%")) {
                        value = static_cast<float>(v) / 100.f;
                        player_changed = true;
                    }
                };
                percent("Brightness", "##brightness", p.brightness);
                percent("Contrast", "##contrast", p.contrast);
                percent("Saturation", "##saturation", p.saturation);
                if (p.brightness != 1.f || p.contrast != 1.f || p.saturation != 1.f) {
                    row("");
                    if (ImGui::Button("Colors as the game draws them", {ImGui::GetContentRegionAvail().x, 0.f})) {
                        p.brightness = p.contrast = p.saturation = 1.f;
                        player_changed = true;
                    }
                }
            }
            row("Internal resolution");
            const int resolutions =
                std::clamp(e.max_resolution + 1, 2, static_cast<int>(ResolutionNames.size()));
            int resolution = std::clamp(e.resolution, 0, resolutions - 1);
            if (ImGui::Combo("##resolution", &resolution, ResolutionNames.data(), resolutions)) {
                e.resolution = resolution;
                emulator_changed = true;
            }
            if (e.aniso_option) {
                row("Anisotropic filtering");
                int aniso = static_cast<int>(
                    std::find(AnisoChoices.begin(), AnisoChoices.end(), AnisoChoice(e.aniso)) - AnisoChoices.begin());
                if (ImGui::Combo("##aniso", &aniso, AnisoNames.data(), static_cast<int>(AnisoNames.size()))) {
                    e.aniso = AnisoChoices[aniso];
                    emulator_changed = true;
                }
            }
            if (e.performance_options) {
                // FSR 1 sharpens the picture to the window's size in two passes there; linear is one plain stretch
                row("Upscaling");
                static constexpr std::array<const char*, 2> upscaling{"FSR 1 (sharper)", "Linear (lighter)"};
                int filter = e.fsr ? 0 : 1;
                if (ImGui::Combo("##upscaling", &filter, upscaling.data(), static_cast<int>(upscaling.size()))) {
                    e.fsr = filter == 0;
                    emulator_changed = true;
                }
            }
            row("Frame rate");
            const auto& choices = FrameRate::Choices;
            int rate = static_cast<int>(std::find(choices.begin(), choices.end(), p.frame_rate) -
                                        choices.begin());
            if (ImGui::Combo("##framerate", &rate, FrameRateNames.data(),
                             static_cast<int>(FrameRateNames.size())) &&
                rate < static_cast<int>(choices.size())) {
                p.frame_rate = choices[rate];
                player_changed = true;
            }
            Note("The game runs at 30 frames a second. Above that, the pictures between two of its frames are made from both: "
                 "the game plays just as it does at 30.");
            row("V-Sync");
            emulator_changed |= OnOff("##vsync", &e.vsync);
            row("Show FPS");
            player_changed |= OnOff("##fps", &p.show_fps);
            row("Menu size");
            player_changed |= ImGui::SliderFloat("##menu", &p.menu_scale, .7f, 1.5f, "%.2f");
            if (e.performance_options) {
                ImGui::Spacing();
                ImGui::SeparatorText("For slower computers");
                row("Power-saving waits");
                emulator_changed |= OnOff("##powersaving", &e.power_saving);
                Note("While the game waits (for the next frame, for the graphics), it sleeps instead of checking in a "
                     "loop: more of a slow processor for the game, and on a handheld or laptop more power for the "
                     "graphics. On by default with 4 processor threads or fewer.");
                row("Texture pack size");
                static constexpr std::array<const char*, 3> sizes{"Full", "Half (a quarter of the memory)",
                                                                  "Quarter (a sixteenth)"};
                int size = e.texture_detail >= 4 ? 2 : e.texture_detail >= 2 ? 1 : 0;
                if (ImGui::Combo("##packsize", &size, sizes.data(), static_cast<int>(sizes.size()))) {
                    e.texture_detail = size == 2 ? 4 : size == 1 ? 2 : 1;
                    emulator_changed = true;
                }
                if (!l.active && e.texture_detail != e.texture_detail_running) {
                    ImGui::TextColored({.53f, .89f, .6f, 1.f}, "Restart the game to load the packs at this size.");
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Restart now##packsize")) {
                        Act(OverlayAction::Kind::Restart);
                        SetVisible(false);
                    }
                } else {
                    Note("Texture pack images are shrunk as they load, never below the game's own size: less graphics "
                         "memory and less to upload, for graphics with 2 GB or less. Applies when the game starts.");
                }
                if (e.renderer_option) {
                    row("Graphics API");
                    static constexpr std::array<const char*, 3> apis{"Automatic", "Vulkan", "OpenGL"};
                    if (ImGui::Combo("##renderer", &e.renderer, apis.data(), static_cast<int>(apis.size()))) {
                        emulator_changed = true;
                    }
                    if (!l.active && e.renderer != e.renderer_running) {
                        ImGui::TextColored({.53f, .89f, .6f, 1.f}, "Restart the game to use it.");
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Restart now##renderer")) {
                            Act(OverlayAction::Kind::Restart);
                            SetVisible(false);
                        }
                    } else {
                        Note(e.renderer_active == 2
                                 ? "In use: OpenGL, for graphics without Vulkan 1.3 (no HDR with it). Automatic uses "
                                   "Vulkan where it can."
                                 : "Automatic uses Vulkan where the graphics have Vulkan 1.3, else OpenGL 3.3 (no HDR "
                                   "with it).");
                    }
                }
            }
            end_tab_item();
        }
        if (tab_item("HUD", 3)) {
            original_note("The HUD and the menus are the game's own, on the touch screen: these rows are for the single "
                          "screen, and wait until it's off.");
            ImGui::BeginDisabled(original);
            row("Show the HUD");
            player_changed |= OnOff("##showhud", &p.show_hud);
            if (!original) default_focus();
            Note("Luigi's health, the element in the Poltergust, the Boo Radar and the money you find. Off: the picture alone; "
                 "messages and menus still show.");
            row("HUD size");
            player_changed |= ImGui::SliderFloat("##hudsize", &p.hud_size, .5f, 1.25f, "%.2f");
            if (e.ultrawide_option) {
                row("HUD within 16:9");
                player_changed |= OnOff("##hud169", &p.hud_within_16_9);
                Note("In a view wider than 16:9 (21:9, 32:9), the HUD and the map keep to the corners of its middle 16:9 "
                     "instead of the window's.");
            }
            Section("THE MANSION'S MAP");
            row("In play");
            static constexpr std::array<const char*, 4> places{"Off", "Upper left", "Upper right", "Lower left"};
            int place = std::clamp(p.map_place + 1, 0, 3);
            if (ImGui::Combo("##mapplace", &place, places.data(), static_cast<int>(places.size()))) {
                p.map_place = place - 1;
                player_changed = true;
            }
            Note("The Game Boy Horror's map of the floor you are on, small in a corner of the view. The lower right is the "
                 "health's.");
            ImGui::BeginDisabled(p.map_place < 0);
            row("Size");
            player_changed |= ImGui::SliderFloat("##mapsize", &p.map_size, .5f, 1.5f, "%.2f");
            row("Opacity");
            player_changed |= ImGui::SliderFloat("##mapopacity", &p.map_opacity, .3f, 1.f, "%.2f");
            ImGui::EndDisabled();
            Section("THE GAME BOY HORROR");
            row("Its size");
            player_changed |= ImGui::SliderFloat("##panel", &p.panel_scale, .6f, 1.f, "%.2f");
            Note("Opened over the view: the treasures you have, the map and the Ghost Guide.");
            row("Behind it");
            player_changed |= ImGui::SliderFloat("##backdrop", &p.menu_backdrop, 0.f, .9f, "%.2f");
            Note("How much the game behind is darkened while it is open.");
            ImGui::EndDisabled();
            end_tab_item();
        }
        if (tab_item("Controls", 4)) {
            player_changed |= DrawControls(p, scale, label_width, default_focus);
            end_tab_item();
        }
        if (tab_item("Mods", 5)) {
            DrawGameMods(default_focus);
            end_tab_item();
        }
        if (tab_item("Textures", 6)) {
            DrawTexturePacks(label_width, default_focus);
            end_tab_item();
        }
        if (tab_item("Cheats", 7)) {
            row("Infinite health");
            player_changed |= OnOff("##health", &p.infinite_health);
            default_focus();
            Note("Luigi loses no health.");
            row("Infinite elements");
            player_changed |= OnOff("##element", &p.infinite_element);
            Note("The fire, water or ice in the Poltergust 3000 never runs out.");
            row("Walk twice as fast");
            player_changed |= OnOff("##fastwalk", &p.fast_walk);
            Note("Luigi walks at twice his speed, with the Poltergust on too.");
            row("No frights");
            player_changed |= OnOff("##nofright", &p.no_fright);
            Note("Luigi doesn't flinch when a ghost appears, so he can move and act at once.");
            row("Instant capture");
            player_changed |= OnOff("##capture", &p.instant_capture);
            Note("A ghost the Poltergust 3000 is pulling loses all its health at once and is caught.");
            // (2026-12-26, the user: "instead of the biff cheat just add a hint in the cheat box there instead bc it wasn't
            // obviously you were supposed to hit triangle there"; the game's X, named for the device in use)
            Section("HINT");
            Note(ButtonGlyphs::Keys("Biff Atlas, the weightlifter in the Rec Room: stand by a punching bag, facing it with "
                                    "him on its far side, and press {X} to punch it into him. Three hits knock him down; "
                                    "then vacuum him up.").c_str());
            end_tab_item();
        }
        if (tab_item("Achievements", 8)) {
            DrawAchievements(default_focus);
            end_tab_item();
        }
        if (tab_item("Boos", 9)) {
            DrawBoos(l.active, default_focus);
            end_tab_item();
        }
        if (l.report_tab && tab_item("Report", 10)) {
            if (fresh) {
                Act(OverlayAction::Kind::LauncherReportLogs);   // (the logs as they are now)
                report_logs_pending = l.report_logs.empty();     // (the game's menu reads them when the tab first opens)
            }
            DrawReport(l, label_width, default_focus);
            end_tab_item();
        }
    }
    requested_tab = -1;

    ImDrawList* draw = ImGui::GetWindowDrawList();
    {   // the chosen row: a band of the theme's light behind it across the column, its line at the left (the pad's or the
        // keyboard's focus, only for a row there this frame)
        ImGuiContext& g = *GImGui;
        ImGuiWindow* nav = g.NavWindow;
        if (page_window && nav == page_window && g.NavId && g.NavIdIsAlive && g.NavCursorVisible) {
            const ImRect r = ImGui::WindowRectRelToAbs(nav, nav->NavRectRel[g.NavLayer]);
            if (r.GetWidth() > 4.f && r.GetHeight() > 4.f) {
                if (note_card.title.empty())   // (a row with no note: its label on the card all the same)
                    for (const auto& [y, label] : note_card.labels)
                        if (y >= r.Min.y - 4.f && y <= r.Max.y) note_card.title = label;
                const float pad = 5.f * scale, x0 = column_x - 10.f * scale, x1 = column_x + column_w;
                draw->PushClipRect({x0, nav->InnerClipRect.Min.y}, {x1, nav->InnerClipRect.Max.y}, true);
                draw->AddRectFilled({x0, r.Min.y - pad}, {x1, r.Max.y + pad}, Theme::Fade(Theme::Accent, .13f * ease), 6.f * scale);
                draw->AddRectFilled({x0, r.Min.y - pad}, {x0 + 3.f * scale, r.Max.y + pad}, Theme::Fade(Theme::Chosen, ease));
                draw->PopClipRect();
            }
        }
    }
    if (card) {   // the card: what the chosen row does, its label over it, on the theme's panel
        const ImVec2 a{card_x, top}, b{card_x + card_w, bottom};
        draw->PushClipRectFullScreen();   // (the edge's glow stands outside it)
        Theme::Panel(draw, a, b, 26.f * scale, Theme::Fade(Theme::PanelTop, ease), Theme::Fade(Theme::PanelBottom, ease),
                     Theme::Fade(Theme::Accent, .75f * ease), 1.5f * scale);
        draw->PopClipRect();
        const float pad = 26.f * scale, wrap = card_w - 2.f * pad;
        ImFont* font = ImGui::GetFont();
        const float size = ImGui::GetFontSize();
        float y = a.y + pad;
        draw->PushClipRect({a.x + 4.f * scale, a.y + 4.f * scale}, {b.x - 4.f * scale, b.y - 4.f * scale}, true);
        if (!note_card.title.empty()) {
            const float big = size * 1.3f;
            draw->AddText(font, big, {a.x + pad, y}, Theme::Fade(Theme::Accent, ease), note_card.title.c_str(), nullptr, wrap);
            y += font->CalcTextSizeA(big, FLT_MAX, wrap, note_card.title.c_str()).y + size * .5f;
            Theme::Rule(draw, a.x + pad, b.x - pad, y - size * .2f, Theme::Fade(Theme::Accent, .4f * ease));
            y += size * .3f;
        }
        const char* text = !note_card.text.empty() ? note_card.text.c_str() : note_card.title.empty() ? "What the row you're on does shows here." : "";
        draw->AddText(font, size, {a.x + pad, y}, Theme::Fade(note_card.text.empty() ? Theme::Fade(Theme::TextDim, .6f) : Theme::TextDim, ease),
                      text, nullptr, wrap);
        draw->PopClipRect();
    }
    {   // the bottom line: POLTERSCREEN, the game and the page at the left, the controls at the right (fitted to the room:
        // narrower gaps, then smaller; a PlayStation pad's "Create + Options or F1 close" was long)
        const float y = view.y - foot_h * .5f;
        Theme::Rule(draw, margin, view.x - margin, view.y - foot_h, Theme::Fade(Theme::Accent, .35f * ease));
        const float px = 15.f * scale, track = 3.f * scale;
        float x = margin + Theme::Text(draw, Theme::title_font, px * 1.25f, {margin, y}, Theme::Fade(Theme::Accent, ease), "POLTERSCREEN",
                                       track, Theme::Fade(Theme::Chosen, .18f * ease));
        x += 16.f * scale;
        x += Theme::Text(draw, Theme::title_font, px, {x, y}, Theme::Fade(Theme::TextDim, ease), "LUIGI'S MANSION", track) + 14.f * scale;
        x += Theme::Text(draw, Theme::title_font, px, {x, y}, Theme::Fade(Theme::Chosen, .85f * ease), l.active ? "LAUNCHER" : "SETTINGS", track);
        const char* wide = l.active ? "{MenuChoose} choose     {Tabs} tabs"
                                    : "{MenuChoose} choose     {MenuBack} back     {Tabs} tabs     {Close} close";
        const char* narrow = l.active ? "{MenuChoose} choose   {Tabs} tabs"
                                      : "{MenuChoose} choose   {MenuBack} back   {Tabs} tabs   {Close} close";
        const float room = view.x - margin - (x + 30.f * scale);
        std::string help = ButtonGlyphs::Keys(wide);
        if (ImGui::CalcTextSize(help.c_str()).x > room) help = ButtonGlyphs::Keys(narrow);
        const float width = ImGui::CalcTextSize(help.c_str()).x, k = width > room ? std::max(.6f, room / width) : 1.f;
        const float size = ImGui::GetFontSize() * k;
        draw->AddText(ImGui::GetFont(), size, {view.x - margin - width * k, y - size * .5f}, ImGui::GetColorU32(ImGuiCol_TextDisabled), help.c_str());
    }
    note_card.on = false;   // (the name box, popups: their notes where they are)
    ImGui::End();
    ImGui::PopStyleVar();
    const bool phone_up = DrawPhoneCode(scale, ease);

    // Video settings that make no preset are the player's own (set by hand, the Steam Deck button, an older version's
    // settings.ini): kept, so the Video preset row's Custom brings them back after a preset replaced them
    if (VideoPresetOf(p, e) < 0 &&
        (!p.custom_video || p.custom_resolution != e.resolution || p.custom_aniso != e.aniso ||
         p.custom_fsr != e.fsr || p.custom_frame_rate != p.frame_rate ||
         p.custom_power_saving != e.power_saving)) {
        p.custom_video = true;
        p.custom_resolution = e.resolution;
        p.custom_aniso = e.aniso;
        p.custom_fsr = e.fsr;
        p.custom_frame_rate = p.frame_rate;
        p.custom_power_saving = e.power_saving;
        player_changed = true;
    }

    {
        std::scoped_lock lock{mutex};
        player = p;
        emulator = e;
    }
    if (player_changed) {
        PlayerChanged(p.widescreen != before.widescreen || p.ultrawide != before.ultrawide || p.fill_16_10 != before.fill_16_10 ||
                      p.aspect_4_3 != before.aspect_4_3 ||
                      p.panel_scale != before.panel_scale);
        if (p.frame_rate != before.frame_rate) {
            Act(OverlayAction::Kind::FrameRate);
        }
    }
    if (emulator_changed) {
        EmulatorChanged();
    }

    // The focus shown from the start, so Enter, Space or the pad's button works on the focused button at once
    // (ImGui hides it until a direction is pressed, and ignores activation while it is hidden).
    if (appearing) {
        ImGui::SetNavCursorVisible(true);
    }

    // Back out of the menu with B (the bottom face button) or Escape when nothing is being edited.
    if (!phone_up && !ImGui::IsAnyItemActive() && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false) ||
                                      ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                                      ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false) ||
                                      ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false))) {
        SetVisible(false);
    }
}

void Overlay::DrawLauncher(const LauncherSnapshot& l, float label_width,
                           const std::function<void()>& default_focus, const std::function<void()>& after_play) {
    using Code = LauncherSnapshot::Code;
    using Update = LauncherSnapshot::Update;
    const auto& style = ImGui::GetStyle();
    const ImVec4 good{.53f, .89f, .6f, 1.f}, bad{1.f, .55f, .45f, 1.f}, accent{0.69f, .61f, .96f, 1.f};
    // A newer release (polterscreen's launcher looks when it starts): put in place here, or its page
    if (l.update != Update::None) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(accent, "Polterscreen %s is available.", l.update_version.c_str());
        ImGui::PopTextWrapPos();
        const float half = (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x) / 2.f;
        if (l.update == Update::Working) {
            if (l.update_progress >= 0.f) {
                ImGui::ProgressBar(l.update_progress, {-FLT_MIN, 0.f});
            }
        } else if (l.update_installable) {
            if (ImGui::Button(l.update == Update::Failed ? "Try again" : "Update now", {half, 0.f})) {
                Act(OverlayAction::Kind::LauncherUpdate);
            }
            ImGui::SameLine();
            if (ImGui::Button("What's new", {half, 0.f})) {
                Act(OverlayAction::Kind::LauncherUpdatePage);
            }
        } else if (ImGui::Button("Open the download page", {-FLT_MIN, 0.f})) {
            Act(OverlayAction::Kind::LauncherUpdatePage);
        }
        if (!l.update_note.empty()) {
            ImGui::PushTextWrapPos(0.f);
            if (l.update == Update::Failed) {
                ImGui::TextColored(bad, "%s", l.update_note.c_str());
            } else {
                Note(l.update_note.c_str());
            }
            ImGui::PopTextWrapPos();
        }
        ImGui::Separator();
        ImGui::Spacing();
    }
    // Play: the first and largest button, focused when it can start the game
    ImGui::BeginDisabled(!l.can_play);
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
    if (ImGui::Button("Play", {-FLT_MIN, ImGui::GetFrameHeight() * 1.7f})) {
        Act(OverlayAction::Kind::LauncherPlay);
    }
    CardTitle("Play");
    if (note_card.on) Note("Starts the game with these settings.");   // (the card's only: under it, it would say nothing new)
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    // Focused too when it becomes possible after the page showed (the game file and the native code still being
    // looked at in its first frame left the focus on the GAME tab: the pad's A chose the tab, 2026-12-05), and when
    // the launcher comes back after a game
    // (ImGui's first pick of a newly shown window, a frame later, could take the focus back to the tab: Play takes it
    // again for the next frames until it holds, then never against the player's own moves)
    static bool could_play = false;
    static int play_focus_frames = 0;
    if (ImGui::IsWindowAppearing() || (l.can_play && !could_play)) play_focus_frames = 30;
    if (l.can_play) {
        default_focus();
        const ImGuiID play = ImGui::GetItemID();
        if (play_focus_frames > 0) {
            play_focus_frames--;
            if (ImGui::GetFocusID() == play) {
                play_focus_frames = 0;
            } else {
                ImGui::SetFocusID(play, ImGui::GetCurrentWindow());
                ImGui::SetNavCursorVisible(true);
            }
        }
    }
    could_play = l.can_play;
    after_play();
    ImGui::Spacing();

    // The game file: typed or chosen with the file dialog
    if (l.game != game_input_from) {
        game_input_from = l.game;
        std::snprintf(game_input.data(), game_input.size(), "%s", l.game.c_str());
    }
    Label("Game file", label_width);
    const float browse = l.can_browse ? ImGui::CalcTextSize("Browse...").x + style.FramePadding.x * 2.f : 0.f;
    ImGui::SetNextItemWidth(l.can_browse ? -(browse + style.ItemSpacing.x) : -FLT_MIN);
    ImGui::InputTextWithHint("##game", "Luigi's Mansion (USA), a decrypted .3ds, .cci, .cxi or .zcci", game_input.data(),
                             game_input.size());
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Act(OverlayAction::Kind::LauncherGame, 0, game_input.data());
    }
    if (!l.can_play && l.game.empty()) {
        default_focus();
    }
    if (l.can_browse) {
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) {
            Act(OverlayAction::Kind::LauncherBrowse);
        }
    }
    // polterscreen's Android app (#27): the copy of the file chosen with Browse..., or how it ended
    const auto import_line = [&](int what) {
        if (l.import_what != what || (l.import_progress < 0.f && l.import_note.empty())) {
            return false;
        }
        ImGui::SetCursorPosX(label_width);
        if (l.import_progress >= 0.f) {
            ImGui::ProgressBar(l.import_progress, {ImGui::GetContentRegionAvail().x, 0.f}, l.import_note.c_str());
        } else {
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextColored(l.import_bad ? bad : good, "%s", l.import_note.c_str());
            ImGui::PopTextWrapPos();
        }
        return true;
    };
    const bool game_import = import_line(0);
    if (!l.game_note.empty() && !(game_import && l.import_progress >= 0.f)) {
        ImGui::SetCursorPosX(label_width);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(bad, "%s", l.game_note.c_str());
        ImGui::PopTextWrapPos();
    }

    // The native code: the game's code recompiled from the game file, built once
    Label("Native code", label_width);
    static constexpr const char* states[] = {"Not built yet", "Ready", "Built by another version: rebuild it",
                                             "Building...", "The build failed", "Built from another release: rebuild it"};
    const ImVec4 color = l.code == Code::Ready ? good : l.code == Code::Building ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : bad;
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextColored(color, "%s", states[static_cast<int>(l.code)]);
    ImGui::PopTextWrapPos();
    ImGui::SetCursorPosX(label_width);
    ImGui::BeginGroup();
    const float width = ImGui::GetContentRegionAvail().x;
    if (l.code == Code::Building) {
        if (l.progress >= 0.f) {
            ImGui::ProgressBar(l.progress, {width, 0.f});
        }
        if (ImGui::Button("Cancel", {width, 0.f})) {
            Act(OverlayAction::Kind::LauncherCancel);
        }
    } else if (!l.can_build) {
        // polterscreen's Android app: the native code comes from a PC (its launcher's Build for Android)
#ifdef __SWITCH__
        if (l.code != Code::Ready) {
            ImGui::PushTextWrapPos(0.f);
            Note("Build it on a PC: in Polterscreen for Windows or Linux, choose the same game file and click Build for "
                 "Android on its Game tab (the Switch runs the same code). Copy the recomp-android folder it makes (in "
                 "its user/lm folder) to the SD card's switch/polterscreen/user/lm folder, then start Polterscreen again.");
            ImGui::PopTextWrapPos();
        }
#else
        if (l.code != Code::Ready) {
            ImGui::PushTextWrapPos(0.f);
            Note(l.can_import_code
                     ? "Build it on a PC: in Polterscreen for Windows or Linux, choose the same game file and click "
                       "Build for Android on its Game tab. Then put the recomp-android folder it makes (in its user/lm "
                       "folder) on this device, and choose it below; or copy it into this app's user/lm folder."
                     : "Build it on a PC: in Polterscreen for Windows or Linux, choose the same game file and click "
                       "Build for Android on its Game tab. Then copy the recomp-android folder it makes (in its user/lm "
                       "folder) into this app's user/lm folder, shown below.");
            ImGui::PopTextWrapPos();
        }
        if (l.can_import_code) {
            ImGui::BeginDisabled(l.import_progress >= 0.f);
            if (ImGui::Button(l.code == Code::Ready ? "Import the native code again..." : "Import the native code...",
                              {width, 0.f})) {
                Act(OverlayAction::Kind::LauncherImportCode);
            }
            ImGui::EndDisabled();
            if (!l.can_play && !l.game.empty() && l.game_note.empty() && l.code != Code::Ready) {
                default_focus();
            }
            import_line(1);
        }
#endif
    } else {
        ImGui::BeginDisabled(l.game.empty() || !l.game_note.empty());
        if (ImGui::Button(l.code == Code::Missing ? "Build the native code" : "Rebuild the native code", {width, 0.f})) {
            Act(OverlayAction::Kind::LauncherBuild);
        }
        ImGui::EndDisabled();
        if (!l.can_play && !l.game.empty() && l.game_note.empty()) {
            default_focus();
        }
    }
    if (!l.code_note.empty()) {
        ImGui::PushTextWrapPos(0.f);
        Note(l.code_note.c_str());
        ImGui::PopTextWrapPos();
    }
    if (l.code == Code::Ready && !l.direct.empty()) {
        ImGui::PushTextWrapPos(0.f);
        Note(("To play without this menu, start " + l.direct + " in the program's folder.").c_str());
        ImGui::PopTextWrapPos();
    }
    if (l.android_build && l.code != Code::Building) {   // the Android app's native code, built here for it
        ImGui::Spacing();
        ImGui::BeginDisabled(l.game.empty() || !l.game_note.empty());
        if (ImGui::Button("Build for Android", {width, 0.f})) {
            Act(OverlayAction::Kind::LauncherBuildAndroid);
        }
        ImGui::EndDisabled();
        ImGui::PushTextWrapPos(0.f);
        Note(l.android_note.empty() ? "The native code for Polterscreen' Android app, from the same game file: a few "
                                      "minutes, then copied to the phone or handheld."
                                    : l.android_note.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::EndGroup();
    ImGui::Spacing();

    // polterscreen's Android app on an Adreno GPU: the game's Vulkan driver, the system's or one the player installed
    if (l.gpu_driver_option) {
        Label("GPU driver", label_width);
        ImGui::BeginGroup();
        const float half = (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x) / 2.f;
        std::string current = "System driver";
        for (const auto& d : l.gpu_drivers) {
            if (d.first == l.gpu_driver) {
                current = d.second;
            }
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##gpudriver", current.c_str())) {
            if (ImGui::Selectable("System driver", l.gpu_driver.empty())) {
                Act(OverlayAction::Kind::LauncherGpuDriver, 0, "");
            }
            for (const auto& d : l.gpu_drivers) {
                if (ImGui::Selectable((d.second + "##" + d.first).c_str(), d.first == l.gpu_driver)) {
                    Act(OverlayAction::Kind::LauncherGpuDriver, 0, d.first);
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::Button("Install a driver...", {half, 0.f})) {
            Act(OverlayAction::Kind::LauncherGpuDriverInstall);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(l.gpu_driver.empty());
        if (ImGui::Button("Remove it", {half, 0.f})) {
            Act(OverlayAction::Kind::LauncherGpuDriverRemove, 0, l.gpu_driver);
        }
        ImGui::EndDisabled();
        ImGui::PushTextWrapPos(0.f);
        if (!l.gpu_driver_note.empty()) {
            ImGui::TextColored(l.gpu_driver_bad ? bad : good, "%s", l.gpu_driver_note.c_str());
        }
        Note("For the game: a driver package (.zip) made for emulators like Azahar and Eden, such as Mesa's Turnip. If "
             "the game closes or draws wrongly with it, choose System driver.");
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        ImGui::Spacing();
    }

    // polterscreen's Android app: the user folder on the phone's storage or the SD card, and a move between them (#39).
    // The confirmation's buttons take the IDs of the one they replace, so a pad's focus stays on the first.
    if (l.place_option) {
        using Place = LauncherSnapshot::Place;
        Label("User folder", label_width);
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextUnformatted(l.place_on_sd ? "On the SD card" : "On the phone's storage");
        const float half = (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x) / 2.f;
        if (l.place == Place::Confirm) {
            ImGui::TextColored(accent, "%s", l.place_note.c_str());
            if (ImGui::Button("Move###place_a", {half, 0.f})) {
                Act(OverlayAction::Kind::LauncherPlaceConfirm);
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel###place_b", {half, 0.f})) {
                Act(OverlayAction::Kind::LauncherPlaceCancel);
            }
        } else if (l.place == Place::Moving) {
            ImGui::ProgressBar(l.place_progress >= 0.f ? l.place_progress : 0.f, {-FLT_MIN, 0.f});
            Note(l.place_note.c_str());
        } else {
            ImGui::BeginDisabled(!l.place_on_sd && !l.place_sd);
            if (ImGui::Button(l.place_on_sd ? "Move to the phone's storage###place_a" : "Move to the SD card###place_a",
                              {-FLT_MIN, 0.f})) {
                Act(OverlayAction::Kind::LauncherPlaceMove);
            }
            ImGui::EndDisabled();
            if (!l.place_note.empty()) {
                ImGui::TextColored(l.place_bad ? bad : good, "%s", l.place_note.c_str());
            } else if (!l.place_on_sd && !l.place_sd) {
                Note("No SD card was found.");
            }
        }
        Note("Uninstalling the app deletes the user folder, on the SD card too: keep a copy of your saves.");
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        ImGui::Spacing();
    }

    // Saves from a 3DS (a Checkpoint or JKSM backup) or another emulator, in place of the ones here. The
    // confirmation's buttons take the IDs of the two they replace, so a pad's focus stays on the first.
    using Saves = LauncherSnapshot::Saves;
    Label("Saves", label_width);
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(0.f);
    {
        const float half = (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x) / 2.f;
        if (l.saves == Saves::Confirm) {
            ImGui::TextColored(accent, "Import the saves in %s?", l.saves_from.c_str());
            Note(l.saves_detail.c_str());
            Note("They replace all three files here. The current ones are kept in user/lm/save-backups.");
            if (ImGui::Button("Import###saves_a", {half, 0.f})) {
                Act(OverlayAction::Kind::LauncherImportConfirm);
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel###saves_b", {half, 0.f})) {
                Act(OverlayAction::Kind::LauncherImportCancel);
            }
        } else {
#if defined(__ANDROID__) || defined(__SWITCH__)   // polterscreen's Android app: no dialogs or folders to open; Find saves looks in the user folder (#76)
            ImGui::BeginDisabled(l.saves == Saves::Searching);
            if (ImGui::Button("Find saves###saves_a", {-FLT_MIN, 0.f})) {
                Act(OverlayAction::Kind::LauncherImportSaves);
            }
            ImGui::EndDisabled();
#else
            ImGui::BeginDisabled(l.saves == Saves::Searching);
            if (l.can_browse) {
                if (ImGui::Button("Import saves...###saves_a", {half, 0.f})) {
                    Act(OverlayAction::Kind::LauncherImportSaves);
                }
                ImGui::SameLine();
            }
            if (ImGui::Button("Open saves folder###saves_b", {l.can_browse ? half : -FLT_MIN, 0.f})) {
                Act(OverlayAction::Kind::LauncherSavesFolder);
            }
            ImGui::EndDisabled();
#endif
            if (l.saves == Saves::Done) {
                ImGui::TextColored(good, "%s", l.saves_note.c_str());
            } else if (l.saves == Saves::Failed) {
                ImGui::TextColored(bad, "%s", l.saves_note.c_str());
            } else if (l.saves == Saves::Searching) {
                Note(l.saves_note.c_str());
            } else if (l.can_browse) {
                Note("From a 3DS (a Checkpoint or JKSM backup) or another emulator (Citra, Lime3DS, Azahar): "
                     "choose the folder they are in.");
            } else {
#ifdef __ANDROID__
                Note("From a 3DS (a Checkpoint or JKSM backup) or another emulator (Azahar, Citra, Lime3DS): copy "
                     "its save folder anywhere into the user folder over USB, then Find saves.");
#elif defined(__SWITCH__)
                Note("From a 3DS (a Checkpoint or JKSM backup) or another emulator (Azahar, Citra, Lime3DS): copy "
                     "its save folder anywhere into switch/polterscreen/user on the SD card, then Find saves.");
#else
                Note(("From a 3DS or another emulator: copy its profile0, profile1 and profile2 folders into " +
                      l.saves_folder + ".").c_str());
#endif
            }
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::Spacing();
    DrawSaveSync(l, label_width);

    Note((l.version + ": the game's code runs as native code built from your own dump, on a small "
          "3DS runtime of its own. Nothing of the game comes with this program." +
          (l.updates_by_recomplauncher ? " RecompLauncher keeps it up to date." : "")).c_str());
    ImGui::Separator();
}

// polterscreen's save sync with the player's own save server (native/runtime/lm/save_sync.cpp), shown only while it is
// on: what it did last and, when this device and another both changed the save, its two answers, each asked again
// before it is done. The question's buttons take the IDs of the two they replace, the yes the one chosen, so a pad's
// focus stays on it: chosen twice, it is done.
void Overlay::DrawSaveSync(const LauncherSnapshot& l, float label_width) {
    using Sync = LauncherSnapshot::Sync;
    if (l.sync != Sync::Conflict) sync_confirm = 0;
    if (l.sync == Sync::Off) return;
    const auto& style = ImGui::GetStyle();
    const ImVec4 good{.53f, .89f, .6f, 1.f}, bad{1.f, .55f, .45f, 1.f}, accent{.43f, .8f, .98f, 1.f};
    Label("Save sync", label_width);
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(0.f);
    if (l.sync == Sync::Synced) {
        ImGui::TextColored(good, "%s", l.sync_text.c_str());
    } else if (l.sync == Sync::Conflict || l.sync == Sync::Failed) {
        ImGui::TextColored(bad, "%s", l.sync_text.c_str());
    } else if (l.sync == Sync::Offline) {
        ImGui::TextColored(accent, "%s", l.sync_text.c_str());
    } else {
        Note(l.sync_text.c_str());
    }
    const float half = (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x) / 2.f;
    if (l.sync == Sync::Conflict) {
        Note(("This device's save: changed " + (l.sync_local_when.empty() ? std::string("since the last sync")
                                                                          : l.sync_local_when) +
              ". The server's: " + l.sync_server + ".")
                 .c_str());
        if (sync_confirm == 0) {
            if (ImGui::Button("Keep this device's save###sync_a", {-FLT_MIN, 0.f})) {
                sync_confirm = 1;
            }
            if (ImGui::Button("Use the server's save###sync_b", {-FLT_MIN, 0.f})) {
                sync_confirm = 2;
            }
        } else {
            ImGui::TextColored(accent, "%s",
                               sync_confirm == 1 ? "Keep this device's save? It goes to the server as the newest; the "
                                                   "other stays in the server's history."
                               : l.sync_booted   ? "Use the server's save? It replaces this device's at the game's next "
                                                   "start."
                                                 : "Use the server's save? This device's is replaced (a copy is kept "
                                                   "in user/save-sync/backups).");
            // (the answer takes the ID of the button chosen, so pressing it again says yes)
            const bool keep = sync_confirm == 1;
            if (ImGui::Button(keep ? "Keep it###sync_a" : "Use it###sync_b", {half, 0.f})) {
                Act(keep ? OverlayAction::Kind::LauncherSyncKeep : OverlayAction::Kind::LauncherSyncUseServer);
                sync_confirm = 0;
            }
            ImGui::SameLine();
            if (ImGui::Button(keep ? "Cancel###sync_b" : "Cancel###sync_a", {half, 0.f})) {
                sync_confirm = 0;
            }
        }
    } else if (l.sync == Sync::Offline || l.sync == Sync::Failed) {
        if (ImGui::Button("Try again###sync_a", {-FLT_MIN, 0.f})) {
            Act(OverlayAction::Kind::LauncherSyncRetry);
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::Spacing();
}

// The REPORT tab (polterscreen's launcher, launcher.cpp's bug reports section): the repository's bug report form, asked
// here and sent to GitHub Issues with the log of the play session the player chooses. Sending signs them in to GitHub
// with a code; the log goes up first, and no report goes without it.
void Overlay::DrawReport(const LauncherSnapshot& l, float label_width, const std::function<void()>& default_focus) {
    using Report = LauncherSnapshot::Report;
    const auto& style = ImGui::GetStyle();
    const ImVec4 good{.53f, .89f, .6f, 1.f}, bad{1.f, .55f, .45f, 1.f}, accent{0.69f, .61f, .96f, 1.f};
    const float half = (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x) / 2.f;
    const auto wrapped = [](const ImVec4& color, const std::string& text) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(color, "%s", text.c_str());
        ImGui::PopTextWrapPos();
    };
    // the logs, newest first, as the launcher found them when the tab was shown
    const auto log_list = [&] {
        for (const auto& log : l.report_logs) {
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextUnformatted(log.when.c_str());
            ImGui::SameLine();
            if (log.ended_badly) ImGui::TextColored(bad, "%s", log.detail.c_str());
            else ImGui::TextDisabled("%s", log.detail.c_str());
            ImGui::PopTextWrapPos();
        }
    };

    if (!l.report_option) {   // no app to sign in with in this build, or no curl: the form on GitHub
#ifdef __ANDROID__
        Note("Bug reports go on Polterscreen' GitHub Issues, with the log of the play session where the problem happened. "
             "The button opens the bug report form in your browser. The logs are in the user folder's logs folder "
             "(Android/data/io.github.gminustwo.polterscreen/files/user/logs): attach the one from that session.");
#elif defined(__SWITCH__)
        Note("Bug reports go on Polterscreen' GitHub Issues (github.com/gminustwo/polterscreen/issues), with the log of the "
             "play session where the problem happened: switch/polterscreen/user/logs on the SD card, each named by its date and time.");
#else
        Note("Bug reports go on Polterscreen' GitHub Issues, with the log of the play session where the problem happened. "
             "The button opens the bug report form in your browser and the logs folder: drag the log of that session "
             "into the form's Session log box.");
#endif
        if (ImGui::Button("Open the bug report form", {-FLT_MIN, 0.f})) {
            Act(OverlayAction::Kind::LauncherReportWebForm);
        }
        default_focus();
        Section("THE SESSIONS' LOGS");
        if (l.report_logs.empty()) Note("No logs yet: each start of the game writes one.");
        log_list();
        return;
    }

    if (l.report == Report::SigningIn) {
        Section("SIGN IN TO GITHUB");
        Note("Enter this code on GitHub's page, which opened in your browser:");
        {   // the code, large, in the menu's chosen
            const float px = ImGui::GetFontSize() * 2.2f;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            Theme::Text(ImGui::GetWindowDrawList(), Theme::title_font, px, {at.x, at.y + px * .6f}, Theme::Chosen,
                        l.report_code.empty() ? "..." : l.report_code.c_str(), px * .12f, Theme::Fade(Theme::Chosen, .15f));
            ImGui::Dummy({0.f, px * 1.25f});
        }
        if (ImGui::Button("Open the page again", {half, 0.f})) {
            Act(OverlayAction::Kind::LauncherReportCodePage);
        }
        default_focus();
        ImGui::SameLine();
        if (ImGui::Button("Copy the code", {half, 0.f})) {
            Act(OverlayAction::Kind::LauncherReportCopyCode);
        }
        if (ImGui::Button("Cancel", {-FLT_MIN, 0.f})) {
            Act(OverlayAction::Kind::LauncherReportCancel);
        }
        std::string page = l.report_code_page;
        if (page.rfind("https://", 0) == 0) page.erase(0, 8);
        Note(("On a phone or another computer: open " + page + " and enter the code there. Sign in with your GitHub "
              "account (a free one is enough) and allow Polterscreen bug reports: it may open issues on Polterscreen and make a gist "
              "for your log, nothing else. The report goes out under your GitHub name, so you see the replies. " +
              std::string(l.active ? "This launcher keeps the sign-in until it closes." : "The game keeps the sign-in until it closes."))
                 .c_str());
        return;
    }
    if (l.report == Report::Sending) {
        Section("SENDING");
        wrapped(accent, l.report_note + "...");
        Note("The log goes up first, then the issue that links it.");
        return;
    }
    if (l.report == Report::Sent) {
        Section("SENT");
        wrapped(good, l.report_note);
        if (ImGui::Button("Open the issue", {half, 0.f})) {
            Act(OverlayAction::Kind::LauncherReportOpenIssue);
        }
        default_focus();
        ImGui::SameLine();
        if (ImGui::Button("Write another report", {half, 0.f})) {
            Act(OverlayAction::Kind::LauncherReportNew);
            report_title.fill(0);
            report_what.fill(0);
            report_where.fill(0);
            report_setup.fill(0);
            report_media.fill(0);
            report_own_dump = report_log_checked = false;
            report_log.clear();
        }
        Note("On the issue's page you can add screenshots or a clip, and answer questions about it.");
        return;
    }

    // Idle, or Failed: the form's fields
    Note("A bug report for Polterscreen' GitHub Issues, sent with the log of the play session where the problem happened. "
         "One problem per report, please.");
    if (l.report == Report::Failed && !l.report_note.empty()) {   // (at the top: the page shows from there again)
        wrapped(bad, l.report_note);
        if (ImGui::Button("Open the bug report form on GitHub instead", {-FLT_MIN, 0.f})) {
            Act(OverlayAction::Kind::LauncherReportWebForm);
        }
    } else if (!l.report_note.empty()) {
        Note(l.report_note.c_str());
    }
    Section("SESSION LOG");
    const LauncherSnapshot::SessionLog* chosen = nullptr;   // by its file name; the newest when none was chosen
    for (const auto& log : l.report_logs) {
        if (log.name == report_log) chosen = &log;
    }
    if (!chosen && !l.report_logs.empty()) chosen = &l.report_logs.front();
    Label("The session", label_width);
    if (!chosen) {
        ImGui::TextDisabled("No logs yet: each start of the game writes one");
    } else {
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##reportlog", chosen->when.c_str())) {
            for (const auto& log : l.report_logs) {
                if (ImGui::Selectable((log.when + ": " + log.detail + "##" + log.name).c_str(), &log == chosen)) {
                    report_log = log.name;
                }
                if (&log == chosen) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        default_focus();
        if (report_logs_pending) {   // (they came a frame after the tab opened: the list, not the button below it)
            report_logs_pending = false;
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            ImGui::SetNavCursorVisible(true);
        }
        ImGui::SetCursorPosX(label_width);
        if (chosen->ended_badly) wrapped(bad, chosen->detail);
        else wrapped(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), chosen->detail);
    }
    Note(l.active ? "Each start of the game writes its own log, named by when it started (the newest 10 are kept). Choose "
                    "the one from the session where the problem happened, not a later start."
                  : "Each start of the game writes its own log. This session's is first: it goes up as it is now. For a "
                    "problem in an earlier session, choose that one.");
#ifndef __ANDROID__
    if (ImGui::Button("Open the logs folder", {-FLT_MIN, 0.f})) {
        Act(OverlayAction::Kind::LauncherReportLogsFolder);
    }
#endif
    if (!chosen) default_focus();

    const float line = ImGui::GetTextLineHeight();
    const auto note_under = [&](const char* text) {   // a field's explanation, under it in its column
        ImGui::SetCursorPosX(label_width);
        ImGui::PushTextWrapPos(0.f);
        Note(text);
        ImGui::PopTextWrapPos();
    };
    // Leaving a field keeps what was typed: ImGui's Escape (and a pad's B, the way out of a box of several lines)
    // puts back what the field held before, which would throw a written report away
    static std::string typed[5];
    const auto keep = [](std::string& kept, char* buf, std::size_t size) {
        if (ImGui::IsItemActive()) {
            kept = buf;
        } else if (ImGui::IsItemDeactivated() && kept != buf) {
            std::snprintf(buf, size, "%s", kept.c_str());
        }
    };
    Section("THE PROBLEM");
    Label("Title", label_width);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##reporttitle", "Short: what went wrong, and where", report_title.data(), report_title.size());
    keep(typed[0], report_title.data(), report_title.size());
    Label("What happened?", label_width);
    ImGui::InputTextMultiline("##reportwhat", report_what.data(), report_what.size(), {-FLT_MIN, line * 4.5f});
    keep(typed[1], report_what.data(), report_what.size());
    note_under("What you saw or heard, and what you expected instead.");
    Label("Where, and how to make it happen", label_width);
    ImGui::InputTextMultiline("##reportwhere", report_where.data(), report_where.size(), {-FLT_MIN, line * 4.5f});
    keep(typed[2], report_where.data(), report_where.size());
    note_under("The area (or a menu, a cutscene, the launcher) and the moment. Does it happen every time? The steps to "
               "get there help a lot.");
    Section("IF YOU CAN");
    Label("Your setup", label_width);
    ImGui::InputTextMultiline("##reportsetup", report_setup.data(), report_setup.size(), {-FLT_MIN, line * 3.f});
    keep(typed[3], report_setup.data(), report_setup.size());
    note_under("Your controller and whether you start Polterscreen through Steam, your display and aspect ratio, the frame "
               "rate, texture packs or game mods. Your PC, graphics, controllers and settings are in the log already.");
    Label("Screenshots or video", label_width);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##reportmedia", "Links to them", report_media.data(), report_media.size());
    keep(typed[4], report_media.data(), report_media.size());
    note_under("Or add them on the issue's page once it is sent.");

    Section("BEFORE YOU SEND IT");
    OnOff("I'm playing my own decrypted dump of the USA release (CTR-P-A9AE)##reportdump", &report_own_dump);
    OnOff("The log above is from the play session where the problem happened, not from a later start of the game "
          "(I checked its date and time)##reportlogok",
          &report_log_checked);
    Note("The report and the log go on GitHub, where anyone can read them. The log names no account, and it writes "
         "your home folder as ~ or %USERPROFILE%.");

    std::vector<const char*> missing;
    if (!chosen) missing.push_back("a log");
    if (!report_title[0]) missing.push_back("a title");
    if (!report_what[0]) missing.push_back("what happened");
    if (!report_where[0]) missing.push_back("where and how");
    if (!report_own_dump || !report_log_checked) missing.push_back("both checks");
    ImGui::BeginDisabled(!missing.empty());
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
    if (ImGui::Button(l.report_signed_in ? "Send the report" : "Sign in to GitHub and send",
                      {-FLT_MIN, ImGui::GetFrameHeight() * 1.5f}) &&
        missing.empty() && chosen) {
        std::string fields = chosen->name;
        for (const char* text : {report_title.data(), report_what.data(), report_where.data(), report_setup.data(),
                                 report_media.data()}) {
            fields += '\x1f';
            fields += text;
        }
        Act(OverlayAction::Kind::LauncherReportSend, 0, fields);
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (!missing.empty()) {
        std::string needs = "To send it: ";
        for (std::size_t i = 0; i < missing.size(); ++i) {
            needs += (i == 0 ? "" : i + 1 == missing.size() ? " and " : ", ") + std::string(missing[i]);
        }
        Note((needs + ".").c_str());
    } else if (l.report == Report::Failed && !l.report_note.empty()) {
        wrapped(bad, l.report_note);   // (and at the top)
    } else if (!l.report_signed_in) {
        Note("GitHub's sign-in page opens with a code to enter: the report then goes out under your GitHub name.");
    }
}

Overlay& GetOverlay() {
    static Overlay overlay;
    return overlay;
}

} // namespace LM
