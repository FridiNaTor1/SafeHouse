#pragma once

#include <array>

namespace gui {

struct Affine;

// The centered canvas grows to fit the picture. The aspect ratio is width / height.
void HudGuiScale(float aspect, float* sx, float* sy);

// The view-space camera looks down -Z. Projection produces GUI pixels with Y down.
bool ProjectHudPoint(const std::array<float, 3>& origin, float fovY, float aspect, float* x, float* y, float* scale);
bool ProjectHudAnchor(const std::array<float, 3>& origin, const std::array<float, 3>& right,
                      const std::array<float, 3>& up, float fovY, float aspect, bool flat,
                      Affine* out, float* scale = nullptr);

} // namespace gui
