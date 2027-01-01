#pragma once

#include "joy.h"

namespace sly3 {
// A touch trigger is a digital control. Convert it to the same axis the
// recon camera reads, before the raw R2 press can reach the photo helper.
struct BinocTouchZoom {
    uint16_t captured = 0;

    void update(bool basicTouch, bool recon, uint16_t& buttons, float& rightY)
    {
        if (!basicTouch) {
            captured = 0;
            return;
        }
        // A held zoom button must not start a gadget when the view closes.
        captured &= buttons;
        if (recon) {
            captured = buttons & (BTN_L2 | BTN_R2);
            if (captured)
                rightY = float(bool(captured & BTN_R2)) - float(bool(captured & BTN_L2));
        }
        buttons &= ~captured;
    }
};
} // namespace sly3
