#pragma once
// The debug menu's Co-Op page (coop.h, debug_menu.h), the same rows in every game: Players (Off / 2 / 3 / 4), each
// player's device and character, Teleport to Player N, the split screen's options. The game gives its own actions
// (Hooks) and draws the rows with its own font, as for its other pages.
#include <functional>
#include <string>
#include <vector>

#include "coop.h"
#include "debug_menu.h"

namespace cane::coop {

struct MenuHooks {
    Settings* psettings = nullptr;
    std::function<void(int)> setPlayers;                 // 1 = off
    std::function<std::string(int)> seatText;            // a player's device ("press any button to join" while waiting)
    std::function<bool(int)> inWorld;                    // the player plays in this world now
    int ccharacters = 1;
    std::function<std::string(int)> characterName;       // the game's character index -> its name
    std::function<void(int, int)> setCharacter;          // (player, character)
    std::function<void(int)> teleportTo;                 // the menu's player goes next to player n
    int iplayerSelf = 0;                                 // whose menu this is
    std::function<void()> save;                          // the settings changed
    std::function<void(const std::string&)> status;
};

inline std::string playersText(int n) { return n <= 1 ? std::string("Off") : std::to_string(n) + " Players"; }

inline std::vector<debugmenu::Item> menuRows(const MenuHooks& h) {
    std::vector<debugmenu::Item> a;
    Settings& s = *h.psettings;
    auto add = [&](const std::string& label, std::function<void()> pfn, const std::string& value = {}) -> debugmenu::Item& {
        debugmenu::Item it;
        it.label = label;
        it.value = value;
        it.pfn = std::move(pfn);
        a.push_back(std::move(it));
        return a.back();
    };
    // Players: Cross steps through Off, 2, 3, 4; left / right too
    {
        auto set = [h](int n) {
            h.setPlayers(n);
            if (h.status) h.status(n <= 1 ? "co-op off" : std::to_string(n) + " players: each new player presses a button on their controller");
        };
        auto& it = add("Players", [set, &s] { set(s.players >= kMaxPlayers ? 1 : s.players + 1); }, "<  " + playersText(s.players) + "  >");
        it.pfnAdjust = [set, &s](int dir) { set(std::clamp(s.players + dir, 1, kMaxPlayers)); };
    }
    if (s.players > 1) {
        for (int i = 0; i < s.players; ++i) {
            auto& dev = add(playerName(i) + (i == h.iplayerSelf ? " (you)" : ""), nullptr, h.seatText(i));
            dev.fDim = true;
            auto stepChar = [h, i, &s](int dir) {
                const int c = std::max(1, h.ccharacters);
                const int n = (s.acharacter[size_t(i)] + dir + c) % c;
                h.setCharacter(i, n);
                if (h.status) h.status(playerName(i) + ": " + h.characterName(n));
            };
            if (i == 0) continue;   // (player 1's character: the game's own, the Character page / the safe house)
            auto& ch = add("   Character", [stepChar] { stepChar(1); }, "<  " + h.characterName(s.acharacter[size_t(i)]) + "  >");
            ch.pfnAdjust = stepChar;
        }
        for (int i = 0; i < s.players; ++i)
            if (i != h.iplayerSelf && h.inWorld(i)) add("Teleport to " + playerName(i), [h, i] { h.teleportTo(i); });
        auto toggle = [h](bool& f, const char* what) {
            f = !f;
            if (h.save) h.save();
            if (h.status) h.status(std::string(what) + (f ? " on" : " off"));
        };
        add("Shared HUD Bar", [toggle, &s] { toggle(s.fSharedBar, "shared HUD bar"); }, debugmenu::strOnOff(s.fSharedBar));
        add("Player Markers", [toggle, &s] { toggle(s.fMarkers, "player markers"); }, debugmenu::strOnOff(s.fMarkers));
        add("Teammate Arrows", [toggle, &s] { toggle(s.fOffscreenArrows, "teammate arrows"); }, debugmenu::strOnOff(s.fOffscreenArrows));
        {
            auto step = [h, &s](int dir) {
                s.viewScalePercent = std::clamp(s.viewScalePercent + 25 * dir, 50, 100);
                if (h.save) h.save();
                if (h.status) h.status("each view renders at " + std::to_string(s.viewScalePercent) + " %");
            };
            auto& it = add("View Resolution", [step, &s] { s.viewScalePercent = s.viewScalePercent <= 50 ? 100 : s.viewScalePercent; step(-1); },
                           "<  " + std::to_string(s.viewScalePercent) + " %  >");
            it.pfnAdjust = step;
        }
    }
    add("Remember Across Restarts", [h, &s] {
        s.fRemember = !s.fRemember;
        if (h.save) h.save();
        if (h.status) h.status(s.fRemember ? "co-op remembered for the next start" : "co-op for this session only");
    }, debugmenu::strOnOff(s.fRemember));
    return a;
}

}  // namespace cane::coop
