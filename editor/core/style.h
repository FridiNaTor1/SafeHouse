#pragma once
// The editor's look: the launcher's palette (launcher/ui/theme.h color::) with denser spacing for tool panels.
// Header-only; needs ImGui. Used by Sly2-Release --editor (the launcher's own page uses launcher/ui/theme.h).
#include <imgui/imgui.h>

#include <algorithm>
#include <cstdint>

namespace cane::editor::style {

inline constexpr uint32_t bg = 0x070B16, surface = 0x0E172B, raised = 0x16233F, input = 0x101C34, border = 0x1F3357,
                          borderStrong = 0x2C4774, text = 0xF2F6FF, text2 = 0xA8B9D6, muted = 0x6C80A3, primary = 0x1F6BC9,
                          primaryHover = 0x2C84EC, primaryActive = 0x164B8E, cta = 0xF4C531, ctaHover = 0xFFD75E,
                          ctaActive = 0xD9AA14, ctaText = 0x1A1405, accent = 0x3AA3F0, focus = 0x5EC0FF, success = 0x3CC66B,
                          danger = 0xF0506E;

inline ImVec4 vec(uint32_t rgb, float a = 1.0f) {
    return {float((rgb >> 16) & 255) / 255.0f, float((rgb >> 8) & 255) / 255.0f, float(rgb & 255) / 255.0f, a};
}
inline ImU32 u32(uint32_t rgb, float a = 1.0f) { return ImGui::ColorConvertFloat4ToU32(vec(rgb, a)); }

// Level workspace shares its foreground, controls and selection colours with the host.
namespace forge {
inline constexpr uint32_t bg = 0x080D1A, panel = 0x0C1222, raised = 0x141E35, input = 0x090E1B,
                          line = 0x28334C, text = 0xEBEFFB, muted = 0xA7B3CF, accent = 0xFFCA5C,
                          accentHover = 0xFFDA87, selected = 0x1B316D, play = 0x203126,
                          playHover = 0x284632, playActive = 0x35583D;
}

inline float sidePanelWidth(float viewportWidth, bool sdk) {
    return sdk ? std::min(std::clamp(viewportWidth * 0.30f, 230.0f, 390.0f), viewportWidth * 0.46f)
               : std::clamp(viewportWidth * 0.25f, 330.0f, 470.0f);
}

inline float bottomPanelHeight(float availableHeight, bool detailed, bool sdk) {
    const float relative = availableHeight * (detailed ? 0.5f : 0.36f);
    return sdk ? std::min(std::max(150.0f, relative), availableHeight * 0.58f) : std::max(220.0f, relative);
}

namespace forge {
struct Pane {
    ImVec2 min{}, max{};
    ImVec2 size() const { return {max.x - min.x, max.y - min.y}; }
    bool contains(const ImVec2& p) const {
        return p.x >= min.x && p.x < max.x && p.y >= min.y && p.y < max.y;
    }
};

struct WorldLayout { Pane hierarchy, viewport, inspector, tools; };

inline WorldLayout worldLayout(const ImVec2& size, bool viewOnly, bool showTools, bool detailed, bool hierarchy = true) {
    constexpr float gap = 6.0f;
    const float left = std::min(std::clamp(size.x * 0.18f, 182.0f, 240.0f), size.x * 0.26f);
    const float right = std::min(std::clamp(size.x * 0.24f, 240.0f, 325.0f), size.x * 0.32f);
    const float outerRight = size.x - gap, outerBottom = std::max(gap + 1.0f, size.y - 36.0f);
    const float viewLeft = viewOnly || !hierarchy ? gap : gap + left + gap;
    const float viewRight = std::max(viewLeft + 1.0f, viewOnly ? outerRight : outerRight - right - gap);
    showTools = showTools && !viewOnly;
    const float height = outerBottom - gap;
    const float toolsHeight = showTools ? bottomPanelHeight(height, detailed, true) : 0.0f;
    const float toolsTop = outerBottom - toolsHeight;
    const float viewBottom = showTools ? std::max(gap + 1.0f, toolsTop - gap) : outerBottom;
    return {
        {{gap, gap}, {gap + left, outerBottom}},
        {{viewLeft, gap}, {viewRight, viewBottom}},
        {{outerRight - right, gap}, {outerRight, outerBottom}},
        {{viewLeft, toolsTop}, {viewRight, outerBottom}},
    };
}
}  // namespace forge

inline void apply(float scale, bool sdk = false) {
    ImGuiStyle s;
    s.WindowPadding = {12, 12};
    s.WindowRounding = 8;
    s.WindowBorderSize = 1;
    s.ChildRounding = 6;
    s.PopupRounding = 8;
    s.PopupBorderSize = 1;
    s.FramePadding = {8, 5};
    s.FrameRounding = 5;
    s.FrameBorderSize = 1;
    s.ItemSpacing = {8, 6};
    s.ItemInnerSpacing = {6, 4};
    s.CellPadding = {8, 4};
    s.IndentSpacing = 16;
    s.ScrollbarSize = 10;
    s.ScrollbarRounding = 5;
    s.GrabMinSize = 12;
    s.GrabRounding = 5;
    s.TabRounding = 5;
    s.SeparatorTextBorderSize = 1;
    auto* c = s.Colors;
    c[ImGuiCol_Text] = vec(text);
    c[ImGuiCol_TextDisabled] = vec(muted);
    c[ImGuiCol_WindowBg] = vec(bg, 0.94f);
    c[ImGuiCol_ChildBg] = vec(surface);
    c[ImGuiCol_PopupBg] = vec(0x0F1A31, 0.98f);
    c[ImGuiCol_Border] = vec(border);
    c[ImGuiCol_BorderShadow] = vec(0, 0);
    c[ImGuiCol_FrameBg] = vec(input);
    c[ImGuiCol_FrameBgHovered] = vec(0x132447);
    c[ImGuiCol_FrameBgActive] = vec(0x15294F);
    c[ImGuiCol_TitleBg] = vec(surface);
    c[ImGuiCol_TitleBgActive] = vec(raised);
    c[ImGuiCol_TitleBgCollapsed] = vec(surface);
    c[ImGuiCol_MenuBarBg] = vec(surface);
    c[ImGuiCol_ScrollbarBg] = vec(0, 0);
    c[ImGuiCol_ScrollbarGrab] = vec(border);
    c[ImGuiCol_ScrollbarGrabHovered] = vec(borderStrong);
    c[ImGuiCol_ScrollbarGrabActive] = vec(primary);
    c[ImGuiCol_CheckMark] = vec(accent);
    c[ImGuiCol_SliderGrab] = vec(accent);
    c[ImGuiCol_SliderGrabActive] = vec(focus);
    c[ImGuiCol_Button] = vec(primary);
    c[ImGuiCol_ButtonHovered] = vec(primaryHover);
    c[ImGuiCol_ButtonActive] = vec(primaryActive);
    c[ImGuiCol_Header] = vec(accent, 0.18f);
    c[ImGuiCol_HeaderHovered] = vec(raised);
    c[ImGuiCol_HeaderActive] = vec(accent, 0.26f);
    c[ImGuiCol_Separator] = vec(border);
    c[ImGuiCol_Tab] = vec(surface);
    c[ImGuiCol_TabHovered] = vec(raised);
    c[ImGuiCol_TabActive] = vec(raised);
    c[ImGuiCol_TableHeaderBg] = vec(surface);
    c[ImGuiCol_TableBorderStrong] = vec(border);
    c[ImGuiCol_TableBorderLight] = vec(0x172746);
    c[ImGuiCol_TableRowBgAlt] = vec(0xFFFFFF, 0.02f);
    c[ImGuiCol_TextSelectedBg] = vec(accent, 0.35f);
    if (sdk)
    {
        s.WindowPadding = {9, 8};
        s.WindowRounding = s.ChildRounding = s.PopupRounding = s.FrameRounding = s.TabRounding = 4;
        s.WindowRounding = 7;
        s.FramePadding = {6, 4};
        s.ItemSpacing = {6, 4};
        s.CellPadding = {6, 3};
        s.IndentSpacing = 14;
        c[ImGuiCol_Text] = vec(forge::text);
        c[ImGuiCol_TextDisabled] = vec(forge::muted);
        c[ImGuiCol_WindowBg] = vec(forge::panel, 0.98f);
        c[ImGuiCol_ChildBg] = vec(forge::bg);
        c[ImGuiCol_PopupBg] = vec(forge::panel);
        c[ImGuiCol_Border] = c[ImGuiCol_Separator] = vec(forge::line);
        c[ImGuiCol_FrameBg] = vec(forge::input);
        c[ImGuiCol_FrameBgHovered] = vec(forge::raised);
        c[ImGuiCol_FrameBgActive] = vec(forge::selected);
        c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgCollapsed] = c[ImGuiCol_MenuBarBg] = vec(forge::panel);
        c[ImGuiCol_TitleBgActive] = vec(forge::raised);
        c[ImGuiCol_ScrollbarGrab] = vec(forge::line);
        c[ImGuiCol_ScrollbarGrabHovered] = vec(0x405077);
        c[ImGuiCol_ScrollbarGrabActive] = vec(forge::accent);
        c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = vec(forge::accent);
        c[ImGuiCol_SliderGrabActive] = c[ImGuiCol_NavHighlight] = vec(forge::accentHover);
        c[ImGuiCol_Button] = vec(forge::raised);
        c[ImGuiCol_ButtonHovered] = vec(0x21345C);
        c[ImGuiCol_ButtonActive] = vec(forge::selected);
        c[ImGuiCol_Header] = c[ImGuiCol_HeaderActive] = vec(forge::selected);
        c[ImGuiCol_HeaderHovered] = vec(0x21345C);
        c[ImGuiCol_Tab] = c[ImGuiCol_TabUnfocused] = vec(forge::panel);
        c[ImGuiCol_TabHovered] = c[ImGuiCol_TabActive] = c[ImGuiCol_TabUnfocusedActive] = vec(forge::selected);
        c[ImGuiCol_TableHeaderBg] = vec(forge::raised);
        c[ImGuiCol_TableBorderStrong] = c[ImGuiCol_TableBorderLight] = vec(forge::line);
        c[ImGuiCol_TextSelectedBg] = vec(forge::accent, 0.35f);
    }
    s.ScaleAllSizes(scale);
    ImGui::GetStyle() = s;
}

}  // namespace cane::editor::style
