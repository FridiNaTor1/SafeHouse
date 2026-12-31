#include "mouse_input.h"

#include <algorithm>
#include <cstdint>

namespace ape {

GuiMousePosition MapGuiMousePosition(double x, double y, int windowWidth, int windowHeight,
                                    int pictureWidth, int pictureHeight) {
    int width = pictureWidth;
    int height = int(int64_t(pictureWidth) * 9 / 16);
    if (height > pictureHeight) {
        height = pictureHeight;
        width = int(int64_t(pictureHeight) * 16 / 9);
    }
    width = std::max(1, width);
    height = std::max(1, height);
    constexpr float guiWidth = 1280, guiHeight = 720;
    const float guiX = float((x - (double(windowWidth) - width) / 2.0) * guiWidth / width);
    const float guiY = float((y - (double(windowHeight) - height) / 2.0) * guiHeight / height);
    return {guiX, guiY, guiX >= 0 && guiY >= 0 && guiX < guiWidth && guiY < guiHeight};
}

std::array<float, 2> MouseOrbit::Apply(const MouseState& mouse, float stickX, float stickY) {
    if (mouse.clicked && mouse.leftHeld) {
        m_x = mouse.x;
        m_y = mouse.y;
        m_dragging = true;
    }
    if (!mouse.leftHeld) m_dragging = false;
    if (!m_dragging) return {stickX, stickY};
    constexpr float range = 220.0f;
    return {std::clamp((mouse.x - m_x) / range, -1.0f, 1.0f),
            std::clamp((mouse.y - m_y) / range, -1.0f, 1.0f)};
}

} // namespace ape
