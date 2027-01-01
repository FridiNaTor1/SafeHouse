#pragma once
// A finger on a full page of the game (the Trophies page): while one is open (TouchContext::Page) the on-screen pad
// keeps the menus' buttons, and a finger that lands on none of them belongs to the page: it scrolls, picks a row, taps
// Back; nothing steers or turns meanwhile. The apps (TouchControls.java, touch_overlay.mm) set it from their UI thread,
// the page takes it once a frame (touch_page.h). The mouse is not involved, so the prompts stay the touch pad's.
#include <algorithm>
#include <mutex>

namespace cane::touch {

class PageFinger {
public:
    // x, y: 0..1 of the view, from its left top
    struct Sample {
        bool any = false;                                    // there is a finger, or it was lifted just now
        bool held = false, clicked = false, moved = false;   // clicked: it came down
        float x = 0, y = 0;
    };
    // Every change of the finger. A tap may start and end between two frames, so nothing is lost: take() shows it down
    // where it came down, then where it went, then lifted.
    void set(bool held, float x, float y) {
        std::lock_guard lock(m_mutex);
        if (held) {
            x = std::clamp(x, 0.0f, 1.0f), y = std::clamp(y, 0.0f, 1.0f);
            if (!m_held) m_down = true, m_xDown = x, m_yDown = y;
            m_x = x, m_y = y;
        }
        m_held = held;
    }
    void clear() {
        std::lock_guard lock(m_mutex);
        m_held = m_down = false;
        m_shown = {};
    }
    Sample take() {
        std::lock_guard lock(m_mutex);
        m_shown.any = m_shown.held || m_down;
        m_shown.clicked = m_shown.moved = false;
        if (m_down && m_shown.held) {   // (a second tap already: the first one's end comes before it)
            m_shown.held = false;
        } else if (m_down) {
            m_down = false;
            m_shown = {true, true, true, true, m_xDown, m_yDown};
        } else if (m_shown.held && (m_shown.x != m_x || m_shown.y != m_y)) {
            m_shown.x = m_x, m_shown.y = m_y, m_shown.moved = true;
        } else {
            m_shown.held = m_shown.held && m_held;
        }
        return m_shown;
    }

private:
    std::mutex m_mutex;
    bool m_held = false, m_down = false;
    float m_x = 0, m_y = 0, m_xDown = 0, m_yDown = 0;
    Sample m_shown;
};

}  // namespace cane::touch
