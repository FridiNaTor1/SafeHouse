#pragma once
// Bentley's Hackpack physics (our own code, written to behave like the Havok 2011.3 build the game links; no Havok
// code or headers). Small float maths: vectors, quaternions, 3x3 matrices and rigid transforms. Single precision
// throughout, like the PS3 game (VMX floats); the operation order of the hot paths follows notes/PHYSICS.md.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace bphys {

struct Vec3 {
    float x = 0, y = 0, z = 0;
    constexpr Vec3() = default;
    constexpr Vec3(float a, float b, float c) : x(a), y(b), z(c) {}
    float& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x, y += o.y, z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x, y -= o.y, z -= o.z; return *this; }
    Vec3& operator*=(float s) { x *= s, y *= s, z *= s; return *this; }
    bool operator==(const Vec3& o) const { return x == o.x && y == o.y && z == o.z; }
};
inline Vec3 operator*(float s, const Vec3& v) { return v * s; }
inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec3 mul(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float len2(const Vec3& a) { return dot(a, a); }
inline float len(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalized(const Vec3& a) {
    const float l = len(a);
    return l > 1e-30f ? a / l : Vec3{1, 0, 0};
}
inline Vec3 vmin(const Vec3& a, const Vec3& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline Vec3 vmax(const Vec3& a, const Vec3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
inline Vec3 vabs(const Vec3& a) { return {std::fabs(a.x), std::fabs(a.y), std::fabs(a.z)}; }
// any unit vector perpendicular to n (n unit)
inline Vec3 perpendicular(const Vec3& n) {
    return std::fabs(n.x) > 0.57735f ? normalized(Vec3{n.y, -n.x, 0}) : normalized(Vec3{0, n.z, -n.y});
}

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
    constexpr Quat() = default;
    constexpr Quat(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    Vec3 v() const { return {x, y, z}; }
};
inline Quat operator*(const Quat& a, const Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat conj(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat normalized(const Quat& q) {
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 0 ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{};
}
inline Vec3 rotate(const Quat& q, const Vec3& v) {
    const Vec3 u = q.v();
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
inline Vec3 rotateInv(const Quat& q, const Vec3& v) { return rotate(conj(q), v); }
inline Quat axisAngle(const Vec3& axis, float a) {
    const Vec3 n = normalized(axis);
    const float s = std::sin(a * 0.5f);
    return {n.x * s, n.y * s, n.z * s, std::cos(a * 0.5f)};
}

struct Mat3 {  // row-major
    float m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    Vec3 row(int i) const { return {m[i][0], m[i][1], m[i][2]}; }
    Vec3 col(int i) const { return {m[0][i], m[1][i], m[2][i]}; }
    Vec3 operator*(const Vec3& v) const { return {dot(row(0), v), dot(row(1), v), dot(row(2), v)}; }
    Vec3 mulT(const Vec3& v) const { return {dot(col(0), v), dot(col(1), v), dot(col(2), v)}; }
};
inline Mat3 fromQuat(const Quat& q) {
    Mat3 r;
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z, wx = q.w * q.x,
                wy = q.w * q.y, wz = q.w * q.z;
    r.m[0][0] = 1 - 2 * (yy + zz), r.m[0][1] = 2 * (xy - wz), r.m[0][2] = 2 * (xz + wy);
    r.m[1][0] = 2 * (xy + wz), r.m[1][1] = 1 - 2 * (xx + zz), r.m[1][2] = 2 * (yz - wx);
    r.m[2][0] = 2 * (xz - wy), r.m[2][1] = 2 * (yz + wx), r.m[2][2] = 1 - 2 * (xx + yy);
    return r;
}
inline Quat toQuat(const Mat3& m) {
    const float tr = m.m[0][0] + m.m[1][1] + m.m[2][2];
    Quat q;
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2;
        q = {(m.m[2][1] - m.m[1][2]) / s, (m.m[0][2] - m.m[2][0]) / s, (m.m[1][0] - m.m[0][1]) / s, 0.25f * s};
    } else if (m.m[0][0] > m.m[1][1] && m.m[0][0] > m.m[2][2]) {
        const float s = std::sqrt(1.0f + m.m[0][0] - m.m[1][1] - m.m[2][2]) * 2;
        q = {0.25f * s, (m.m[0][1] + m.m[1][0]) / s, (m.m[0][2] + m.m[2][0]) / s, (m.m[2][1] - m.m[1][2]) / s};
    } else if (m.m[1][1] > m.m[2][2]) {
        const float s = std::sqrt(1.0f + m.m[1][1] - m.m[0][0] - m.m[2][2]) * 2;
        q = {(m.m[0][1] + m.m[1][0]) / s, 0.25f * s, (m.m[1][2] + m.m[2][1]) / s, (m.m[0][2] - m.m[2][0]) / s};
    } else {
        const float s = std::sqrt(1.0f + m.m[2][2] - m.m[0][0] - m.m[1][1]) * 2;
        q = {(m.m[0][2] + m.m[2][0]) / s, (m.m[1][2] + m.m[2][1]) / s, 0.25f * s, (m.m[1][0] - m.m[0][1]) / s};
    }
    return normalized(q);
}

// a rigid transform (rotation + translation), like hkTransform without the matrix storage
struct Transform {
    Quat r;
    Vec3 t;
    Vec3 apply(const Vec3& p) const { return rotate(r, p) + t; }
    Vec3 applyInv(const Vec3& p) const { return rotateInv(r, p - t); }
    Transform operator*(const Transform& o) const { return {r * o.r, apply(o.t)}; }
    Transform inverse() const { return {conj(r), rotateInv(r, -t)}; }
};

struct Aabb {
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    void add(const Vec3& p) { lo = vmin(lo, p), hi = vmax(hi, p); }
    void add(const Aabb& b) { lo = vmin(lo, b.lo), hi = vmax(hi, b.hi); }
    void expand(float e) { lo -= Vec3{e, e, e}, hi += Vec3{e, e, e}; }
    bool overlaps(const Aabb& b) const {
        return lo.x <= b.hi.x && hi.x >= b.lo.x && lo.y <= b.hi.y && hi.y >= b.lo.y && lo.z <= b.hi.z && hi.z >= b.lo.z;
    }
    bool valid() const { return lo.x <= hi.x; }
    Vec3 centre() const { return (lo + hi) * 0.5f; }
    Vec3 half() const { return (hi - lo) * 0.5f; }
};
inline Aabb transformAabb(const Aabb& b, const Transform& xf) {
    const Mat3 m = fromQuat(xf.r);
    const Vec3 c = xf.apply(b.centre()), h = b.half();
    const Vec3 e{std::fabs(m.m[0][0]) * h.x + std::fabs(m.m[0][1]) * h.y + std::fabs(m.m[0][2]) * h.z,
                 std::fabs(m.m[1][0]) * h.x + std::fabs(m.m[1][1]) * h.y + std::fabs(m.m[1][2]) * h.z,
                 std::fabs(m.m[2][0]) * h.x + std::fabs(m.m[2][1]) * h.y + std::fabs(m.m[2][2]) * h.z};
    return {c - e, c + e};
}

// hkHalf: the top 16 bits of a float (how the motion state stores damping)
inline float halfToFloat(uint16_t h) {
    const uint32_t u = uint32_t(h) << 16;
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
inline uint16_t floatToHalf(float f) {  // truncating, as the packing in the data
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return uint16_t(u >> 16);
}

}  // namespace bphys
