#pragma once

#include "display.h"
#include "hud.h"
#include "pcinput.h"
#include "porttext.h"
#include "promptglyph.h"
#include "region.h"
#include "screenrt.h"
#include "../platform/touch_panel.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

// Measure the exact glyphs DrawTextBox will use (splayer.cpp), including
// composed Hangul, device-specific prompts and the game's Latin-1 encoding.
float DxTextUi(const FONTBRX&, const FONTBRX*, const std::string&, float);

namespace sly3::pausehud {

enum class Group { Quality, Display, World, Textures, Materials, Shaders };
inline constexpr Group groups[] = {
    Group::Quality, Group::Display, Group::World, Group::Textures,
#if defined(SLY_RUNTIME_BEHAVIOR) && !defined(__APPLE__) && !defined(__SWITCH__)
    Group::Materials,
#endif
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
    Group::Shaders,
#endif
};
inline constexpr PTX titles[] = {
    PTX_Quality, PTX_GfxDisplay, PTX_GfxWorld, PTX_GfxTextures, PTX_GfxMaterials, PTX_GfxShaders
};
inline constexpr int groupCount = int(std::size(groups)), visible = 7;

struct Row {
    int id;
    std::string label, value;
    float fraction = -1.f;
    bool adjustable = true;
    bool enabled = true;
};

struct State {
    bool open = false, inRows = false, packs = false, saveFailed = false;
    int tab = 0, selected = 0, first = 0, maxSamples = 0;

    Group group() const { return groups[tab]; }
    void clamp(int count) {
        selected = std::clamp(selected, 0, std::max(0, count - 1));
        first = std::clamp(first, selected + 1 - visible, selected);
        first = std::clamp(first, 0, std::max(0, count - visible));
    }
    void category(int next, bool enter) {
        tab = (next + groupCount) % groupCount;
        selected = first = 0;
        inRows = enter;
        packs = false;
    }
};

// Mouse hit-testing and drawing use the same canvas units. Leave the sides of
// the picture visible on ultrawide displays rather than stretching text.
struct Layout {
    static constexpr float y = 81.f, step = 36.f, tabStep = 42.f, footer = 389.f;
    static constexpr float top = 16.f, bottom = 431.f, narrow = 296.f;
    const float half = cane::touchpanel::Active(FTouchPadActive()) ? narrow : std::clamp(320.f / g_display.uiScale.x - 24.f, narrow, 440.f);
    const float left = 320.f - half, right = 320.f + half;
    const float divider = left + half * .5f;
    const float start = divider + 9.f, end = right - 16.f;
    const float value = end - (end - start) * .43f;
    const float back = right - 134.f;
};

inline void draw(const State& state, const std::vector<Row>& rows, const std::string& preset,
                 const std::string& scene, const std::string& hint, bool warning, int width, int height) {
    const auto* font = PfontHud();
    const auto* icons = PfontHudIcons();
    if (!font || rows.empty()) return;
    const Layout l;
    const cane::touchpanel::Scope between(g_display.uiScale, g_display.uiOffset, cane::touchpanel::Active(FTouchPadActive()),
                                          l.half, Layout::top, Layout::bottom);
    constexpr float z = 16740000.f, unit = 1.f / 16777216.f;
    constexpr float y = Layout::y, dy = Layout::step, footer = Layout::footer;
    const glm::vec4 ink(3, 7, 15, 128), navy(7, 16, 29, 128), rule(47, 74, 98, 128);
    const glm::vec4 sky(76, 182, 232, 128), gold(255, 183, 54, 128);
    // Font colour offsets are RGB bytes. The 0..128 scale applies to
    // opacity only. A half-range RGB offset makes even active rows grey.
    const glm::vec4 whiteText(226, 236, 250, 0), blueText(154, 193, 221, 0), muted(140, 157, 181, 0),
                    focus(255, 202, 73, 0), accent(111, 209, 250, 0), alert(255, 144, 106, 0);
    auto rect = [](float x0, float y0, float x1, float y1, glm::vec4 color, float layer = 0.f) {
        g_hud.FillScreenRect(x0, y0, x1, y1, color, (z + layer) * unit);
    };
    auto line = [](float x0, float y0, float x1, float y1, glm::vec4 color, float weight = 2.f) {
        g_hud.FillScreenLine({x0, y0}, {x1, y1}, weight, color, (z + 70.f) * unit);
    };
    auto arrow = [&](float x, float cy, float d, glm::vec4 color) {
        line(x - d * 3.f, cy - 5.f, x + d * 3.f, cy, color);
        line(x + d * 3.f, cy, x - d * 3.f, cy + 5.f, color);
    };
    // Size each column independently. Tighten only the horizontal scale for
    // unusually long values instead of drawing over the next column or arrow.
    auto text = [&](const std::string& str, float x, float cy, float size, float room, glm::vec4 color, int align = 0) {
        if (str.empty() || room <= 2.f) return;
        const auto shown = icons && str.find('&') != std::string::npos ? StrPromptFallbackText(str) : str;
        const float span = DxTextUi(*font, icons, shown, size / 51.2f);
        const float fit = std::min(1.f, (room - 2.f) / std::max(span, 1.f));
        const float sy = std::max(.82f, fit);
        // Glyphs use 480 vertical screen units while the hit boxes use 448.
        g_hud.DrawTextBox(*font, icons, str, x - 320.f, (cy - 224.f) * (480.f / 448.f) - .55f * size * sy,
                          size, fit, sy, 0.f, 0.f, align, 0, color, glm::vec4(1.f), glm::vec4(0.f), z + 200.f, false);
    };

    g_hud.Begin();
    const float wx = 320.f / g_display.uiScale.x, wy = 224.f * (1.f + std::abs(g_display.uiOffset.y)) / g_display.uiScale.y;
    rect(319.f - wx, 223.f - wy, 321.f + wx, 225.f + wy, {0, 0, 0, 100}, -200.f);
    rect(l.left, 16.f, l.right, 431.f, ink, -100.f);
    rect(l.left, 16.f, l.right, 68.f, navy);
    rect(l.left, 67.f, l.right, 69.f, rule, 10.f);
    rect(l.left, 67.f, l.divider, 69.f, gold, 20.f);
    // A three-slider mark, drawn with the same primitives as the scale bars.
    for (int i = 0; i < 3; ++i) {
        const float cy = 34.f + 8.f * i, knob = l.left + (i == 1 ? 34.f : i ? 26.f : 22.f);
        line(l.left + 15.f, cy, l.left + 41.f, cy, sky);
        rect(knob - 2.f, cy - 3.f, knob + 2.f, cy + 3.f, gold, 80.f);
    }
    text(StrPort(PTX_GraphicsPreset), l.left + 54.f, 41.f, 29.f, l.half - 64.f, focus);
    text(preset, l.right - 16.f, 31.f, 20.f, l.half - 16.f, whiteText, 2);
    text(scene, l.right - 16.f, 53.f, 16.f, l.half - 16.f, accent, 2);

    const float track = visible * dy;
    rect(l.left, 70.f, l.divider, 344.f, navy);
    for (int i = 0; i < groupCount; ++i) {
        const float top = y + Layout::tabStep * i, cy = top + 20.f;
        const bool current = i == state.tab;
        if (current) {
            rect(l.left, top, l.divider, top + 40.f, {13, 37, 61, 128}, 10.f);
            rect(l.left, top, l.left + 4.f, top + 40.f, state.inRows ? sky : gold, 20.f);
            arrow(l.divider - 12.f, cy, 1.f, state.inRows ? sky : gold);
        }
        text(StrPort(titles[int(groups[i])]), l.left + 13.f, cy, 21.f, l.divider - l.left - 37.f,
             current ? (state.inRows ? accent : focus) : whiteText);
    }
    const int count = int(rows.size());
    for (int slot = 0; slot < visible && slot + state.first < count; ++slot) {
        const int index = state.first + slot;
        const auto& row = rows[size_t(index)];
        const float top = y + dy * slot, cy = top + dy * .5f;
        const bool hot = state.inRows && index == state.selected;
        if (hot) {
            rect(l.start, top, l.end, top + dy - 1.f, {15, 34, 54, 128}, 10.f);
            rect(l.start, top, l.start + 3.f, top + dy - 1.f, gold, 20.f);
        } else rect(l.start, top + dy - 2.f, l.end, top + dy - 1.f, {9, 21, 34, 128}, 10.f);
        const float labelRoom = (row.value.empty() ? l.end - 18.f : l.value) - l.start - 18.f;
        text(row.label, l.start + 11.f, cy, 20.f, labelRoom, !row.enabled ? muted : hot ? focus : whiteText);
        if (!row.value.empty()) {
            const float mid = (l.value + l.end) * .5f;
            text(row.value, mid, cy - (row.fraction >= 0 ? 2.f : 0.f), 20.f, l.end - l.value - 39.f,
                 !row.enabled ? muted : hot ? focus : accent, 1);
            if (row.fraction >= 0) {
                const float start = l.value + 21.f, end = l.end - 21.f, base = top + dy - 6.f;
                const float fraction = std::clamp(row.fraction, 0.f, 1.f);
                rect(start, base, end, base + 2.f, rule, 20.f);
                if (fraction > 0) rect(start, base, start + (end - start) * fraction, base + 2.f, hot ? gold : sky, 30.f);
            }
        }
        if (row.enabled) {
            const auto color = hot ? gold : glm::vec4(104, 151, 185, 128);
            if (row.adjustable) arrow(l.value + 9.f, cy, -1.f, color);
            arrow(l.end - 10.f, cy, 1.f, color);
        }
    }
    if (count > visible) {
        const float thumb = std::max(7.f, track * visible / count);
        const float pos = y + (track - thumb) * state.first / (count - visible);
        rect(l.right - 10.f, y, l.right - 7.f, y + track, rule);
        rect(l.right - 11.f, pos, l.right - 6.f, pos + thumb, sky, 20.f);
    }

    rect(l.left, 344.f, l.right, footer, {4, 12, 22, 128});
    const std::string number = std::to_string(state.selected + 1) + " / " + std::to_string(count);
    text(state.packs ? StrPort(PTX_GfxPack) : number, l.left + 14.f, 366.f, 17.f, l.divider - l.left - 20.f, blueText);
    text(hint, l.start + 4.f, 366.f, 17.f, l.right - l.start - 17.f, warning ? alert : accent);
    rect(l.left, footer, l.right, 431.f, navy);
    rect(l.left, footer, l.right, footer + 2.f, rule, 10.f);
    char page[64];
    std::snprintf(page, sizeof(page), StrPort(PTX_SlotPage).c_str(), state.tab + 1, groupCount);
    text(std::string("&2L&. ") + page + " &2R&.", l.left + 14.f, 410.f, 18.f, l.divider - l.left - 22.f, whiteText);
    const auto& active = rows[size_t(state.selected)];
    const std::string select = std::string(SzMenuConfirmGlyph()) + " ";
    const bool adjust = state.inRows && active.adjustable;
    if (!state.inRows || active.enabled)
        text(select + StrPort(adjust ? PTX_RemapChange : PTX_HackChoose), l.start + 9.f, 410.f, 19.f, l.back - l.start - 18.f, whiteText);
    text(std::string(SzMenuBackGlyph()) + " " + StrPort(PTX_RemapBack), l.right - 16.f, 410.f, 19.f, l.right - l.back - 18.f,
         whiteText, 2);
    g_hud.Flush(width, height);
}

} // namespace sly3::pausehud
