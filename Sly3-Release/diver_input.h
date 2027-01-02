#pragma once

#include "actioninput.h"
#include "pcinput.h"

namespace sly3 {
bool FDiverKeyboardActive3();
uint32_t DiverKeyboardStrokes3();

// Read the player's existing movement, attack and sprint bindings, including
// mouse buttons. The diver uses native face buttons for strokes and the
// sticks for aim. The gamepad sample must never pass through this mapping.
inline void MapDiverKeyboard3(std::array<bool, PCA_Max>& buttons,
                             std::array<bool, cane::sly2input::kActionCount>& actions)
{
    const auto source = buttons;
    buttons[PCA_Up] = buttons[PCA_Down] = buttons[PCA_Left] = buttons[PCA_Right] = false;
    buttons[PCA_Triangle] = source[PCA_Up] && !source[PCA_Down];
    buttons[PCA_Cross] = source[PCA_Down] && !source[PCA_Up];
    buttons[PCA_Square] = source[PCA_Left] && !source[PCA_Right];
    buttons[PCA_Circle] = source[PCA_Right] && !source[PCA_Left];
    buttons[PCA_R1] = source[PCA_Square];
    buttons[PCA_L1] = source[PCA_R1];

    // Advanced PADCTL reconstructs its buttons from actions. Triangle alone
    // has no legacy action and keeps its native press timestamp.
    for (int i : {PCA_Up, PCA_Down, PCA_Left, PCA_Right, PCA_Square, PCA_Circle, PCA_Cross, PCA_L1, PCA_R1})
        actions[size_t(cane::sly2input::legacyButtonAction(i))] = buttons[i];
}
}
