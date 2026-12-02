// The ProcAnim chains: the entity_procanim job (procanim.h).
#include "procanim.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace world {

// The entity_procanim job (SPU 0xa92f00, its solver at 0xb78; the PPU build of the same code is 0x20a180), set up per
// component by 0x20b628 (HACKPACK_SPU.md section 6). The chain's root is the first bone's origin under its animated
// parent; each segment's end is a point mass: per substep the root steps back along its own velocity, and from it each
// end swings, sprung towards the line of the segment before it (the first: the first bone's rest x axis under the
// animated parent, -x for NegX) with a force growing with the angle between them, its bend first cut to AngleMax,
// its velocity damped (DampingWorld) and drawn to the previous end's (DampingLocal), under gravity; its distance kept.
// Then each bone looks from its origin to its end, its z axis kept near its parent's. The animation is not used past
// the chain's parent: a tail is straight when nothing moves it.
namespace {
Vec3 v3sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 v3add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 v3mul(const Vec3& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float v3dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 v3cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float v3len(const Vec3& a) { return std::sqrt(v3dot(a, a)); }
} // namespace

namespace {
// FUN_00434758's sine / cosine (the parabola approximation, after the wrap into [-pi, pi])
void parabolaSinCos(float a, float* s, float* c) {
    const float half = a < 0 ? -3.1415927f : 3.1415927f;
    const float f = half + a;
    const float x = -(float(int64_t(f / 6.2831855f)) * 6.2831855f - f) - half;
    float xc = x + 1.5707964f;
    if (xc > 3.1415927f) xc -= 6.2831855f;
    auto par = [](float t) {
        const float y = t * 1.2732395f + t * -0.4052847f * std::fabs(t);
        return (y * std::fabs(y) - y) * 0.225f + y;
    };
    *s = par(x), *c = par(xc);
}
// the job's acos (sub_00528: Abramowitz & Stegun 4.4.46, sqrt(1 - x) times a 7th degree polynomial)
float jobAcos(float x) {
    const float ax = std::fabs(x);
    const float p = ((((((-0.0012624911f * ax + 0.0066700901f) * ax - 0.0170881256f) * ax + 0.0308918810f) * ax - 0.0501743046f) * ax +
                      0.0889789874f) * ax - 0.2145988016f) * ax + 1.5707963050f;
    const float r = std::sqrt(std::max(1 - ax, 0.0f)) * p;
    return x < 0 ? 3.1415927f - r : r;
}
// 0x209e48: the axis normalize(a x b) (fallbacks: a x y, a x x; (1, 0, 0) for a zero vector) and the angle between
float axisAngle(const Vec3& a, const Vec3& b, Vec3* axis) {
    const float la = v3len(a), lb = v3len(b);
    if (la < 1e-5f || lb < 1e-5f) {
        *axis = {1, 0, 0};
        return 0;
    }
    Vec3 c = v3cross(a, b);
    if (v3len(c) < 1e-5f) {
        c = v3cross(a, {0, 1, 0});
        if (v3len(c) < 1e-5f) c = v3cross(a, {1, 0, 0});
    }
    *axis = v3mul(c, 1 / v3len(c));
    const float d = std::clamp(v3dot(a, b) / (la * lb), -1.0f, 1.0f);
    return jobAcos(d);
}
// v turned about the unit axis by the angle (FUN_00434758's matrix, row vectors)
Vec3 turnAbout(const Vec3& v, const Vec3& ax, float angle) {
    float s, c;
    parabolaSinCos(angle, &s, &c);
    const float x = ax[0], y = ax[1], z = ax[2], kx = x * (1 - c), ky = y * (1 - c), kz = z * (1 - c);
    const float m[3][3] = {{x * kx + c, x * ky + z * s, x * kz - y * s}, {y * kx - z * s, y * ky + c, y * kz + x * s}, {z * kx + y * s, z * ky - x * s, z * kz + c}};
    return {v[0] * m[0][0] + v[1] * m[1][0] + v[2] * m[2][0], v[0] * m[0][1] + v[1] * m[1][1] + v[2] * m[2][1], v[0] * m[0][2] + v[1] * m[1][2] + v[2] * m[2][2]};
}
Vec3 column(const Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }
Vec3 origin(const Mat4& m) { return column(m, 3); }
} // namespace

Mat4 ProcAnimAxesNormalized(Mat4 m) {
    for (int c = 0; c < 3; ++c) {
        const float l = v3len(column(m, c));
        if (l > 0)
            for (int r = 0; r < 3; ++r) m.at(r, c) /= l;
    }
    return m;
}
namespace {
// the inverse of a rotation + translation (the transpose)
Vec3 intoFrame(const Mat4& m, const Vec3& p) {
    const Vec3 d = v3sub(p, origin(m));
    return {v3dot(column(m, 0), d), v3dot(column(m, 1), d), v3dot(column(m, 2), d)};
}
} // namespace

void ProcAnimMake(const ProcAnimDef& d, ProcAnimChain& c, const std::vector<Mat4>& model, const Mat4& rootLocal) {
    // (0x1e6a50, with the pose the component sees when it is made: the animation's) each bone's model transform,
    // its end in its space (the next bone's origin; a one-segment chain's tip; the last segment: the one before it
    // turned into its space), its length
    const size_t n = c.bones.size();
    c.rootLocal = rootLocal;
    c.made.clear();
    for (int b : c.bones) c.made.push_back(model[size_t(b)]);
    c.tip.assign(n, {0, 0, 0}), c.length.assign(n, 0), c.x.assign(n, {0, 0, 0}), c.v.assign(n, {0, 0, 0});
    for (size_t k = 0; k < n; ++k) {
        const Mat4& m = c.made[k];
        auto toLocal = [&](const Vec3& v) {   // (the transpose: the records assume a rotation)
            return Vec3{v3dot(column(m, 0), v), v3dot(column(m, 1), v), v3dot(column(m, 2), v)};
        };
        if (k + 1 < n) c.tip[k] = toLocal(v3sub(origin(c.made[k + 1]), origin(m)));
        else if (k == 0) c.tip[k] = d.tip;
        else c.tip[k] = toLocal(c.made[k - 1].dir(c.tip[k - 1]));
        c.length[k] = v3len(c.tip[k]);
    }
    c.cut = true;
}

void ProcAnimStep(const ProcAnimDef& d, ProcAnimChain& c, const Vec3& root, const Vec3& aim, const Vec3& vel, float dt, const Mat4& E) {
    const size_t n = c.bones.size();
    // a cut (made, or the root moved faster than CutSpeed): the ends where the chain was made, the entity's velocity
    if (c.cut)
        for (size_t k = 0; k < n; ++k) c.x[k] = E.point(c.made[k].point(c.tip[k])), c.v[k] = vel;
    const Vec3 rootV = c.cut ? vel : v3mul(v3sub(root, c.lastRoot), 1 / dt);
    const Vec3 firstDir = c.bones[0] == 0 ? v3mul(column(E, 2), -1) : v3sub(root, aim);
    const int steps = d.iterate;
    const float h = dt / float(steps);
    const float maxAngle = d.angleMax * 0.017453292f;
    const float keepWorld = 1 + std::max(-d.dampingWorld * h, -1.0f), local = std::max(-d.dampingLocal * h, -1.0f);
    for (int s = 0; s < steps; ++s) {
        // the root steps back along its velocity: the last substep ends at this frame's root
        Vec3 from = v3sub(root, v3mul(rootV, h * float(steps - s - 1)));
        Vec3 before = firstDir, beforeV = rootV;
        for (size_t k = 0; k < n; ++k) {
            Vec3 x = c.x[k];
            const Vec3 v = c.v[k];
            Vec3 seg = v3sub(x, from), axis;
            float angle = axisAngle(seg, before, &axis);
            if (angle > maxAngle) {   // the bend cut to AngleMax
                seg = turnAbout(seg, axis, angle - maxAngle);
                x = v3add(from, seg);
                angle = maxAngle;
            }
            Vec3 nv = v3add(v3mul(v, keepWorld), v3mul(v3sub(v, beforeV), local));
            nv = v3add(nv, v3mul(v3cross(axis, seg), d.spring * angle * h));
            nv = v3add(nv, v3mul(d.gravity, h));
            const Vec3 to = v3sub(v3add(x, v3mul(nv, h)), from);
            const float l = v3len(to);
            const Vec3 u = l > 0 ? v3mul(to, 1 / l) : Vec3{0, 0, 0};
            c.v[k] = nv;
            from = c.x[k] = v3add(from, v3mul(u, c.length[k]));
            before = seg, beforeV = nv;
        }
    }
    c.lastRoot = root;
    c.cut = false;
}

void ProcAnimBones(const ProcAnimDef& d, ProcAnimChain& c, const Mat4& parentModel, const Mat4& E) {
    // (0x20a9f4) x from the joint to the end (-x for NegX), z kept near the previous bone's z, the axes normalized
    const size_t n = c.bones.size();
    c.out.resize(n);
    Vec3 up = column(parentModel, 2), joint = parentModel.point(origin(c.rootLocal));
    for (size_t k = 0; k < n; ++k) {
        const Vec3 end = intoFrame(E, c.x[k]);
        Vec3 dir = v3sub(end, joint);
        if (d.negX) dir = v3mul(dir, -1);
        const Vec3 side = v3cross(up, dir), third = v3cross(dir, side);
        Mat4 m;
        for (int r = 0; r < 3; ++r) m.at(r, 0) = dir[size_t(r)], m.at(r, 1) = side[size_t(r)], m.at(r, 2) = third[size_t(r)], m.at(r, 3) = joint[size_t(r)];
        m = ProcAnimAxesNormalized(m);
        c.out[k] = m;
        up = column(m, 2), joint = end;
    }
}

} // namespace world
