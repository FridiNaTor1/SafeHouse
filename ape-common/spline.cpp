#include "spline.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ape {
namespace {
using V3 = std::array<float, 3>;

V3 add(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 mul(V3 v, float k) { return {v[0] * k, v[1] * k, v[2] * k}; }
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(V3 v) { return std::sqrt(dot(v, v)); }
V3 norm(V3 v) {
    const float length = len(v);
    return length > 1e-6f ? mul(v, 1.0f / length) : V3{};
}

V3 sampleBezier(const BezierSegment& p, float t) {
    const float u = 1 - t;
    return add(add(mul(p[0], u * u * u), mul(p[1], 3 * u * u * t)),
               add(mul(p[2], 3 * t * t * u), mul(p[3], t * t * t)));
}

float bezierLength(const BezierSegment& p) {
    // Approximate the arc length by subdividing until the polygon and chord agree.
    const float polygon = len(sub(p[1], p[0])) + len(sub(p[2], p[1])) + len(sub(p[3], p[2]));
    const float excess = polygon - len(sub(p[3], p[0]));
    if (excess * excess <= 1.0e-5f) return polygon;
    const V3 a = mul(add(p[0], p[1]), 0.5f), b = mul(add(p[1], p[2]), 0.5f), c = mul(add(p[2], p[3]), 0.5f);
    const V3 d = mul(add(a, b), 0.5f), e = mul(add(b, c), 0.5f);
    // The two length estimates meet at the midpoint of the inner control points.
    return bezierLength({p[0], a, d, b}) + bezierLength({b, e, c, p[3]});
}

}  // namespace

Spline BuildSpline(std::span<const SplinePoint> points, bool independentHandles) {
    Spline spline;
    if (points.size() < 2) return spline;
    auto point = [&](size_t index, size_t offset) -> V3 {
        return {points[index][offset], points[index][offset + 1], points[index][offset + 2]};
    };
    std::vector<V3> incoming(points.size()), outgoing(points.size());
    for (size_t i = 0; i < points.size(); ++i) {
        const V3 origin = point(i, 0);
        incoming[i] = i > 0 ? sub(point(i - 1, 6), origin) : V3{};
        outgoing[i] = i + 1 < points.size() ? sub(point(i, 3), origin) : V3{};
        // Align the interior handles along their common tangent.
        const V3 axis = sub(outgoing[i], incoming[i]);
        if (!independentHandles && i > 0 && i + 1 < points.size() && dot(axis, axis) >= 1e-5f) {
            const V3 tangent = norm(axis);
            const V3 offset = sub(outgoing[i], mul(tangent, dot(tangent, outgoing[i])));
            incoming[i] = sub(incoming[i], offset);
            outgoing[i] = sub(outgoing[i], offset);
        }
    }
    spline.segments.reserve(points.size() - 1);
    spline.knots.reserve(points.size());
    spline.knots.push_back(0);
    for (size_t i = 0; i + 1 < points.size(); ++i) {
        const V3 start = point(i, 0), finish = point(i + 1, 0);
        const BezierSegment segment{start, add(start, outgoing[i]), add(finish, incoming[i + 1]), finish};
        spline.knots.push_back(spline.knots.back() + bezierLength(segment));
        spline.segments.push_back(segment);
    }
    const float length = spline.knots.back();
    for (size_t i = 0; i < spline.knots.size(); ++i)
        spline.knots[i] = length > 0 ? spline.knots[i] / length : float(i) / float(spline.segments.size());
    return spline;
}

V3 Spline::Sample(float parameter) const {
    if (segments.empty()) return {};
    if (!(parameter > 0)) return segments.front().front();
    if (parameter >= 1) return segments.back().back();
    const size_t index = size_t(std::upper_bound(knots.begin(), knots.end(), parameter) - knots.begin()) - 1;
    return sampleBezier(segments[index], (parameter - knots[index]) / (knots[index + 1] - knots[index]));
}

float Spline::Closest(V3 position) const {
    // Project onto eight chords per cubic segment.
    constexpr int subdivisions = 8;
    float best = std::numeric_limits<float>::max(), parameter = 0;
    for (size_t i = 0; i < segments.size(); ++i) {
        const BezierSegment& segment = segments[i];
        V3 from = segment.front();
        for (int j = 1; j <= subdivisions; ++j) {
            const V3 to = sampleBezier(segment, float(j) / subdivisions);
            const V3 edge = sub(to, from), delta = sub(position, from);
            const float lengthSquared = dot(edge, edge);
            const float fraction = lengthSquared > 0 ? std::clamp(dot(delta, edge) / lengthSquared, 0.0f, 1.0f) : 0;
            const V3 offset = sub(delta, mul(edge, fraction));
            const float distance = dot(offset, offset);
            if (distance < best) {
                best = distance;
                parameter = std::lerp(knots[i], knots[i + 1], (float(j - 1) + fraction) / subdivisions);
            }
            from = to;
        }
    }
    return parameter;
}

bool Spline::Closed() const {
    return !segments.empty() && len(sub(segments.front().front(), segments.back().back())) <= 0.01f;
}

}  // namespace ape
