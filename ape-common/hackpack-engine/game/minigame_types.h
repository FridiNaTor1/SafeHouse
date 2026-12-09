#pragma once
// Bentley's Hackpack's types the shared minigames' headers name (ape-common/minigames/systemcracker.h: XMB nodes, the
// debug menu's readouts). The full engine layer the sources use is minigame_host.h.
#include "../ape/xmb.h"
#include "debug.h"

#include <cstddef>

namespace game {
// The game's player slots for a level (GameApp +0x1d, FUN_0047c8c0): 2 when its LevelParams sets h_35ad9f0b (bit 24 of
// the level flags +0x15c4, FUN_00481aa8: System Cracker09Multi, Alter Ego06 / 07 Multi), else 1. The <Player> entries
// past the slots are not players (Sly 4's story System Crackers list their vehicles there).
inline size_t LevelPlayerSlots(const ape::XmbNode& levelParams) {
    bool two = false;
    levelParams.GetBool(0x35ad9f0bu, &two, false);
    return two ? 2 : 1;
}
}  // namespace game
