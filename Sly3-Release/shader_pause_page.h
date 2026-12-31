#pragma once

// Owned by the pause wheel's PAGE. A normal ReplacePage temporarily covers the
// panel, keeping its entire path and selection until the player returns.
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
#include "shader_live_options.h"
#include "mod_shader_options.h"
#include "display.h"
#include "frontend.h"
#include "hud.h"
#include "pcinput.h"
#include "porttext.h"
#include "promptglyph.h"
#include "region.h"
#include "screenrt.h"
#include "sound.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

float DxTextUi(const FONTBRX&, const FONTBRX*, const std::string&, float);  // splayer.cpp

namespace slyforge::studio_page {
constexpr int Option = -1, ModShaders = -2, Msaa = -3, Display = -4;
constexpr int Visible = 8;
constexpr float FirstY = 79.0f, RowHeight = 33.0f, Depth = 16760000.0f;

// The model supplies plain UTF-8. A profile name containing '&' must not
// switch the game font to the button atlas or swallow the following letter.
inline std::string plain(const std::string& utf8)
{
    std::string result;
    for (char c : StrToGameText(utf8))
    {
        if (c == '&') result += '&';
        result += static_cast<unsigned char>(c) < 32 ? ' ' : c;
    }
    return result;
}

inline bool editable(int page, int row, int child)
{
    if (!live::enabled(page, row)) return false;
    if (child == Msaa) {
        GLint samples = 0;
        if (g_gl.window) glGetIntegerv(GL_MAX_SAMPLES, &samples);
        return sly3::quality::active == sly3::quality::Mode::Custom &&
               (samples > 1 || g_display.msaaSamples > 1);
    }
    if (child == ModShaders) return shaderOptionsAvailable;
    return child == Display || child == Option || (child >= 0 && live::count(child) > 0);
}

inline std::string shownValue(int page, int row, int child)
{
    if (child != Msaa) return plain(live::value(page, row));
    const int n = g_display.msaaSamples;
    std::string text = n > 1 ? std::to_string(n) + "x" : StrPort(PTX_Off);
    if (n > 1 && n != g_gl.msaa) {
        const int actual = g_gl.msaa;
        text += " > " + (actual > 1 ? std::to_string(actual) + "x" : StrPort(PTX_Off));
    }
    if (!editable(page, row, child)) text += " (" + StrPort(PTX_RemapFixed) + ")";
    return text;
}

struct Layout
{
    const float halfCanvas = 320.0f / std::max(0.01f, g_display.uiScale.x);
    const float center = 320.0f - halfCanvas * g_display.uiOffset.x;
    const float halfPanel = std::min(halfCanvas - 24.0f, 442.0f);
    const float left = center - halfPanel, right = center + halfPanel;
    const float xLabel = left + 24.0f, rightArrow = right - 27.0f;
    const float leftArrow = rightArrow - halfPanel * 0.6f;
    const float valueWidth = rightArrow - leftArrow - 28.0f;
    const float valueCenter = (leftArrow + rightArrow) * 0.5f;
};

struct Focus { int page = 0, row = 0, top = 0; };
struct Request { int child = Option, direction = 0; };

struct Panel
{
    std::vector<Focus> path;

    bool open() const { return !path.empty(); }

    void trace(const char* event, int direction = 0) const
    {
        if (!std::getenv("SLY3_MENULOG")) return;
        const Focus f = open() ? path.back() : Focus{-1, -1};
        std::printf("menu: studio %s page=%d row=%d direction=%d depth=%zu\n",
                    event, f.page, f.row, direction, path.size());
    }

    void enter(int page)
    {
        if (live::count(page) <= 0) return;
        for (const Focus& f : path)
            if (f.page == page) return;
        path.push_back({page});
        ClearJoySteps();
        PsndStartSound(0x36);
        trace("open");
    }

    // A changed profile can remove rows or a whole page. Revalidate before
    // accepting input and again before drawing the resulting values.
    int refresh()
    {
        if (!live::available()) path.clear();
        while (open())
        {
            Focus& f = path.back();
            const int count = live::count(f.page);
            if (count > 0)
            {
                f.row = std::clamp(f.row, 0, count - 1);
                f.top = std::clamp(f.top, std::max(0, f.row + 1 - Visible),
                                   std::min(f.row, std::max(0, count - Visible)));
                return count;
            }
            path.pop_back();
        }
        return 0;
    }

    Request update()
    {
        const int count = refresh();
        const auto press = GrfbtnTakePressed(0x800 | BtnMenuBack() | BtnMenuConfirm());
        const int vertical = NStepUpDown(), horizontal = NStepLeftRight();
        GrfbtnTakePressed(0xFFFF);  // Consume the remainder before other widgets.
        if (!count) { ClearJoySteps(); return {}; }
        if (press & (0x800 | BtnMenuBack()))
        {
            path.pop_back();
            ClearJoySteps();
            PsndStartSound(0x37);
            trace(open() ? "back" : "close");
            return {};
        }

        Focus& f = path.back();
        const int old = f.row;
        bool click = false;
        int direction = horizontal;
        float x = 0, y = 0;
        if (FMenuCursor(&x, &y))
        {
            SetMenuMouseTarget();  // A click in the margin cannot trigger a reset.
            const Layout layout;
            if (x >= layout.left + 10 && x < layout.right - 10 &&
                y >= FirstY && y < FirstY + RowHeight * std::min(Visible, count))
            {
                click = FMenuClick();
                if (click || FMenuCursorMoved()) f.row = f.top + int((y - FirstY) / RowHeight);
            }
        }
        const bool confirm = click || (press & BtnMenuConfirm());
        if (!confirm && vertical) f.row = (f.row + vertical + count) % count;
        if (f.row != old)
        {
            PsndStartSound(0x35);
            trace("focus");
        }
        if (!confirm && (vertical || f.row != old || !direction)) return {};

        const int child = live::child(f.page, f.row);
        if (!editable(f.page, f.row, child)) { trace("locked"); return {}; }
        const bool adjustable = child == Msaa || (child == Option && !live::value(f.page, f.row).empty());
        if (confirm)
        {
            direction = 0;
            if (click && adjustable)
            {
                const Layout layout;
                if (std::abs(x - layout.leftArrow) < 14) direction = -1;
                if (std::abs(x - layout.rightArrow) < 14) direction = 1;
            }
        }
        else if (!adjustable) return {};  // Navigation and actions require a deliberate press.
        if (child >= 0)
        {
            enter(child);
            return {};
        }
        trace(child == Option ? "change" : "native", direction);
        PsndStartSound(0x36);
        if (child == Option)
        {
            live::change(f.page, f.row, direction);
            return {};
        }
        if (child != Msaa) ClearJoySteps();
        return {child, direction};
    }

    void draw(int width, int height);
};

inline void Panel::draw(int width, int height)
{
    const FONTBRX* font = PfontHud();
    const FONTBRX* icons = PfontHudIcons();
    const int count = refresh();
    if (!font || !count) return;
    const auto [page, selected, top] = path.back();
    const Layout l;
    const float inner = l.right - l.left - 48.0f;
    const glm::vec4 ink(212, 224, 237, 0), gold(255, 209, 94, 0), cyan(99, 214, 231, 0),
                    faint(121, 139, 160, 0), hint(173, 195, 216, 0);
    auto rect = [](float x0, float y0, float x1, float y1, glm::vec4 color, float dz) {
        g_hud.FillScreenRect(x0, y0, x1, y1, color, (Depth + dz) / 16777216.0f);
    };
    auto arrow = [](float x, float y, float side, glm::vec4 color) {
        const glm::vec2 tip{x + 3 * side, y};
        color.a = 128.0f;
        g_hud.FillScreenLine({x - 3 * side, y - 5}, tip, 2, color, Depth / 16777216.0f);
        g_hud.FillScreenLine(tip, {x - 3 * side, y + 5}, 2, color, Depth / 16777216.0f);
    };
    auto measure = [&](const std::string& str, float size) {
        return DxTextUi(*font, icons, str, size / 51.2f);
    };
    auto text = [&](const std::string& str, float x, float cy, float size, float room, glm::vec4 color, int align = 0) {
        if (str.empty()) return;
        // Match DrawTextBox's prompt expansion. Keep a single baseline and
        // fit names without cropping a glyph or intruding on the other column.
        const float dx = measure(icons ? StrPromptFallbackText(str) : str, size);
        const float fit = dx > room ? room / dx : 1.0f;
        const float sy = std::max(0.78f, std::sqrt(fit));
        size *= sy;
        g_hud.DrawTextBox(*font, icons, str, x - 320.0f, (cy - size * 0.5f - 224.0f) * 1.1f,
                          size, fit / sy, 1.0f, 0, 0, align, 0, color, glm::vec4(1.0f), glm::vec4(0.0f),
                          Depth + 100.0f, false);
    };

    g_hud.Begin();
    rect(l.center - l.halfCanvas, -2, l.center + l.halfCanvas, 450, {0, 1, 6, 95}, -400);
    rect(l.left, 12, l.right, 436, {3, 7, 14, 128}, -300);
    rect(l.left, 12, l.right, 73, {6, 17, 31, 128}, -200);
    rect(l.left, 12, l.left + 5, 73, {115, 82, 22, 128}, -150);
    const bool home = path.size() == 1;
    if (!home)
    {
        std::string trail = plain(live::title(0));
        if (path.size() > 2) trail += "  /  " + plain(live::title(path[path.size() - 2].page));
        text(trail, l.xLabel, 27, 15, inner - 100, cyan);
    }
    text(plain(live::title(page)), l.xLabel, home ? 42.f : 51.f, home ? 30.f : 25.f, inner - 100, gold);
    text(std::to_string(selected + 1) + " / " + std::to_string(count), l.right - 24, 42, 18, 88, ink, 2);

    for (int i = top; i < std::min(count, top + Visible); ++i)
    {
        const float y = FirstY + RowHeight * (i - top);
        const float cy = y + RowHeight * 0.5f;
        const int child = live::child(page, i);
        const bool active = i == selected, enabled = editable(page, i, child);
        const bool link = child != Msaa && child != Option;
        const auto value = shownValue(page, i, child);
        const auto tint = enabled ? active ? gold : ink : faint;
        if (active)
        {
            rect(l.left + 10, y + 1, l.right - 10, y + RowHeight - 1, {14, 28, 44, 128}, -100);
            rect(l.left + 10, y + 1, l.left + 14, y + RowHeight - 1, {114, 88, 30, 128}, -50);
        }
        const float end = value.empty() ? l.rightArrow : l.leftArrow;
        text(plain(live::label(page, i)), l.xLabel, cy, 21, end - l.xLabel - 16, tint);
        if (!value.empty())
        {
            text(value, l.valueCenter, cy, 20, l.valueWidth, enabled ? active ? gold : cyan : faint, 1);
            if (!link && active && enabled) arrow(l.leftArrow, cy, -1, gold);
        }
        if (link || (!value.empty() && active && enabled)) arrow(l.rightArrow, cy, 1, tint);
    }

    rect(l.left + 14, 348, l.right - 14, 349, {17, 34, 47, 128}, -100);
    const auto help = plain(live::help(page, selected));
    size_t split = std::string::npos;
    if (measure(help, 17) > inner)
    {
        const size_t mid = help.size() / 2;
        const auto a = help.rfind(' ', mid), b = help.find(' ', mid);
        split = a == std::string::npos || (b != std::string::npos && b - mid < mid - a) ? b : a;
    }
    if (split == std::string::npos) text(help, l.xLabel, 373, 17, inner, hint);
    else
    {
        text(help.substr(0, split), l.xLabel, 363, 17, inner, hint);
        text(help.substr(split + 1), l.xLabel, 383, 17, inner, hint);
    }

    rect(l.left, 398, l.right, 436, {6, 17, 31, 128}, -200);
    const bool keyboard = !icons || PromptFamily() == cane::input::Family::Keyboard;
    const int child = live::child(page, selected);
    const bool link = child != Msaa && child != Option;
    const bool enabled = editable(page, selected, child);
    const std::string back = keyboard ? "Esc" : SzMenuBackGlyph();
    text(back + "  " + StrPort(PTX_RemapBack), l.right - 24, 417, 18, inner * 0.38f, ink, 2);
    if (enabled)
    {
        const std::string confirm = keyboard ? "Enter" : SzMenuConfirmGlyph();
        text(confirm + "  " + StrPort(link ? PTX_VehicleChoose : PTX_RemapChange),
             l.xLabel, 417, 18, inner * 0.58f, ink);
    }
    else text(StrPort(PTX_RemapFixed), l.xLabel, 417, 18, inner * 0.58f, faint);
    g_hud.Flush(width, height);
}
}  // namespace slyforge::studio_page
#endif
