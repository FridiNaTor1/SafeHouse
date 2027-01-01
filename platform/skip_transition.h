#pragma once

// Presentation only. Script clocks and the skip's stop conditions use simulation steps.
// Keep the intermediate world out of camera textures, FSR and the overlay capture.
#include <algorithm>
#include <cmath>

namespace cane {
class SkipTransition
{
    double nextDraw = 0;
    double reveal = -1;
    bool covered = false;
    unsigned pulses = 0;

public:
    bool visible() const { return covered; }
    unsigned pulseCount() const { return pulses; }

    void begin(double now)
    {
        pulses = 0;
        if (!covered) nextDraw = now + 80;  // Most short skips need no card.
    }

    bool due(double now)
    {
        if (now < nextDraw) return false;
        ++pulses;
        nextDraw = now + 40;
        covered = true;
        reveal = -1;
        return true;
    }

    // Only called outside the step, with the game's HUD batch closed.
    void drawCover(double now) const
    {
        g_hud.Begin();
        // Sly 3 uses a strict depth comparison. Keep each layer closer than the last.
        const glm::vec2 half = glm::vec2(320, 224) / glm::max(g_display.uiScale, glm::vec2(.01f));
        const glm::vec2 centre = glm::vec2(320, 224) + glm::vec2(-1, 1) * g_display.uiOffset * half;
        const glm::vec2 lo = centre - half, hi = centre + half;
        g_hud.FillScreenRect(lo.x, lo.y, hi.x, hi.y, glm::vec4(0, 0, 0, 128), .5f);
        const float x = hi.x - 40.f, y = hi.y - 36.f;
        const float pulse = float(.5 - .5 * std::cos(now * .0062831853));
        g_hud.DrawRing(x, y, 12.f, 9.f, 1.f, glm::vec4(45, 54, 72, 128), .75f);
        g_hud.DrawRing(x, y, 12.f, 9.f, .12f + .8f * pulse, glm::vec4(157, 211, 255, 128), 1.f);
        g_hud.Flush(g_gl.renderWidth, g_gl.renderHeight);
    }

    // Composite last, after any photo or job-end capture. Start the reveal when
    // the first complete frame is ready, even if the world took a while to load.
    void finishFrame(bool skipping, double now)
    {
        if (skipping)
        {
            covered = true;
            reveal = -1;
            drawCover(now);
            return;
        }
        if (!covered) return;
        if (reveal < 0) reveal = now;
        const float t = std::clamp(float((now - reveal) / 120.), 0.f, 1.f);
        if (t >= 1.f)
        {
            covered = false;
            return;
        }
        g_hud.Begin();
        g_hud.Fade(glm::vec4(0, 0, 0, 128.f * (1.f - t * t * (3.f - 2.f * t))));
        g_hud.Flush(g_gl.renderWidth, g_gl.renderHeight);
    }
};
} // namespace cane
