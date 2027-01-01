#pragma once

#include <GLFW/glfw3.h>

namespace sly3 {
// Capture the labelled touch triggers before controller bindings can also
// turn one of them into a shutter, face button or R3 press.
struct BinocTouchZoom {
    bool left = false, right = false;

    void update(bool basicTouch, bool recon, GLFWgamepadstate& pad)
    {
        if (!basicTouch) {
            left = right = false;
            return;
        }
        // A held zoom button must not start a gadget when the view closes.
        auto capture = [recon](float& axis, bool& held) {
            held = (recon || held) && axis > 0.5f;
            if (held) axis = -1.0f;
        };
        capture(pad.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER], left);
        capture(pad.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER], right);
        // GLFW Y is positive down. Leave camera drags alone between taps.
        if (recon && (left || right))
            pad.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] = float(left) - float(right);
    }
};
} // namespace sly3
