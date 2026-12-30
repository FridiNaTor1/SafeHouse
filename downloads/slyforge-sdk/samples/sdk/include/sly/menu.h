#pragma once
#ifndef SLY_BEHAVIOR_V2
#include "behavior.h"
#endif

// Optional ui.menu protocol for behavior.2 vehicles. Reply during MenuLayout
// only. The Interaction result still determines whether input is allowed.
namespace slyforge::behavior {
inline constexpr auto MenuLayout = static_cast<Phase>(17);
inline constexpr unsigned MenuOpen = 128;
enum MenuAction : unsigned { Place = 1, Remove = 2 };
enum DoorButton : unsigned { InteractTriangle, InteractCircle, InteractSquare };
struct MenuRow { MenuAction action; char label[48]; };
struct MenuResult {
    Header header;
    unsigned count;
    DoorButton doorButton;
    char title[48], prompt[48], notice[96];
    MenuRow rows[2];

    // Empty strings select the localized game defaults. Plain UTF-8 only.
    template<unsigned N>
    static bool text(char (&dest)[N], const char* value) {
        if (!value) return false;
        unsigned n = 0;
        while (value[n] && n < N) ++n;
        if (n == N) return false;
        for (unsigned i = 0; i <= n; ++i) dest[i] = value[i];
        return true;
    }
    // Return no rows while driving. Remove is available only when Parked.
    bool add(MenuAction action, const char* label = "") {
        if (count >= 2 || (count && rows[0].action == action) || !text(rows[count].label,label)) return false;
        rows[count++].action = action;
        return true;
    }
};
static_assert(sizeof(MenuResult) == 312);
}
