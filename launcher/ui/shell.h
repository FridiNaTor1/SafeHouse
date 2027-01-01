#pragma once
// Launcher frame, laid out like the OpenGOAL launcher: a game rail on the
// left (one logo per game, then Settings, About, Quit (desktops) and the community links), the selected page on the
// right, and a 44 px footer with controller/keyboard hints across the bottom.
// Also the activity-log drawer, toasts and the About page.
#include <cstring>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include "brand.h"
#include "../credits.h"
#include "games.h"
#include "install.h"
#include "prompt_bar.h"
#include "widgets.h"

namespace cane::ui {
// Editor: the map editor (launcher/editor/editor_page.h), Localisation: the translation tool (launcher/editor/loc_page.h);
// desktop builds with CANE_LAUNCHER_EDITOR only
enum class View { Game, Install, Settings, About, Editor, Localisation, Mods, ShadowNet };
// The rail's Quit entry: the desktops (Linux incl. the Steam Deck's Game Mode and the Steam Frame, Windows, macOS), where
// the launcher may run full screen from Steam Big Picture with no window buttons. Not on iOS (Apple's guidelines: apps do
// not quit themselves) or Android / the Meta Quest (the system's Back / Home).
#if defined(CANE_IOS) || defined(CANE_ANDROID) || defined(CANE_MOBILE) || defined(__ANDROID__)
inline constexpr bool kQuitEntry = false;
#else
inline constexpr bool kQuitEntry = true;
#endif
// (touch screens: no bar while it would be empty; footer() decides it for the next frame)
#if defined(CANE_ANDROID) || defined(CANE_IOS)
inline constexpr bool kTouchDevice = true;
#else
inline constexpr bool kTouchDevice = false;
#endif
inline bool& footerEmpty() { static bool empty = kTouchDevice; return empty; }
inline float footerHeight() { return footerEmpty() ? 0.0f : px(44); }
// Opens a community link (brand.h) in the system browser; false when that failed.
inline bool openLink(const char* url) {
    try {
        openUrl(url);
        return true;
    } catch (...) {
        return false;
    }
}

// Right-stick scrolling: the innermost focused scroll region consumes it.
inline float& padScrollAmount() {
    static float amount = 0;
    return amount;
}
inline void padScrollHere(ImGuiFocusedFlags focus = ImGuiFocusedFlags_ChildWindows) {
    float& amount = padScrollAmount();
    if (amount == 0 || !ImGui::IsWindowFocused(focus) || ImGui::GetScrollMaxY() <= 0) return;
    ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() + amount * px(1100) * ImGui::GetIO().DeltaTime, 0.0f, ImGui::GetScrollMaxY()));
    amount = 0;
}

class Shell {
public:
    GameId game = GameId::Sly1;
    View view = View::Game;
    // Set when the game or view changed this frame (cleared by the caller).
    bool changed = true;
    // The rail's Quit (kQuitEntry; main.cpp: closes the window, asking first while a game or task runs: askQuit).
    std::function<void()> onQuit;
    void selectGame(GameId next) {
        if (next == game && view == View::Game) return;
        game = next;
        view = View::Game;
        changed = true;
    }
    void open(View next, bool focusPage = true) {
        if (next == view) return;
        view = next;
        changed = true;
        if (focusPage) requestFocus();
    }
    // LB/RB: previous/next game.
    void cycleGame(int direction) {
        int next = static_cast<int>(game);
        do next = (next + direction + kGameCount) % kGameCount;
        while (!listed(static_cast<GameId>(next)));
        selectGame(static_cast<GameId>(next));
        m_chosen = game;
        m_focusRail = true;
    }
    // Puts the pad/keyboard focus on the rail item of the current page.
    void focusRail() { m_focusRail = true; }
    bool railFocused() const {
        const ImGuiID nav = GImGui->NavId;
        return nav && std::find(m_ids.begin(), m_ids.end(), nav) != m_ids.end();
    }
    static float railWidth(float windowWidth) { return std::clamp(std::round(windowWidth * 0.19f), px(196), px(248)); }
    // (a message that is a launcher string, e.g. an error a backend throws, shows translated)
    void toast(const std::string& message, bool ok = true) { m_toasts.push_back({ tr(message), ImGui::GetTime(), ok }); }

    // The rail, drawn straight into the launcher window so pad and keyboard
    // navigation move between it and the page.
    void rail(ImVec2 size) {
        const NavColumn column;
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 o = ImGui::GetWindowPos();
        const float w = railWidth(size.x), bottom = o.y + size.y - footerHeight();
        dl->AddRectFilled(o, { o.x + w, bottom }, u32(color::sidebar));
        dl->AddLine({ o.x + w - px(1), o.y }, { o.x + w - px(1), bottom }, u32(color::divider), px(1));
        m_ids.clear();
        const float pad = px(14);
        // A short landscape display also runs at 1x. Keep room for the five game logos.
        const bool compact = bottom - o.y < px(theme().scale > 1.0f ? 570 : 520);
        // Brand: the emblem with "SafeHouse" beside it, a size smaller when the rail is narrow.
        const float logoH = px(compact ? 40 : 60), logoTop = o.y + px(compact ? 10 : 16);
        ImFont* brandFont = brandWidth(logoH, fonts().title) <= w - pad * 2 ? fonts().title : fonts().heading;
        const float brandW = brandWidth(logoH, brandFont);
        drawBrand(dl, { std::round(o.x + (w - brandW) * 0.5f), logoTop }, logoH, brandFont);
        recordLayout("brand", ImRect({ std::round(o.x + (w - brandW) * 0.5f), logoTop },
                                     { std::round(o.x + (w + brandW) * 0.5f), logoTop + logoH }));
        float y = logoTop + logoH + px(compact ? 8 : 16);
        dl->AddText(fonts().label, fonts().label->FontSize, { o.x + pad + px(6), y }, u32(color::muted), tr("GAMES"));
        y += fonts().label->FontSize + px(compact ? 4 : 8);
        // Footer rows first, so the game tiles can share the rest.
        const bool quit = kQuitEntry && onQuit;
        const float linkH = px(compact ? 24 : 30), tileGap = px(compact ? 4 : 6);
        const auto footerRowsHeight = [&](float rowH) {
            return rowH * (quit ? 4 : 3) + px(quit ? 16 : 12) + px(12) + linkH + px(10);
        };
        // Sly 4 (platform/games.h): a line under the games says that it is in development, without its switch.
        const float noteH = listed(GameId::Sly4) ? 0.0f : fonts().caption->FontSize + px(compact ? 2 : 6);
        const int tiles = kGameCount - (listed(GameId::Sly4) ? 0 : 1);
        const auto tilesFor = [&](float rowH) {
            return std::floor((bottom - footerRowsHeight(rowH) - px(12) - y - noteH - tileGap * (tiles - 1)) / tiles);
        };
        // (a short window, e.g. the smallest 960 x 600, with Quit's third row: the rows a little lower, the tiles smaller)
        const float rowH = compact ? px(28) : quit && tilesFor(px(44)) < px(48) ? px(38) : px(44);
        const float rowsH = footerRowsHeight(rowH);
        const float tileH = std::clamp(tilesFor(rowH), 1.0f, px(86));
        for (const auto& g : games()) {
            if (!listed(g.id)) continue;
            item(g.key, { o.x + pad * 0.5f, y }, { o.x + w - pad * 0.5f, y + tileH }, view != View::Settings && view != View::About && view != View::ShadowNet && game == g.id,
                 [&](ImDrawList* d, const ImRect& bb, bool selected, bool hovered) {
                     const Image& logo = images().games[static_cast<int>(g.id)];
                     if (!logo.texture) return;
                     const float maxW = bb.GetWidth() - px(36), maxH = std::max(1.0f, bb.GetHeight() - px(compact ? 6 : 16));
                     float lw = maxW, lh = lw / logo.aspect;
                     if (lh > maxH) lh = maxH, lw = lh * logo.aspect;
                     const ImVec2 a{ std::round(bb.GetCenter().x - lw * 0.5f + px(2)), std::round(bb.GetCenter().y - lh * 0.5f) };
                     const float alpha = selected ? 1.0f : hovered ? 0.85f : 0.5f;
                     d->AddImage(logo.texture, a, { a.x + lw, a.y + lh }, { 0, 0 }, { 1, 1 }, u32(0xFFFFFF, alpha));
                 },
                 [&, id = g.id] { selectGame(id); }, g.title);
            y += tileH + tileGap;
        }
        if (!listed(GameId::Sly4)) {
            const std::string note = std::string(cane::game(GameId::Sly4).shortName) + ": " + (sly4Asked() ? tr("Not in this version") : tr("In development"));
            ImFont* f = fonts().caption;
            const ImVec2 size = f->CalcTextSizeA(f->FontSize, w - pad * 2, 0, note.c_str());
            const ImVec2 at{ std::round(o.x + (w - size.x) * 0.5f), y };
            dl->AddText(f, f->FontSize, at, u32(color::muted), note.c_str());
            recordLayout(note.c_str(), ImRect(at, { at.x + size.x, at.y + size.y }));
        }
        float ry = bottom - rowsH + px(4);
        dl->AddLine({ o.x + pad, ry }, { o.x + w - pad, ry }, u32(color::divider), px(1));
        ry += px(8);
        const auto drawRow = [&](const char* label, Icon icon) {
            return [label, icon](ImDrawList* d, const ImRect& bb, bool selected, bool hovered) {
                const uint32_t tone = selected || hovered ? color::text : color::text2;
                drawIcon(d, icon, { bb.Min.x + px(26), bb.GetCenter().y }, px(20), u32(tone));
                ImFont* f = selected ? fonts().tab : fonts().body;
                d->AddText(f, f->FontSize, { bb.Min.x + px(48), std::round(bb.GetCenter().y - f->FontSize * 0.5f) }, u32(tone), label);
            };
        };
        const auto row = [&](const char* id, const char* label, Icon icon, View target) {
            item(id, { o.x + pad * 0.5f, ry }, { o.x + w - pad * 0.5f, ry + rowH }, view == target, drawRow(label, icon),
                 [&, target] {
                     game = m_chosen.value_or(game);
                     open(target, false);
                 }, nullptr);
            ry += rowH + px(4);
        };
        // ShadowNet (ui/shadownet_page.h): the account, Cross-Saves and leaderboards
        row("rail-shadownet", "ShadowNet", Icon::Dish, View::ShadowNet);
        row("rail-settings", tr("Settings"), Icon::Cog, View::Settings);
        row("rail-about", tr("About"), Icon::Info, View::About);
        // Quit: like the rows above, but only A / Enter / a click acts (moving the focus onto it does nothing).
        if (quit) {
            item("rail-quit", { o.x + pad * 0.5f, ry }, { o.x + w - pad * 0.5f, ry + rowH }, false, drawRow(tr("Quit"), Icon::Power),
                 [this] { onQuit(); }, nullptr, false);
            ry += rowH + px(4);
        }
        // The community links, side by side under About.
        const float linkW = std::floor((w - pad - px(4)) * 0.5f);
        link("rail-discord", { o.x + pad * 0.5f, ry }, { o.x + pad * 0.5f + linkW, ry + linkH }, "Discord", Icon::Chat, brand::discordUrl,
             tr(brand::discordLabel));
        const ImGuiID discord = m_ids.empty() ? 0 : m_ids.back();
        link("rail-patreon", { o.x + w - pad * 0.5f - linkW, ry }, { o.x + w - pad * 0.5f, ry + linkH }, "Patreon", Icon::Heart,
             brand::patreonUrl, tr(brand::patreonLabel));
        m_focusRail = false;
        // Right (or confirm) on the rail enters the page (on the Discord link, right moves to Patreon).
        const bool inRail = railFocused();
        column.end(inRail);
        if (!inRail || !m_chosen || input::tracker().lastWasMouse()) m_chosen = game;
        if (inRail && navRightPressed() && !input::tracker().lastWasMouse() && GImGui->NavId != discord) requestFocus();
        // Coming back from the page (left), land on the selected item rather
        // than whichever rail item is nearest.
        if (inRail && !m_wasInRail && GImGui->NavJustMovedToId) m_focusRail = true;
        m_wasInRail = inRail;
        // A nav move lands one frame after its key press.
        m_navKey = navKeyDown();
    }
    void footer(ImVec2 size, std::span<const launcher::Hint> hints, input::Family family, const std::string& activity, float progress) {
        const float h = footerHeight();
        const bool touch = kTouchDevice || input::tracker().idle() || (input::tracker().lastWasMouse() && ImGui::GetIO().MouseSource == ImGuiMouseSource_TouchScreen);
        footerEmpty() = touch && activity.empty() && progress < 0 && launcher::measurePromptHints(px(24), hints, family) <= 0;
        if (h <= 0) return;
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetWindowPos();
        const ImVec2 a{ origin.x, origin.y + size.y - h };
        dl->AddRectFilled(a, { origin.x + size.x, origin.y + size.y }, u32(color::surface));
        dl->AddLine(a, { origin.x + size.x, a.y }, u32(color::divider), px(1));
        const float cy = a.y + h * 0.5f;
        if (!activity.empty()) {
            float x = origin.x + px(20);
            if (progress >= 0) {
                spinner(dl, { x + px(8), cy }, px(7));
                x += px(26);
            }
            dl->AddText(fonts().caption, fonts().caption->FontSize, { x, std::round(cy - fonts().caption->FontSize * 0.5f) }, u32(color::text2),
                        activity.c_str());
        }
        ImGui::PushFont(fonts().caption);
        launcher::drawPromptHints(dl, { origin.x + size.x - px(24), cy }, px(24), hints, u32(color::text), u32(color::text2), family);
        ImGui::PopFont();
    }
    // Slide-up log drawer above the footer, over the page.
    void drawer(ImVec2 size, bool* open, const std::deque<std::string>& lines, bool follow) {
        if (!*open) return;
        const float x0 = railWidth(size.x), w = size.x - x0;
        const float h = std::round(size.y * 0.38f);
        const ImVec2 origin = ImGui::GetWindowPos();
        ImGui::SetCursorScreenPos({ origin.x + x0, origin.y + size.y - footerHeight() - h });
        ImGui::PushStyleColor(ImGuiCol_ChildBg, vec(0x0A1222));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(32), px(16) });
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0);
        ImGui::BeginChild("activity-drawer", { w, h }, ImGuiChildFlags_AlwaysUseWindowPadding);
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetWindowPos();
        dl->AddLine(p, { p.x + w, p.y }, u32(color::borderStrong), px(1));
        heading(tr("Activity log"));
        ImGui::SameLine(0, 0);
        ImGui::SetCursorPosX(w - px(32) - px(36));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - px(6));
        if (iconButton(tr("Close log"), Icon::Close, px(36))) *open = false;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, vec(color::bg));
        ImGui::BeginChild("activity-lines", { 0, 0 }, ImGuiChildFlags_Border);
        {
            // Font and colour must be popped inside the child: PopFont()
            // acts on the current window's draw list.
            FontScope f(fonts().caption);
            ColorScope c(color::text2);
            if (lines.empty()) ImGui::TextUnformatted(tr("Nothing yet. Installs, checks, source builds and game output are shown here."));
            for (const auto& line : lines) ImGui::TextUnformatted(line.c_str());
            if (follow) ImGui::SetScrollHereY(1);
            padScrollHere();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
    }
    // Quit while a game or task runs: asks first (main.cpp onQuit). quitDialog draws it; `quit` closes the launcher.
    void askQuit() { m_askQuit = true; }
    void quitDialog(const std::function<void()>& quit) {
        if (m_askQuit) {
            ImGui::OpenPopup("Quit##confirm");
            m_askQuit = false;
        }
        ImGui::SetNextWindowSize({ px(480), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Quit##confirm", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            heading(tr("Quit SafeHouse?"));
            textWrapped(tr("A game or task started from the launcher is still running. Quitting stops it."), fonts().body, color::text2);
            gap(8);
            const float bw = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
            if (button(tr("Cancel"), Tone::Secondary, { bw, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            if (ImGui::IsWindowAppearing()) setFocus(GImGui->LastItemData.ID, ImGui::GetCurrentWindow(), !input::tracker().lastWasMouse());
            ImGui::SameLine(0, px(12));
            if (button(tr("Quit"), Tone::Danger, { bw, 0 }, Icon::Power)) {
                ImGui::CloseCurrentPopup();
                quit();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    void toasts(ImVec2 size) {
        const double now = ImGui::GetTime();
        while (!m_toasts.empty() && now - m_toasts.front().shown > 4.0) m_toasts.pop_front();
        auto* dl = ImGui::GetForegroundDrawList();
        const ImVec2 origin = ImGui::GetMainViewport()->Pos;
        float y = origin.y + size.y - footerHeight() - px(20);
        for (auto it = m_toasts.rbegin(); it != m_toasts.rend(); ++it) {
            const float age = static_cast<float>(now - it->shown);
            const float alpha = std::clamp(std::min(age * 6.0f, (4.0f - age) * 3.0f), 0.0f, 1.0f);
            const float maxW = size.x * 0.5f;
            const auto t = fonts().body->CalcTextSizeA(fonts().body->FontSize, FLT_MAX, maxW, it->text.c_str());
            const ImVec2 b{ origin.x + size.x - px(32), y }, a{ b.x - t.x - px(56), b.y - t.y - px(28) };
            dl->AddRectFilled(a, b, u32(color::raised, alpha), px(10));
            dl->AddRect(a, b, u32(color::borderStrong, alpha), px(10), 0, px(1));
            drawIcon(dl, it->ok ? Icon::Check : Icon::Warning, { a.x + px(22), (a.y + b.y) * 0.5f }, px(18),
                     u32(it->ok ? color::success : color::warning, alpha));
            dl->AddText(fonts().body, fonts().body->FontSize, { a.x + px(40), std::round((a.y + b.y - t.y) * 0.5f) }, u32(color::text, alpha),
                        it->text.c_str(), nullptr, maxW);
            y = a.y - px(10);
        }
    }

private:
    // A small link at the bottom of the rail. Unlike the rail items, moving the focus onto it does nothing:
    // only A / Enter / a click opens it in the browser.
    void link(const char* id, ImVec2 min, ImVec2 max, const char* label, Icon icon, const char* url, const char* tooltip) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImGuiID gid = window->GetID(id);
        const ImRect bb(min, max);
        ImGui::SetCursorScreenPos(min);
        ImGui::ItemSize(bb.GetSize());
        if (!ImGui::ItemAdd(bb, gid)) return;
        m_ids.push_back(gid);
        bool hovered = false, held = false;
        if (ImGui::ButtonBehavior(bb, gid, &hovered, &held) && !openLink(url)) toast(tr("Could not open your web browser"), false);
        auto* dl = window->DrawList;
        if (hovered) dl->AddRectFilled(bb.Min, bb.Max, ink(color::surface), px(8));
        const uint32_t tone = hovered ? color::text : color::text2;
        ImFont* f = fonts().caption;
        const auto t = measure(f, label);
        const float iw = px(16), x = std::round(bb.GetCenter().x - (iw + px(6) + t.x) * 0.5f);
        drawIcon(dl, icon, { x + iw * 0.5f, bb.GetCenter().y }, iw, u32(tone));
        dl->AddText(f, f->FontSize, { x + iw + px(6), std::round(bb.GetCenter().y - t.y * 0.5f) }, u32(tone), label);
        focusRing(bb, gid, px(8));
        recordLayout(id, bb);
        if (hovered && input::tracker().lastWasMouse() && GImGui->HoveredIdTimer > 0.5f) ImGui::SetTooltip("%s\n%s", tooltip, url);
    }
    // One rail entry: selection marker, hover/selection fill, focus ring.
    // Pad/keyboard focus selects (console style); a click selects too.
    // pageItem false: an action (Quit), not a page: no select on focus, A / Enter does not enter the page.
    template <class Draw, class Select>
    void item(const char* id, ImVec2 min, ImVec2 max, bool selected, Draw draw, Select select, const char* tooltip, bool pageItem = true) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImGuiID gid = window->GetID(id);
        const ImRect bb(min, max);
        ImGui::SetCursorScreenPos(min);
        ImGui::ItemSize(bb.GetSize());
        if (!ImGui::ItemAdd(bb, gid)) return;
        m_ids.push_back(gid);
        bool hovered = false, held = false;
        const bool pressed = ImGui::ButtonBehavior(bb, gid, &hovered, &held);
        const bool mouse = input::tracker().lastWasMouse();
        if (pressed) {
            select();
            // A or Enter on the rail enters the page.
            if (!mouse && pageItem) requestFocus();
        } else if (pageItem && GImGui->NavJustMovedToId == gid && m_wasInRail && (m_navKey || navKeyDown()) && !mouse && !selected && !m_focusRail)
            select();
        if (m_focusRail && selected) {
            setFocus(gid, window, !mouse);
            focusRequested() = false;
        }
        auto* dl = window->DrawList;
        if (selected) {
            dl->AddRectFilled(bb.Min, bb.Max, ink(color::raised), px(10));
            dl->AddRectFilled({ bb.Min.x, bb.Min.y + px(10) }, { bb.Min.x + px(3), bb.Max.y - px(10) }, ink(color::cta), px(2));
        } else if (hovered)
            dl->AddRectFilled(bb.Min, bb.Max, ink(color::surface), px(10));
        draw(dl, bb, selected, hovered);
        focusRing(bb, gid, px(10));
        recordLayout(tooltip ? tooltip : id, bb);
        if (tooltip && hovered && mouse && GImGui->HoveredIdTimer > 0.5f) ImGui::SetTooltip("%s", tooltip);
    }
    // A directional key or pad direction was pressed this frame, so a focus
    // change is the player moving (not ImGui's initial focus pick).
    static bool navKeyDown() {
        for (ImGuiKey key : { ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadUp,
                              ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickUp,
                              ImGuiKey_GamepadLStickDown, ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, ImGuiKey_Tab })
            if (ImGui::IsKeyPressed(key, true)) return true;
        return false;
    }
    bool m_navKey = false, m_wasInRail = false;
    // The game whose page was last used. Moving down the rail to Settings passes over the other games' tiles, which
    // selects them: Settings then showed the last tile's game.
    std::optional<GameId> m_chosen;
    struct Toast {
        std::string text;
        double shown;
        bool ok;
    };
    std::deque<Toast> m_toasts;
    std::vector<ImGuiID> m_ids;
    bool m_focusRail = false;
    bool m_askQuit = false;
};

// ---------------------------------------------------------------- About
// A section the About page scrolls to (screenshots: "--screen about:<section id>", launcher/credits.h ids).
inline std::string& aboutScrollTarget() {
    static std::string target;
    return target;
}
// A link of the credits: its label, the address beside it (below it when the line is too narrow); A / Enter, a click
// or a tap opens it in the browser.
inline void creditLink(const char* label, const char* url, float width) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const ImGuiID id = window->GetID(url);
    std::string shown(url);
    for (const char* scheme : { "https://", "http://" })
        if (shown.rfind(scheme, 0) == 0) shown.erase(0, std::strlen(scheme));
    if (shown.rfind("www.", 0) == 0) shown.erase(0, 4);
    ImFont* fl = fonts().body;
    ImFont* fu = fonts().caption;
    const ImVec2 ls = measure(fl, label), us = measure(fu, shown.c_str());
    const float avail = std::max(width, px(80));
    const float padX = px(6), padY = px(4), gapX = px(10);
    const bool oneLine = padX * 2 + ls.x + gapX + us.x <= avail;
    const ImVec2 size{ std::min(avail, padX * 2 + (oneLine ? ls.x + gapX + us.x : std::max(ls.x, us.x))),
                       padY * 2 + (oneLine ? std::max(ls.y, us.y) : ls.y + us.y + px(2)) };
    const ImVec2 p = window->DC.CursorPos;
    // (a hair to the left, so the label lines up with the text above while the hover fill has room)
    const ImRect bb({ p.x - padX, p.y }, { p.x - padX + size.x, p.y + size.y });
    ImGui::ItemSize(ImVec2(size.x - padX, size.y));
    if (!ImGui::ItemAdd(bb, id)) return;
    bool hovered = false, held = false;
    if (ImGui::ButtonBehavior(bb, id, &hovered, &held)) openLink(url);
    auto* dl = window->DrawList;
    if (hovered) {
        dl->AddRectFilled(bb.Min, bb.Max, ink(held ? color::border : color::raised), px(6));
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    const uint32_t tone = hovered ? color::primaryHover : color::accent;
    const ImVec2 lp{ bb.Min.x + padX, bb.Min.y + padY };
    dl->AddText(fl, fl->FontSize, lp, ink(tone), label);
    dl->AddLine({ lp.x, lp.y + ls.y - px(1) }, { lp.x + ls.x, lp.y + ls.y - px(1) }, ink(tone, hovered ? 1.0f : 0.45f), px(1));
    const ImVec2 up = oneLine ? ImVec2{ lp.x + ls.x + gapX, lp.y + std::round((ls.y - us.y) * 0.5f) } : ImVec2{ lp.x, lp.y + ls.y + px(2) };
    dl->PushClipRect(bb.Min, bb.Max, true);
    dl->AddText(fu, fu->FontSize, up, ink(color::muted), shown.c_str());
    dl->PopClipRect();
    focusRing(bb, id, px(6));
    recordLayout((std::string("credits-link ") + url).c_str(), bb);
    if (hovered && input::tracker().lastWasMouse() && GImGui->HoveredIdTimer > 0.5f) ImGui::SetTooltip("%s", url);
}
// The developers (launcher/credits.h): each one's picture in a round frame, the name and the role. The frame takes
// the developer's colour under the pointer.
// (drawn on the page itself, not as a child card: a child grows at most to the window's height, which the list exceeds)
inline void developersCard(float width) {
    auto* dl = ImGui::GetWindowDrawList();
    const float pad = px(24);
    const ImVec2 cardMin = ImGui::GetCursorScreenPos(), cardTop{ cardMin.x + pad, cardMin.y + pad };
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos(cardTop);
    ImGui::BeginGroup();
    heading(tr("Developers"));
    gap(4);
    const float d = px(64), r = d * 0.5f;
    const float avail = width - pad * 2;
    // two columns when each still has room for a role on two lines
    const int columns = avail >= px(640) ? 2 : 1;
    const float colW = (avail - px(16) * float(columns - 1)) / float(columns);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    float y = origin.y, rowH = 0;
    int i = 0;
    for (const auto& who : credits::kDevelopers) {
        const int col = i % columns;
        if (col == 0 && i) y += rowH + px(14), rowH = 0;
        const ImVec2 p{ origin.x + float(col) * (colW + px(16)), y };
        const ImVec2 c{ p.x + r, p.y + r };
        // (a very narrow card: the name and role under the picture)
        const bool below = colW - d - px(16) < px(120);
        const float textX = below ? p.x : p.x + d + px(16), wrap = below ? colW : colW - d - px(16);
        const char* role = tr(who.role);
        const ImVec2 ns = measure(fonts().tab, who.name);
        const ImVec2 rs = fonts().caption->CalcTextSizeA(fonts().caption->FontSize, FLT_MAX, wrap, role);
        const float textH = ns.y + px(2) + rs.y, h = below ? d + px(8) + textH : std::max(d, textH);
        const ImRect row(p, { p.x + colW, p.y + h });
        const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && row.Contains(ImGui::GetIO().MousePos);
        const uint32_t ring = who.colour;
        dl->AddCircleFilled(c, r, ink(ring, hovered ? 0.55f : 0.22f), 64);
        if (const ImTextureID picture = size_t(i) < images().developers.size() ? images().developers[size_t(i)] : ImTextureID{})
            dl->AddImageRounded(picture, { c.x - r, c.y - r }, { c.x + r, c.y + r }, { 0, 0 }, { 1, 1 }, IM_COL32_WHITE, r, ImDrawFlags_RoundCornersAll);
        dl->AddCircle(c, r, ink(hovered ? ring : color::borderStrong), 64, px(hovered ? 2.5f : 1.5f));
        const float ty = below ? p.y + d + px(8) : p.y + std::max(0.0f, (d - textH) * 0.5f);
        dl->AddText(fonts().tab, fonts().tab->FontSize, { textX, ty }, ink(color::text), who.name);
        dl->AddText(fonts().caption, fonts().caption->FontSize, { textX, ty + ns.y + px(2) }, ink(color::text2), role, nullptr, wrap);
        recordLayout((std::string("developer ") + who.name).c_str(), row);
        rowH = std::max(rowH, h);
        ++i;
    }
    y += rowH;
    ImGui::EndGroup();
    recordLayout("credits-developers", ImRect(cardTop, { cardTop.x + avail, y }));
    const ImVec2 cardMax{ cardMin.x + width, y + pad };
    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(cardMin, cardMax, ink(color::surface), px(12));
    dl->AddRect(cardMin, cardMax, ink(color::border), px(12), 0, px(1));
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(cardMin);
    ImGui::Dummy({ width, cardMax.y - cardMin.y });
}
inline void aboutPage() {
    ImGuiWindow* page = ImGui::GetCurrentWindow();
    titleBar(tr("About"), false);
    const ImVec2 area = ImGui::GetContentRegionAvail();
    const bool wide = area.x >= px(820);
    const float leftW = wide ? std::floor((area.x - px(24)) * 0.46f) : area.x;
    // (screenshots: the page scrolled so a section is at the top)
    auto scrollHere = [&](const char* id) {
        if (aboutScrollTarget() == id) ImGui::SetScrollFromPosY(page, ImGui::GetCursorScreenPos().y - page->Pos.y - px(36), 0.0f);
    };
    beginCard("about-intro", { leftW, 0 }, 28);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float logoH = px(120);
        drawGlow(ImGui::GetWindowDrawList(), { p.x + logoH * images().logoAspect * 0.5f, p.y + logoH * 0.5f }, logoH * 0.62f, logoH * 0.6f);
        ImFont* f = brandWidth(logoH, fonts().display) <= ImGui::GetContentRegionAvail().x ? fonts().display : fonts().title;
        drawBrand(ImGui::GetWindowDrawList(), p, logoH, f);
        recordLayout("about-brand", ImRect(p, { p.x + brandWidth(logoH, f), p.y + logoH }));
        ImGui::Dummy({ brandWidth(logoH, f), logoH });
    }
    gap(8);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        textWrapped(tr(brand::credit), fonts().body, color::text);
        recordLayout("credits-safehouse", ImRect(p, { p.x + ImGui::GetContentRegionAvail().x, ImGui::GetCursorScreenPos().y }));
    }
    gap(2);
    textWrapped(tr("Sly 1 and Sly 2 are fully playable. Sly 3 is playable too and is the newest port, so please report any problem you find."),
                fonts().caption, color::text2);
    divider(14);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        heading(tr("Community"));
        caption(tr("News, help and the upcoming ThiefRush multiplayer fork."), color::text2);
        gap(2);
        if (button(tr(brand::discordLabel), Tone::Secondary, { 0, 0 }, Icon::Chat)) openLink(brand::discordUrl);
        takeFocus(!input::tracker().lastWasMouse());
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", brand::discordUrl);
        if (button(tr(brand::patreonLabel), Tone::Secondary, { 0, 0 }, Icon::Heart)) openLink(brand::patreonUrl);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", brand::patreonUrl);
        recordLayout("credits-community", ImRect(p, { p.x + ImGui::GetContentRegionAvail().x, ImGui::GetCursorScreenPos().y }));
    }
    endCard();
    if (wide) ImGui::SameLine(0, px(24));
    else gap(4);
    scrollHere("developers");
    developersCard(wide ? area.x - leftW - px(24) : area.x);
    gap(4);
    // The full credits (launcher/credits.h, the same sections as the Collection Style Launcher's Credits panel; the
    // introduction, the developers and the community links are shown above).
    // (drawn on the page itself, not as a child card: a child grows at most to the window's height, the credits do not
    // fit in that on a small screen)
    auto* pdl = ImGui::GetWindowDrawList();
    const ImVec2 cardMin = ImGui::GetCursorScreenPos();
    const float pad = px(24), inner = area.x - pad * 2, right = cardMin.x + area.x - pad;
    pdl->ChannelsSplit(2);
    pdl->ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos({ cardMin.x + pad, cardMin.y + pad });
    ImGui::BeginGroup();
    heading(tr("Credits"));
    gap(4);
    // text wrapped at the card's inner right edge
    auto wrapped = [&](const char* value, ImFont* font, uint32_t rgb) {
        FontScope f(font);
        ColorScope c(rgb);
        ImGui::PushTextWrapPos(right - page->Pos.x + page->Scroll.x);
        ImGui::TextUnformatted(value);
        ImGui::PopTextWrapPos();
    };
    // wide: the headings in a column on the left; narrow: above their text
    const bool columns = inner >= px(620);
    const float labelW = columns ? std::floor(std::min(px(280), inner * 0.3f)) : 0.0f, bodyX = columns ? labelW + px(24) : 0.0f;
    const float x0 = cardMin.x + pad;
    bool first = true;
    for (const credits::Section& section : credits::sections()) {
        const std::string_view id = section.id;
        if (id == "safehouse" || id == "developers" || id == "community") continue;
        if (!first) {
            ImGui::Dummy({ 1, px(2) });
            const ImVec2 p = ImGui::GetCursorScreenPos();
            pdl->AddLine({ x0, p.y }, { right, p.y }, ink(color::divider), px(1));
            ImGui::Dummy({ 1, px(6) });
        }
        first = false;
        ImGui::SetCursorScreenPos({ x0, ImGui::GetCursorScreenPos().y });
        scrollHere(section.id);
        const ImVec2 top = ImGui::GetCursorScreenPos();
        const char* headingText = tr(section.heading);
        float headingH = 0;
        if (columns) {
            pdl->AddText(fonts().caption, fonts().caption->FontSize, { top.x, top.y + px(2) }, ink(color::muted), headingText, nullptr, labelW);
            headingH = fonts().caption->CalcTextSizeA(fonts().caption->FontSize, FLT_MAX, labelW, headingText).y + px(2);
        } else
            wrapped(headingText, fonts().caption, color::muted);
        ImTextureID picture = section.picture ? (std::string_view(section.picture) == "logo" ? images().logo : images().icon) : nullptr;
        float y = columns ? top.y : ImGui::GetCursorScreenPos().y;
        const float y0 = y;
        if (picture) {
            const ImVec2 p{ top.x + bodyX, y };
            pdl->AddRectFilled(p, { p.x + px(48), p.y + px(48) }, ink(color::raised), px(10));
            const float aspect = std::string_view(section.picture) == "logo" ? images().logoAspect : 1.0f;
            const float w = aspect >= 1 ? px(40) : px(40) * aspect, h = aspect >= 1 ? px(40) / aspect : px(40);
            pdl->AddImage(picture, { p.x + px(24) - w * 0.5f, p.y + px(24) - h * 0.5f }, { p.x + px(24) + w * 0.5f, p.y + px(24) + h * 0.5f });
        }
        const float textLeft = bodyX + (picture ? px(62) : 0.0f);
        for (const credits::Line& line : section.lines) {
            ImGui::SetCursorScreenPos({ top.x + textLeft, y });
            if (line.kind == credits::Line::Link) creditLink(tr(line.text), line.url, right - (top.x + textLeft));
            else if (line.kind == credits::Line::Text) wrapped(tr(line.text), fonts().body, color::text);
            y = ImGui::GetCursorScreenPos().y;
        }
        if (picture) y = std::max(y, y0 + px(48) + ImGui::GetStyle().ItemSpacing.y);
        if (id == "licences") {
            const fs::path licences = executableDirectory().parent_path() / "licenses";
            std::error_code ec;
            if (fs::is_directory(licences, ec)) {
                ImGui::SetCursorScreenPos({ top.x + textLeft, y + px(4) });
                if (button(tr("Open licences"), Tone::Quiet, { 0, 0 }, Icon::Folder)) try {
                        openFolder(licences);
                    } catch (...) {
                    }
                y = ImGui::GetCursorScreenPos().y;
            }
        }
        y = std::max(y, top.y + headingH);
        ImGui::SetCursorScreenPos({ top.x, y });
        ImGui::Dummy({ inner, 0 });
        recordLayout((std::string("credits-") + section.id).c_str(), ImRect(top, { top.x + inner, y }));
    }
    ImGui::EndGroup();
    const ImVec2 cardMax{ cardMin.x + area.x, ImGui::GetItemRectMax().y + pad };
    pdl->ChannelsSetCurrent(0);
    pdl->AddRectFilled(cardMin, cardMax, ink(color::surface), px(12));
    pdl->AddRect(cardMin, cardMax, ink(color::border), px(12), 0, px(1));
    pdl->ChannelsMerge();
    ImGui::SetCursorScreenPos(cardMin);
    ImGui::Dummy({ area.x, cardMax.y - cardMin.y });
    recordLayout("about-credits", ImRect(cardMin, cardMax));
}
} // namespace cane::ui
