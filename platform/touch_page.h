#pragma once
// Reads the finger on the game's open page (page_finger.h), on phones and in the desktop's scripted runs.
#include "mobile_app.h"
#include "page_finger.h"
#include "touch_layout.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace cane::touch {

#if !defined(CANE_MOBILE)
// (tests, desktop) SLY2N_TOUCHSCRIPT="frame:x,y[>x2,y2][+N];...": fingers on a view of this size in pixels, from the
// page's frame for N frames (4), through the pad's layout as in the apps.
class ScriptedPage {
public:
    ScriptedPage() {
        const char* p = std::getenv("SLY2N_TOUCHSCRIPT");
        while (p && *p) {
            Finger f;
            int n = 0;
            if (std::sscanf(p, "%d:%f,%f%n", &f.frame, &f.x0, &f.y0, &n) != 3) break;
            p += n, f.x1 = f.x0, f.y1 = f.y0;
            if (*p == '>' && std::sscanf(p, ">%f,%f%n", &f.x1, &f.y1, &n) == 2) p += n;
            if (*p == '+' && std::sscanf(p, "+%d%n", &f.frames, &n) == 1) p += n;
            m_fingers.push_back(f);
            if (*p == ';') ++p;
            else break;
        }
    }
    PageFinger::Sample take(int width, int height) {
        if (m_fingers.empty()) return {};
        if (m_layout.width != float(width) || m_layout.height != float(height)) {
            m_layout.layout(float(width), float(height), 0, 0, 0, 0);
            m_layout.setContext(Layout::CONTEXT_PAGE);
        }
        for (size_t i = 0; i < m_fingers.size(); ++i) {
            const Finger& f = m_fingers[i];
            const int n = m_frame - f.frame;
            if (n < 0 || n > f.frames) continue;
            const float t = f.frames > 1 ? Layout::clamp(float(n) / float(f.frames - 1), 0, 1) : 0;
            const float x = f.x0 + (f.x1 - f.x0) * t, y = f.y0 + (f.y1 - f.y0) * t;
            if (n == 0) std::printf("touch script: frame %d finger at %.0f,%.0f on element %d\n", m_frame, x, y, m_layout.down(long(i), x, y));
            else if (n < f.frames) m_layout.move(long(i), x, y);
            else m_layout.up(long(i));
            publish(m_layout, m_finger);
        }
        ++m_frame;
        return m_finger.take();
    }
    static void publish(const Layout& layout, PageFinger& finger) {
        const bool held = layout.held(Layout::PAGE);
        finger.set(held, held ? layout.pointerX(Layout::PAGE) / layout.width : 0, held ? layout.pointerY(Layout::PAGE) / layout.height : 0);
    }

private:
    struct Finger {
        int frame = 0, frames = 4;
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };
    std::vector<Finger> m_fingers;
    Layout m_layout;
    PageFinger m_finger;
    int m_frame = 0;
};
#endif

// Once a frame of the open page; width, height: the window's framebuffer. x, y come back in its pixels.
inline PageFinger::Sample TakePageFinger(int width, int height) {
#if defined(CANE_MOBILE)
    PageFinger::Sample s = cane::mobile::pageFinger().take();
#else
    static ScriptedPage script;
    PageFinger::Sample s = script.take(width, height);
#endif
    s.x *= float(width), s.y *= float(height);
    return s;
}

}  // namespace cane::touch
