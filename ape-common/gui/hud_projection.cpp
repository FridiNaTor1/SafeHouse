#include "hud_projection.h"

#include <algorithm>
#include <cmath>

#include "gui_widget.h"

namespace gui {

void HudGuiScale(float aspect, float* sx, float* sy) {
    constexpr float canvasAspect = 16.0f / 9.0f;
    *sx = std::max(1.0f, aspect / canvasAspect);
    *sy = std::max(1.0f, canvasAspect / std::max(aspect, 0.1f));
}

bool ProjectHudPoint(const std::array<float, 3>& origin, float fovY, float aspect, float* x, float* y, float* scale) {
    const float depth = -origin[2];
    if (depth < 1e-3f) return false;
    float sx, sy;
    HudGuiScale(aspect, &sx, &sy);
    const float f = 1.0f / std::tan(fovY * 3.14159265f / 360.0f);
    *x = 640.0f + f / aspect * origin[0] / depth * 640.0f * sx;
    *y = 360.0f - f * origin[1] / depth * 360.0f * sy;
    if (scale) *scale = 360.0f * sy * f / depth;
    return true;
}

bool ProjectHudAnchor(const std::array<float, 3>& origin, const std::array<float, 3>& right,
                      const std::array<float, 3>& up, float fovY, float aspect, bool flat,
                      Affine* out, float* scale) {
    float k;
    if (!ProjectHudPoint(origin, fovY, aspect, &out->tx, &out->ty, &k)) return false;
    if (scale) *scale = k;
    if (flat) {
        const float upLengthXY = std::sqrt(up[0] * up[0] + up[1] * up[1]);
        const float s = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        const float ux = upLengthXY > 1e-6f ? up[0] / upLengthXY : 0;
        const float uy = upLengthXY > 1e-6f ? up[1] / upLengthXY : 1;
        out->a = k * s * uy;
        out->b = k * s * ux;
        out->c = k * s * -ux;
        out->d = k * s * uy;
        return true;
    }

    float sx, sy;
    HudGuiScale(aspect, &sx, &sy);
    const float f = 1.0f / std::tan(fovY * 3.14159265f / 360.0f);
    // Project a small step along each axis to keep foreshortening in the text plane.
    const float step = 0.01f;
    auto screenOf = [&](const std::array<float, 3>& axis, float* x, float* y) {
        const float depth = std::max(-(origin[2] + axis[2] * step), 1e-4f);
        *x = 640.0f + f / aspect * (origin[0] + axis[0] * step) / depth * 640.0f * sx;
        *y = 360.0f - f * (origin[1] + axis[1] * step) / depth * 360.0f * sy;
    };
    float x1, y1, x2, y2;
    screenOf(right, &x1, &y1);
    screenOf(up, &x2, &y2);
    out->a = (x1 - out->tx) / step;
    out->b = (y1 - out->ty) / step;
    out->c = -(x2 - out->tx) / step;
    out->d = -(y2 - out->ty) / step;
    // Keep the frame's right axis to the right of its down axis.
    if (out->a * out->d - out->b * out->c < 0) {
        out->a = -out->a;
        out->b = -out->b;
    }
    return true;
}

} // namespace gui
