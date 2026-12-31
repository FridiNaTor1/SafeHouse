// The on-screen pad's room (phones and tablets, touch_layout: TouchLayout.java, iOS SHTouchPad): the pages the ports
// draw over a game (Graphics, Controls, the debug menu) stand between its buttons, so every word can be read. While a
// Scope lives, the HUD canvas (display.h uiScale / uiOffset) is made smaller around the page and moved below Select and
// Start; the page draws as always and must be flushed inside it.
#pragma once

#include <glm/vec2.hpp>

#include <algorithm>
#include <cstdlib>

namespace cane::touchpanel {

// The menus' pad in canvas units (640 x 448; the pad's unit is the picture's height: 480 across, 448 down): the d-pad and
// the face buttons reach .438 of it from the sides, Select and Start .11 from the top.
constexpr float kSide = 214.0f, kTop = 51.0f, kBottom = 445.0f;

// (SLY2N_TOUCHPANEL=1: the same page on the desktop, for pictures)
inline bool Active(bool fTouchPad) {
    static const bool s_fTest = std::getenv("SLY2N_TOUCHPANEL") != nullptr;
    return fTouchPad || s_fTest;
}

class Scope {
public:
    // half: the page's half width around the canvas's middle; yTop, yBottom: its edges
    Scope(glm::vec2& scale, glm::vec2& offset, bool fActive, float half, float yTop, float yBottom)
        : m_scale(scale), m_offset(offset), m_scaleOld(scale), m_offsetOld(offset) {
        if (!fActive || scale.x <= 0.0f) return;
        const float room = 320.0f / scale.x - kSide;
        // (a 4:3 tablet has no room between the buttons: never smaller than can be read)
        const float s = std::clamp(std::min(room / half, (kBottom - kTop) / (yBottom - yTop)), 0.62f, 1.0f);
        const float down = std::max(kTop - (224.0f - s * (224.0f - yTop)), 0.0f);
        offset.y -= down / 224.0f * scale.y;
        scale *= s;
    }
    ~Scope() { m_scale = m_scaleOld, m_offset = m_offsetOld; }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    glm::vec2 &m_scale, &m_offset;
    glm::vec2 m_scaleOld, m_offsetOld;
};

}  // namespace cane::touchpanel
