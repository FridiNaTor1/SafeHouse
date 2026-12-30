#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <utility>

namespace sly3::pal {

namespace pal_angle_axis_detail {

using Vector = std::array<float, 3>;

constexpr float word(std::uint32_t bits) noexcept { return std::bit_cast<float>(bits); }

inline float dot(const Vector& a, const Vector& b) noexcept {
    return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2];
}

inline Vector cross(const Vector& a, const Vector& b) noexcept {
    return {a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0]};
}

inline float length(const Vector& value) noexcept { return std::sqrt(dot(value, value)); }

inline Vector normalized(Vector value, float norm) noexcept {
    const float inverse = 1.f / norm;
    for (float& component : value) component *= inverse;
    return value;
}

// 0x11FF60 forms a second vector by exchanging and negating two lanes.
// The least absolute component is omitted, with x, y, z tie priority.
inline Vector perpendicular(const Vector& from) noexcept {
    const float x = std::abs(from[0]), y = std::abs(from[1]), z = std::abs(from[2]);
    Vector helper;
    if (x <= y && x <= z) {
        helper = {0.f, from[2], -from[1]};
    } else if (y <= z) {
        helper = {from[2], 0.f, -from[0]};
    } else {
        helper = {from[1], -from[0], 0.f};
    }
    const auto axis = cross(from, helper);
    return normalized(axis, length(axis));
}

// EE 0x11CBF0 with the authored +Z up vector at 0x317C10.
inline std::array<Vector, 3> world_up_basis(const Vector& direction) noexcept {
    constexpr float minimum = word(0x38d1b717);
    const float norm = length(direction);
    const Vector forward = norm < minimum ? Vector{1.f, 0.f, 0.f} : normalized(direction, norm);
    const Vector side = pal_angle_axis_detail::cross({0.f, 0.f, 1.f}, forward);
    const float width = length(side);
    const Vector right = width < minimum ? perpendicular(forward) : normalized(side, width);
    return {forward, right, pal_angle_axis_detail::cross(forward, right)};
}

inline float acos_polynomial_ratio(float squared) noexcept {
    // 0x2A61D0, 0x2A62F0 and 0x2A643C evaluate the same two polynomials.
    const float p5 = word(0x3811ef08), p4 = word(0x3a4f7f04), p3 = word(0xbd241146);
    const float p2 = word(0x3e4e0aa8), p1 = word(0xbea6b090), p0 = word(0x3e2aaaab);
    const float q4 = word(0x3d9dc62e), q3 = word(0xbf303361), q2 = word(0x4001572d), q1 = word(0xc019d139);
    const float p = squared * (p0 + squared * (p1 + squared * (p2 + squared * (p3 + squared * (p4 + squared * p5)))));
    const float q = 1.f + squared * (q1 + squared * (q2 + squared * (q3 + squared * q4)));
    return p / q;
}

} // namespace pal_angle_axis_detail

// 0x2A4368 → 0x2A6120, using the game's default libm mode word 1 at
// 0x32CC50. The finite domain error path returns +0. Host floating-point
// operations preserve the source branch/operand order, with host rounding.
inline float pal_ik_acos(float cosine) noexcept {
    using namespace pal_angle_axis_detail;
    constexpr float pi_high = word(0x40490fda), half_pi_high = word(0x3fc90fda);
    constexpr float half_pi_low = word(0x33a22168), half_pi = word(0x3fc90fdb);
    const float magnitude = std::abs(cosine);
    if (magnitude == 1.f) return cosine < 0.f ? word(0x40490fdb) : 0.f;
    if (magnitude > 1.f) return 0.f;
    if (magnitude < 0.5f) {
        if (magnitude <= word(0x23000000)) return half_pi;
        const float ratio = acos_polynomial_ratio(cosine * cosine);
        return half_pi_high - (cosine - (half_pi_low - cosine * ratio));
    }
    if (cosine < 0.f) {
        const float squared = (1.f + cosine) * 0.5f;
        const float root = std::sqrt(squared);
        const float correction = acos_polynomial_ratio(squared) * root - half_pi_low;
        return pi_high - (root + correction) * 2.f;
    }
    const float squared = (1.f - cosine) * 0.5f;
    const float root = std::sqrt(squared);
    const float high_root = word(std::bit_cast<std::uint32_t>(root) & 0xfffff000);
    const float low_root = (squared - high_root * high_root) / (root + high_root);
    const float correction = acos_polynomial_ratio(squared) * root + low_root;
    return (high_root + correction) * 2.f;
}

// 0x120080 for finite scene vectors. Both lengths must reach the source
// minimum. Cross products at or below their separate cutoff use 0x11FF60
// and still evaluate the original dot/length angle.
inline std::pair<float, std::array<float, 3>> pal_angle_axis(
    const std::array<float, 3>& from, const std::array<float, 3>& to) noexcept {
    using namespace pal_angle_axis_detail;
    const float from_length = length(from), to_length = length(to);
    if (from_length < word(0x38d1b717) || to_length < word(0x38d1b717)) {
        return {0.f, {1.f, 0.f, 0.f}};
    }
    auto axis = pal_angle_axis_detail::cross(from, to);
    const float axis_length = length(axis);
    axis = axis_length > word(0x322bcc77) ? normalized(axis, axis_length) : perpendicular(from);
    return {pal_ik_acos(dot(from, to) / (from_length * to_length)), axis};
}

} // namespace sly3::pal
