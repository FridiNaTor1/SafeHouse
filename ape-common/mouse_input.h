#pragma once

#include <array>

namespace ape {

// Mouse state in the 1280x720 GUI space.
struct MouseState {
    float x = -1, y = -1;
    int scroll = 0;  // Positive toward the previous item.
    bool inside = false, moved = false, clicked = false, rightClicked = false, leftHeld = false;
};

struct GuiMousePosition {
    float x, y;
    bool inside;
};

// Fit the GUI inside the centered picture. All dimensions are positive window units.
GuiMousePosition MapGuiMousePosition(double x, double y, int windowWidth, int windowHeight,
                                    int pictureWidth, int pictureHeight);

// Treat the distance from the start of a left-button drag as stick deflection.
class MouseOrbit {
public:
    std::array<float, 2> Apply(const MouseState& mouse, float stickX, float stickY);

private:
    float m_x = 0, m_y = 0;
    bool m_dragging = false;
};

} // namespace ape
