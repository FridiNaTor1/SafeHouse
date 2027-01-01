#pragma once

#include <array>
#include <span>
#include <vector>

namespace ape {

using BezierSegment = std::array<std::array<float, 3>, 4>;
// Position, outgoing control and the following point's incoming control.
using SplinePoint = std::array<float, 9>;

struct Spline {
    std::vector<BezierSegment> segments;
    // One more knot than segments for a nonempty spline, spanning [0, 1].
    std::vector<float> knots;

    std::array<float, 3> Sample(float parameter) const;
    float Closest(std::array<float, 3> position) const;
    bool Closed() const;
};

Spline BuildSpline(std::span<const SplinePoint> points, bool independentHandles);

}  // namespace ape
