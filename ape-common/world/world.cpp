// The in-game world: the level, entity definitions, entities, the camera (world.h, notes/WORLD.md).
#include "world.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>

#include "agl/agl_internal.h"
#include "../diagnostics.h"

namespace world {

struct Entity::PrefabMotion {
    std::vector<agl::ProcAnim> parts;
};

Entity::Entity() = default;
Entity::~Entity() = default;

// ---------------------------------------------------------------- maths
Mat4 FromTransform(const hp::Transform& t) {
    Mat4 m;
    m.m = t.matrix();
    return m;
}
Mat4 FromQs(const Qs& q) {
    const float x = q.r[0], y = q.r[1], z = q.r[2], w = q.r[3];
    Mat4 m;
    m.m = {(1 - 2 * (y * y + z * z)) * q.s[0], (2 * (x * y + z * w)) * q.s[0], (2 * (x * z - y * w)) * q.s[0], 0,
           (2 * (x * y - z * w)) * q.s[1], (1 - 2 * (x * x + z * z)) * q.s[1], (2 * (y * z + x * w)) * q.s[1], 0,
           (2 * (x * z + y * w)) * q.s[2], (2 * (y * z - x * w)) * q.s[2], (1 - 2 * (x * x + y * y)) * q.s[2], 0,
           q.t[0], q.t[1], q.t[2], 1};
    return m;
}
Mat4 Translate(const Vec3& p) {
    Mat4 m;
    m.at(0, 3) = p[0], m.at(1, 3) = p[1], m.at(2, 3) = p[2];
    return m;
}
Mat4 RotateY(float a) {
    Mat4 m;
    const float c = std::cos(a), s = std::sin(a);
    m.at(0, 0) = c, m.at(0, 2) = s, m.at(2, 0) = -s, m.at(2, 2) = c;
    return m;
}
namespace {
// "retarget": a pose sampled on another skeleton (src: Sly's clip played on Rioichi through SKELMAP_SlyToRioichi) on
// this one (dst). Every bone both have by name takes the clip's rotation relative to src's reference pose on top of
// dst's own reference rotation (their bind axes may differ); the bones keep dst's lengths, the root and its first
// child (the pelvis: the clip's height and sway) their clip translation scaled by the two skeletons' size there.
// (A first cut: the game's own map is a Havok hkaSkeletonMapper in the level's HKMF file, Actors/Rioichi/
// Rioichi_SlyToRioichi.hkx: simple / chain mappings with aFromB transforms; not read yet.)
std::array<float, 4> qmul(const std::array<float, 4>& a, const std::array<float, 4>& b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
std::array<float, 4> qinv(const std::array<float, 4>& q) { return {-q[0], -q[1], -q[2], q[3]}; }
void retarget(const hp::hk::Skeleton& src, const hp::hk::Skeleton& dst, std::vector<Qs>& pose) {
    static std::map<std::pair<const hp::hk::Skeleton*, const hp::hk::Skeleton*>, std::vector<int>> maps;
    std::vector<int>& m = maps[{&src, &dst}];
    if (m.size() != dst.bones.size()) {
        m.assign(dst.bones.size(), -1);
        for (size_t b = 0; b < dst.bones.size(); ++b)
            for (size_t k = 0; k < src.bones.size(); ++k)
                if (ape::HashName(src.bones[k]) == ape::HashName(dst.bones[b])) {
                    m[b] = int(k);
                    break;
                }
    }
    for (size_t b = 0; b < pose.size() && b < m.size() && b < dst.reference.size(); ++b) {
        const int k = m[b];
        if (k < 0 || size_t(k) >= src.reference.size()) continue;
        const Qs& sr = src.reference[size_t(k)];
        const Qs& dr = dst.reference[b];
        pose[b].r = qmul(dr.r, qmul(qinv(sr.r), pose[b].r));
        const int parent = b < dst.parents.size() ? dst.parents[b] : -1;
        const bool rootish = parent < 0 || (size_t(parent) < dst.parents.size() && dst.parents[size_t(parent)] < 0);
        if (rootish) {
            const float ls = std::sqrt(sr.t[0] * sr.t[0] + sr.t[1] * sr.t[1] + sr.t[2] * sr.t[2]);
            const float ld = std::sqrt(dr.t[0] * dr.t[0] + dr.t[1] * dr.t[1] + dr.t[2] * dr.t[2]);
            const float k2 = ls > 1e-3f ? ld / ls : 1.0f;
            for (int i = 0; i < 3; ++i) pose[b].t[size_t(i)] *= k2;
        } else {
            pose[b].t = dr.t;
        }
        pose[b].s = dr.s;
    }
}

// (Sly 4) a pose through the game's skeleton mapper (hkaSkeletonMapper, HK_RETARGETING_MAPPING as the HKMF files use it):
// for a simple mapping, B's local rotation = B's reference x (aFromB^-1 (A's reference^-1 A) aFromB); its translation
// B's reference + (A - A's reference) x aFromB's scale (Sly -> Rioichi: 0.524 on the root bones, 1 elsewhere); the
// unmapped bones keep B's local reference (keepUnmappedLocal). Bones are matched to the runtime skeletons by name
// (the file's Sly bones carry a "c:b:sk:" prefix).
std::string boneKey(const std::string& n) {
    const size_t c = n.rfind(':');
    return c == std::string::npos ? n : n.substr(c + 1);
}
struct MapperIndex {
    std::vector<int> srcOf;   // per dst bone: the src bone, -1 unmapped
    std::vector<Qs> aFromB;   // per dst bone
};
const MapperIndex& mapperIndex(const SkeletonMapper& sm, const hp::hk::Skeleton& src, const hp::hk::Skeleton& dst) {
    static std::map<std::tuple<const SkeletonMapper*, const hp::hk::Skeleton*, const hp::hk::Skeleton*>, MapperIndex> cache;
    MapperIndex& mi = cache[{&sm, &src, &dst}];
    if (mi.srcOf.size() == dst.bones.size()) return mi;
    mi.srcOf.assign(dst.bones.size(), -1);
    mi.aFromB.assign(dst.bones.size(), Qs{});
    std::map<uint32_t, int> srcByName, dstByName;
    for (size_t i = 0; i < src.bones.size(); ++i) srcByName[ape::HashName(boneKey(src.bones[i]))] = int(i);
    for (size_t i = 0; i < dst.bones.size(); ++i) dstByName[ape::HashName(boneKey(dst.bones[i]))] = int(i);
    for (const SkeletonMapper::Simple& m : sm.simple) {
        if (m.a < 0 || m.b < 0 || size_t(m.a) >= sm.bonesA.size() || size_t(m.b) >= sm.bonesB.size()) continue;
        const auto a = srcByName.find(ape::HashName(boneKey(sm.bonesA[size_t(m.a)])));
        const auto b = dstByName.find(ape::HashName(boneKey(sm.bonesB[size_t(m.b)])));
        if (a == srcByName.end() || b == dstByName.end()) continue;
        mi.srcOf[size_t(b->second)] = a->second;
        mi.aFromB[size_t(b->second)] = m.aFromB;
    }
    return mi;
}
void mapPose(const SkeletonMapper& sm, const hp::hk::Skeleton& src, const hp::hk::Skeleton& dst, const std::vector<Qs>& srcPose, std::vector<Qs>& pose) {
    const MapperIndex& mi = mapperIndex(sm, src, dst);
    for (size_t b = 0; b < pose.size() && b < mi.srcOf.size() && b < dst.reference.size(); ++b) {
        const Qs& dr = dst.reference[b];
        const int a = mi.srcOf[b];
        if (a < 0 || size_t(a) >= srcPose.size() || size_t(a) >= src.reference.size()) {
            pose[b] = dr;
            continue;
        }
        const Qs& sr = src.reference[size_t(a)];
        const Qs& t = mi.aFromB[b];
        const auto delta = qmul(qinv(sr.r), srcPose[size_t(a)].r);
        pose[b].r = qmul(dr.r, qmul(qinv(t.r), qmul(delta, t.r)));
        // (the clip's translation as a change from A's reference, times the mapping's scale, on B's reference: B keeps
        // its own bone lengths, the pelvis its bob, the root bones their motion at the scale: 0.524 for Sly -> Rioichi)
        const float k = t.s[0];
        for (int i = 0; i < 3; ++i) pose[b].t[size_t(i)] = dr.t[size_t(i)] + (srcPose[size_t(a)].t[size_t(i)] - sr.t[size_t(i)]) * k;
        pose[b].s = dr.s;
    }
}

// vectors (the ProcAnim setup)
Vec3 v3sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 v3add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 v3mul(const Vec3& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float v3dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float v3len(const Vec3& a) { return std::sqrt(v3dot(a, a)); }

// ---- (Sly 4) the IK component's "layer" two-joint solvers (Entity::LayerIk)
using Quat = std::array<float, 4>;
Vec3 v3cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec3 qrot(const Quat& q, const Vec3& v) {
    const Vec3 u{q[0], q[1], q[2]};
    const Vec3 t = v3mul(v3cross(u, v), 2.0f);
    return v3add(v3add(v, v3mul(t, q[3])), v3cross(u, t));
}
Quat qaxis(const Vec3& axis, float angle) {
    const float s = std::sin(angle * 0.5f);
    return {axis[0] * s, axis[1] * s, axis[2] * s, std::cos(angle * 0.5f)};
}
Quat qnorm(Quat q) {
    const float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l > 0)
        for (float& c : q) c /= l;
    return q;
}
// the shortest arc taking direction a onto b
Quat qfromto(const Vec3& a, const Vec3& b) {
    const float la = v3len(a), lb = v3len(b);
    if (la < 1e-6f || lb < 1e-6f) return {0, 0, 0, 1};
    const Vec3 c = v3cross(a, b);
    const float d = v3dot(a, b) / (la * lb);
    if (d < -0.999999f) {   // (opposite: any perpendicular axis)
        Vec3 axis = v3cross(a, std::fabs(a[0]) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
        return qaxis(v3mul(axis, 1.0f / v3len(axis)), 3.14159265f);
    }
    return qnorm({c[0] / (la * lb), c[1] / (la * lb), c[2] / (la * lb), 1.0f + d});
}
Quat qslerpId(const Quat& q, float t) {   // identity -> q by t (the solver's gains)
    if (t >= 1.0f) return q;
    Qs a, b;
    b.r = q;
    return world::Lerp(a, b, t).r;
}
// model-space transforms of a local pose (parents before children)
void modelPose(const hp::hk::Skeleton& sk, const std::vector<Qs>& local, std::vector<Qs>& model) {
    model.resize(local.size());
    for (size_t b = 0; b < local.size(); ++b) {
        const int p = b < sk.parents.size() ? sk.parents[b] : -1;
        if (p < 0 || size_t(p) >= b) {
            model[b] = local[b];
            continue;
        }
        const Qs& m = model[size_t(p)];
        const Vec3 scaled{local[b].t[0] * m.s[0], local[b].t[1] * m.s[1], local[b].t[2] * m.s[2]};
        model[b].t = v3add(m.t, qrot(m.r, scaled));
        model[b].r = qnorm(qmul(m.r, local[b].r));
        for (int i = 0; i < 3; ++i) model[b].s[size_t(i)] = m.s[size_t(i)] * local[b].s[size_t(i)];
    }
}
// FUN_0034d1a8's "layer" branch with the Havok two-joint solve it calls (FUN_00a3fda0, hkaTwoJointsIkSolver::solve:
// the setup's gains = the solver's weight, the end target = the reference's effector place and rotation, the end
// rotation enforced): the final pose's first joint takes the reference's model rotation (the knee's swing as the
// reference's), the knee turns about its hinge axis to the angle the cosine law gives for the target's distance, the
// hip turns the effector onto the target, the end bone takes the target's rotation.
void solveLayerIk(const hp::hk::Skeleton& sk, std::vector<Qs>& pose, const std::vector<Qs>& refModel,
                  const world::Entity::LayerIk& ik) {
    const int n = int(pose.size());
    if (ik.first < 0 || ik.second < 0 || ik.end < 0 || ik.first >= n || ik.second >= n || ik.end >= n ||
        int(refModel.size()) != n || sk.parents[size_t(ik.second)] != ik.first || sk.parents[size_t(ik.end)] != ik.second)
        return;
    const int eff = ik.effector >= 0 && ik.effector < n ? ik.effector : ik.end;
    const float w = std::clamp(ik.weight, 0.0f, 1.0f);
    std::vector<Qs> model;
    modelPose(sk, pose, model);
    const int parent = sk.parents[size_t(ik.first)];
    const Quat parentR = parent >= 0 ? model[size_t(parent)].r : Quat{0, 0, 0, 1};
    Qs first = model[size_t(ik.first)], second = model[size_t(ik.second)], end = model[size_t(ik.end)];
    // (the first joint's model rotation from the reference; the chain below it follows)
    first.r = refModel[size_t(ik.first)].r;
    {
        Qs l = pose[size_t(ik.second)];
        second.t = v3add(first.t, qrot(first.r, {l.t[0] * first.s[0], l.t[1] * first.s[1], l.t[2] * first.s[2]}));
        second.r = qnorm(qmul(first.r, l.r));
        l = pose[size_t(ik.end)];
        end.t = v3add(second.t, qrot(second.r, {l.t[0] * second.s[0], l.t[1] * second.s[1], l.t[2] * second.s[2]}));
        end.r = qnorm(qmul(second.r, l.r));
    }
    const Vec3 target = refModel[size_t(eff)].t;
    const Quat targetR = refModel[size_t(eff)].r;
    // the knee: the angle between the bones from the cosine law, about the hinge axis (in model space)
    Vec3 h = qrot(second.r, ik.hinge);
    const float hl = v3len(h);
    if (hl < 1e-6f) return;
    h = v3mul(h, 1.0f / hl);
    const Vec3 u = v3sub(first.t, second.t), v = v3sub(end.t, second.t);
    const float a = v3len(u), b = v3len(v);
    if (a < 1e-5f || b < 1e-5f) return;
    const float c = std::clamp(v3len(v3sub(target, first.t)), std::fabs(a - b) + 1e-4f, a + b - 1e-4f);
    const float cosIn = std::clamp((a * a + b * b - c * c) / (2 * a * b), -1.0f, 1.0f);
    const float desired = std::acos(cosIn);   // (the interior angle at the knee, 0..pi)
    const Vec3 up = v3sub(u, v3mul(h, v3dot(u, h))), vp = v3sub(v, v3mul(h, v3dot(v, h)));
    // (the knee's angle from the thigh's line back to the shin, signed about h: Sly's walk measures +1.4 .. +3.0 rad
    // about HingeAxis (0 0 1), so the knee keeps the side the pose bends to and takes the hinge's positive sense
    // when the chain is straight)
    const float current = std::atan2(v3dot(h, v3cross(up, vp)), v3dot(up, vp));   // (-pi..pi, signed about h)
    const float side = std::fabs(std::sin(current)) > 1e-3f ? (current < 0 ? -1.0f : 1.0f) : ik.hingeSense;
    const float goal = side * desired;
    const Quat knee = qslerpId(qaxis(h, goal - current), w);
    second.r = qnorm(qmul(knee, second.r));
    end.t = v3add(second.t, qrot(knee, v));
    end.r = qnorm(qmul(knee, end.r));
    // the hip: the effector onto the target
    const Quat hip = qslerpId(qfromto(v3sub(end.t, first.t), v3sub(target, first.t)), w);
    first.r = qnorm(qmul(hip, first.r));
    second.t = v3add(first.t, qrot(hip, v3sub(second.t, first.t)));
    second.r = qnorm(qmul(hip, second.r));
    end.t = v3add(first.t, qrot(hip, v3sub(end.t, first.t)));
    end.r = qnorm(qmul(hip, end.r));
    // the end bone: the target's rotation
    {
        Qs from, to;
        from.r = end.r, to.r = targetR;
        end.r = world::Lerp(from, to, w).r;
    }
    pose[size_t(ik.first)].r = qnorm(qmul(qinv(parentR), first.r));
    pose[size_t(ik.second)].r = qnorm(qmul(qinv(first.r), second.r));
    pose[size_t(ik.end)].r = qnorm(qmul(qinv(second.r), end.r));
}
} // namespace

namespace {
Vec3 col(const Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }
Vec3 mul(const Vec3& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 norm(const Vec3& a) {
    const float l = std::sqrt(dot(a, a));
    return l > 0 ? mul(a, 1 / l) : Vec3{0, 0, 0};
}
// rotation part as a quaternion (for the camera's ease)
std::array<float, 4> quatOf(const Mat4& m) {
    const float t = m.at(0, 0) + m.at(1, 1) + m.at(2, 2);
    std::array<float, 4> q;
    if (t > 0) {
        const float s = std::sqrt(t + 1) * 2;
        q = {(m.at(2, 1) - m.at(1, 2)) / s, (m.at(0, 2) - m.at(2, 0)) / s, (m.at(1, 0) - m.at(0, 1)) / s, s / 4};
    } else if (m.at(0, 0) > m.at(1, 1) && m.at(0, 0) > m.at(2, 2)) {
        const float s = std::sqrt(1 + m.at(0, 0) - m.at(1, 1) - m.at(2, 2)) * 2;
        q = {s / 4, (m.at(0, 1) + m.at(1, 0)) / s, (m.at(0, 2) + m.at(2, 0)) / s, (m.at(2, 1) - m.at(1, 2)) / s};
    } else if (m.at(1, 1) > m.at(2, 2)) {
        const float s = std::sqrt(1 + m.at(1, 1) - m.at(0, 0) - m.at(2, 2)) * 2;
        q = {(m.at(0, 1) + m.at(1, 0)) / s, s / 4, (m.at(1, 2) + m.at(2, 1)) / s, (m.at(0, 2) - m.at(2, 0)) / s};
    } else {
        const float s = std::sqrt(1 + m.at(2, 2) - m.at(0, 0) - m.at(1, 1)) * 2;
        q = {(m.at(0, 2) + m.at(2, 0)) / s, (m.at(1, 2) + m.at(2, 1)) / s, s / 4, (m.at(1, 0) - m.at(0, 1)) / s};
    }
    return q;
}
Mat4 blendCamera(const Mat4& a, const Mat4& b, float k) {
    Qs qa, qb;
    qa.r = quatOf(a), qb.r = quatOf(b);
    qa.t = col(a, 3), qb.t = col(b, 3);
    return FromQs(Lerp(qa, qb, k));
}
float smooth(float k) { return k * k * (3 - 2 * k); }
std::string attr(const ape::XmbNode& n, const char* a) {
    // "h_XXXXXXXX": an attribute whose name is not known, by its hash
    const char* s = std::strncmp(a, "h_", 2) == 0 && std::strlen(a) == 10 ? n.GetString(uint32_t(std::strtoul(a + 2, nullptr, 16))) : n.GetString(a);
    return s ? s : "";
}

// agl::SetBones (hp-render2: an instance's skinning palette) when the render layer has it: found by argument-dependent
// lookup on agl::Level at instantiation, so this compiles before and after it lands (until then: the bind pose)
template <class L>
auto setBonesImpl(L& level, int instance, const float* rows, int count, int) -> decltype(SetBones(level, instance, rows, count), bool()) {
    return SetBones(level, instance, rows, count);
}
template <class L>
bool setBonesImpl(L&, int, const float*, int, long) {
    return false;
}
} // namespace

// ---------------------------------------------------------------- the level's settings
// Levels.xmb <Level Name>'s blocks (the LevelData.Level.* callbacks: 0x3b8840 Bloom, 0x3b8f60 Shadow, Camera ...)
// -> agl::LevelSettings (RENDER.md "Post", "Shadows")
agl::LevelSettings ReadLevelSettings(const ape::XmblDocument& doc, const ape::XmblDocument& params,
                                     const std::string& name, bool shadowMap) {
    agl::LevelSettings out;
    const uint32_t want = ape::HashName(name);
    auto f = [](const ape::XmbNode& n, const char* a, float d) {
        float v = d;
        n.GetFloat(ape::HashName(a), &v, d);
        return v;
    };
    auto colour = [](const ape::XmbNode& n, const char* a, float* rgb) {
        uint8_t c[4];
        const uint8_t d[4] = {uint8_t(rgb[0] * 255), uint8_t(rgb[1] * 255), uint8_t(rgb[2] * 255), 0};
        if (n.GetColour(ape::HashName(a), c, d) == 0)
            for (int k = 0; k < 3; ++k) rgb[k] = float(c[k]) / 255.0f;
    };
    // LevelParams' h_b6bfa0be enables the additive mask.
    for (uint32_t r = 0; r < params.RootCount(); ++r) {
        bool on = false;
        params.Root(r).GetBool(0xb6bfa0beu, &on, false);
        out.additiveMask = out.additiveMask || on;
    }
    out.shadow.map = shadowMap;
    for (uint32_t r = 0; r < doc.RootCount(); ++r)
        for (ape::XmbNode lv = doc.Root(r).FirstChild(); lv; lv = lv.NextSibling()) {
            const char* name = lv.GetString("Name");
            if (!name || ape::HashName(name) != want) continue;
            for (ape::XmbNode e = lv.FirstChild(); e; e = e.NextSibling()) {
                const uint32_t t = e.NameHash();
                const bool on = f(e, "Enable", 0) != 0;
                if (t == ape::HashName("Bloom")) {
                    out.bloom.enable = on, out.bloom.intensity = f(e, "intensity", 1);
                    colour(e, "threshold", out.bloom.threshold);
                } else if (t == ape::HashName("Dof")) {
                    out.dof.enable = on, out.dof.passes = int(f(e, "numberOfPasses", 4)), out.dof.start = f(e, "startingDistance", 30);
                    out.dof.range = f(e, "range", out.dof.range), out.dof.intensity = f(e, "intensity", out.dof.intensity);
                } else if (t == ape::HashName("Desaturation")) {
                    out.desaturation.enable = on, out.desaturation.intensity = f(e, "intensity", 0);
                    colour(e, "tint", out.desaturation.tint);
                } else if (t == ape::HashName("RadialBlur")) {
                    out.radialBlur.enable = on, out.radialBlur.times = int(f(e, "Times", 3));
                    out.radialBlur.alphaStart = f(e, "alphaStart", 0.9f), out.radialBlur.uvIncrement = f(e, "UVIncrement", 0.01f);
                } else if (t == ape::HashName("Blur")) {
                    out.blur.enable = on, out.blur.passes = int(f(e, "numberOfPasses", 4)), out.blur.intensity = f(e, "intensity", 1);
                } else if (t == ape::HashName("WarpScreen")) {
                    auto& w = out.warp;
                    w.enable = on, w.gridX = int(f(e, "gridDimX", 8)), w.gridY = int(f(e, "gridDimY", 8));
                    w.ampX = f(e, "amplitudeX", 0.03f), w.ampY = f(e, "amplitudeY", 0.03f), w.freqX = f(e, "frequencyX", 0.8f), w.freqY = f(e, "frequencyY", 0.8f);
                    colour(e, "tint", w.tint);
                } else if (t == ape::HashName("Shadow")) {
                    auto& sh = out.shadow;
                    // (the volume settings are kept for reference: the original draws no StencilShadow; RENDER.md "Shadows")
                    sh.enable = true, sh.farZCull = f(e, "farZCull", 10), sh.angleDeviation = f(e, "angle_deviation", 0);
                    const char* a = e.GetString("algorithm");
                    sh.algorithm = a && ape::HashName(a) == ape::HashName("ZPass") ? 0 : 1;
                    float v[3] = {0, -1, 0};
                    const float d[3] = {0, -1, 0};
                    e.GetVec3(ape::HashName("vector"), v, d);
                    for (int k = 0; k < 3; ++k) sh.vector[k] = v[k];
                } else if (t == ape::HashName("Camera")) {
                    out.hasCamera = true, out.fov = f(e, "fov", 55), out.nearZ = f(e, "nearz", 1), out.farZ = f(e, "farz", 1000);
                    colour(e, "color", out.clear);   // the frame's clear colour (RENDER.md "Scene layers": the RSX clears to it)
                } else if (t == ape::HashName("Texture")) {
                    out.textureGamma = f(e, "Gamma", 2.0f);
                }
            }
        }
    return out;
}

// FUN_002f0058 / FUN_002f27d0: the effect manager retains pairs of edge samples
// after the action and its director have ended.
struct World::Trail {
    struct Sample {
        std::array<Vec3, 2> point{};
        std::array<float, 2> alpha{};
    };
    struct Edge {
        int bone = -1, part = -1;
        Mat4 locator;
        Qs previous;
        Vec3 offset{}, pivot{}, hint{};
        float distance = 0;
    };

    std::array<Edge, 2> edges;
    int entity = -1, subdivisions = 1;
    std::vector<Sample> samples;
    size_t next = 0, count = 0, detachedSteps = 0;
    std::array<uint8_t, 4> colour{};
    std::string texture;
    Mat4 anchor;
    float interval = 0, carry = 0, remaining = 0;
    float distanceToAlpha = 0, maxStepChange = 0, fade = 0, uvScale = 1;
    bool objectSpace = false, keepHidden = false, detachAtEnd = false, additive = false;

    const Sample& recent(size_t offset) const {
        return samples[(next + samples.size() - 1 - offset) % samples.size()];
    }
    void append(const Sample& sample) {
        samples[next] = sample;
        next = (next + 1) % samples.size();
        count = std::min(count + 1, samples.size() - 1);
    }
    void detach() {
        if (objectSpace)
            for (size_t i = 0; i < count; ++i) {
                Sample& sample = samples[(next + samples.size() - 1 - i) % samples.size()];
                for (Vec3& point : sample.point) point = anchor.point(point);
            }
        objectSpace = false;
        entity = -1;
        remaining = float(samples.size()) * interval;
    }
};

// ---------------------------------------------------------------- the world
World::World(ape::Rng& random) : m_random(random) {}
World::~World() = default;

const hp::Level& World::Scene() const {
    static const hp::Level empty;
    return m_level ? m_level->draw.level : empty;
}

void World::Unload() {
    onEntityRemoved = nullptr;
    beforeUnload();
    for (auto& e : m_entities) {
        stopLifetime(*e);
        StopEntitySounds(*e);
    }
    m_entities.clear();
    m_trails.clear();
    m_defs.clear();
    m_animSets.clear();
    m_instanceByHash.clear();
    m_spawnCount.clear();
    m_freeInstances.clear();
    m_freeEmitters.clear();
    m_emitterTemplates.clear();
    m_freeLights.clear();
    m_placedTemplates.clear();
    m_cloneTemplate.clear();
    m_geomDefs.clear();
    m_templates.clear();
    m_anims.Clear();
    m_level.reset();
    m_camera = CameraRig{};
    m_name.clear();
}

bool World::LoadHudSource(const LevelLoader& loadLevel) {
    Unload();
    agl::LoadOptions options;
    options.entityOwned = true;
    const auto rng = m_random;
    m_level = loadLevel(options, nullptr);
    m_random = rng;
    if (!m_level) return false;
    m_anims.Index(m_level->cooked);
    for (size_t i = 0; i < m_level->instances.size(); ++i) {
        auto& instance = m_level->instances[i];
        instance.visible = false;
        m_instanceByHash.emplace(instance.nameHash, int(i));
    }
    return true;
}

bool World::Load(const LevelInput& level, std::string* error) {
    Unload();
    agl::LoadOptions o;
    o.entityOwned = true;   // every instance, the entity-owned ones hidden below until an entity takes them
    m_level = level.load(o, error);
    if (!m_level) return false;
    m_name = level.name;
    ape::TraceCall("World_Load", "%s", m_name.c_str());
    for (size_t i = 0; i < m_level->instances.size(); ++i) {
        agl::InstanceState& in = m_level->instances[i];
        m_instanceByHash.emplace(in.nameHash, int(i));
        // entity-owned (0x400) without 0x01 (placed): a prefab's template at its origin, hidden until an entity takes
        // it; 0x401 / 0x411 are the level's own named instances the game shows and hides (cabinets, prizes, packages)
        if ((in.flags & 0x400) && !(in.flags & 0x01)) in.visible = false;
    }
    // (a 0x401 / 0x411 instance under a parked template (an ancestor 0x400 without 0x01) is a part of that template, at
    // its parked place: Alter Ego's pickup templates STATIC_AlterEgoBomb / Health / MegaBit (0x410) parked at z 10 / 19
    // in front of the camera have their spinning parts 0x411, drawn huge near the start (an "oversized orange sprite"))
    {
        const hp::Level& S = Scene();
        int hidden = 0;
        for (agl::InstanceState& in : m_level->instances) {
            if (!in.visible || !(in.flags & 0x01) || in.sceneIndex < 0 || size_t(in.sceneIndex) >= S.instances.size()) continue;
            for (int p = S.instances[size_t(in.sceneIndex)].parent, guard = 0; p >= 0 && guard < 64; p = S.instances[size_t(p)].parent, ++guard) {
                const uint32_t f = S.instances[size_t(p)].flags;
                if ((f & 0x400) && !(f & 0x01)) {
                    in.visible = false, ++hidden;
                    if (std::getenv("BENTLEY_WORLD_TEMPLATE_DEBUG")) ape::Log("world: hidden %s under %s", in.name.c_str(), S.instances[size_t(p)].name.c_str());
                    break;
                }
            }
        }
        if (hidden) ape::Log("world: %s: %d parts of parked templates hidden", m_name.c_str(), hidden);
    }
    m_anims.Index(m_level->cooked);
    if (level.settings) {
        const agl::LevelSettings ls = level.settings();
        ape::Log("world: %s: additive mask %d, post bloom %d (intensity %.2f threshold %.3f %.3f %.3f) dof %d (%.1f %.1f %.2f) desat %d (%.2f) blur %d radial %d warp %d",
                 m_name.c_str(), int(ls.additiveMask), int(ls.bloom.enable), ls.bloom.intensity, ls.bloom.threshold[0], ls.bloom.threshold[1], ls.bloom.threshold[2],
                 int(ls.dof.enable), ls.dof.start, ls.dof.range, ls.dof.intensity, int(ls.desaturation.enable), ls.desaturation.intensity,
                 int(ls.blur.enable), int(ls.radialBlur.enable), int(ls.warp.enable));
        agl::SetLevelSettings(*m_level, ls);
        if (ls.hasCamera) m_camera.fov = m_camera.animFov = ls.fov, m_camera.nearZ = ls.nearZ, m_camera.farZ = ls.farZ;
    }
    // a level with STATIC_EnvProps (the street, the arcade, ...): the level start (FUN_003ba858) then overrides the
    // Levels.xmb camera with fov 55, near 0.2, far 5000 (RPCS3: SetNear / SetFar at 0x3bb5f0 / 0x3bb600 after the
    // XMB's 1 / 180). Its projection maps depth to clip z 0..w, which the RSX clips at -w..w like GL: the same clip
    // space as a GL projection with near 0.1 (z = 1.00004 d - 0.2 both). The sky domes (~1500 m) and the far
    // skyline (the Eiffel tower ~200 m from the title camera) are inside it.
    if (m_level->env.found) m_camera.nearZ = 0.1f, m_camera.farZ = 5000.0f;

    // the definitions: Entities.xmb (<components> by name, <Defs>), AnimClip.xmb (<AnimSet>)
    static const uint32_t kDefs = ape::HashName("Defs"), kComponents = ape::HashName("components"), kAnim = ape::HashName("Anim"),
                          kComponent = ape::HashName("component"), kAnimClipData = ape::HashName("AnimClipData"),
                          kSimple = ape::HashName("AnimClipSimple"), kRandom = ape::HashName("AnimClipRandom");
    std::map<uint32_t, std::string> animComponents;   // component name -> its AnimSet
    std::map<uint32_t, ProcAnimDef> procComponents;   // component name -> its ProcAnim chain
    std::map<uint32_t, std::vector<EyeDef>> eyeComponents;   // component name -> its ProcEyes eyes
    std::map<uint32_t, HudMarkerDef> hudMarkerComponents;
    std::map<uint32_t, ape::XmbNode> physicsComponents;
    static const uint32_t kPhysics = ape::HashName("Physics");
    for (const ape::XmblDocument* doc : level.entityDocs) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        for (ape::XmbNode c = ents ? ents.FirstChild(kComponents) : ape::XmbNode(); c; c = c.NextSibling(kComponents))
        {
            for (ape::XmbNode a = c.FirstChild(kAnim); a; a = a.NextSibling(kAnim))
                animComponents[ape::HashName(attr(a, "Name"))] = attr(a, "SET");
            for (ape::XmbNode a = c.FirstChild(kPhysics); a; a = a.NextSibling(kPhysics))
                physicsComponents[ape::HashName(attr(a, "Name"))] = a;
            // Sly 4 FUN_002ba548 reads the two OffscreenMarker HUDs, colours and distance limit.
            static const uint32_t kMarker = ape::HashName("OffscreenMarker");
            for (ape::XmbNode a = c.FirstChild(kMarker); a; a = a.NextSibling(kMarker)) {
                const char* hud = a.GetString(0x457d8076u);
                const char* offscreenHud = a.GetString(0x4ea1c7e6u);
                if ((!hud || !*hud) && (!offscreenHud || !*offscreenHud)) continue;
                HudMarkerDef marker;
                marker.name = ape::HashName(attr(a, "Name"));
                if (hud) marker.hud = hud;
                if (offscreenHud) marker.offscreenHud = offscreenHud;
                a.GetFloat(0x4852d5afu, &marker.range, -1);
                const uint8_t white[]{255, 255, 255, 255};
                a.GetColour(0x7087cb18u, marker.colour.data(), white);
                a.GetColour(0x83d09da8u, marker.offscreenColour.data(), white);
                a.GetBool(ape::HashName("StartEnabled"), &marker.startEnabled, true);
                hudMarkerComponents[marker.name] = std::move(marker);
            }
            static const uint32_t kProcEyes = ape::HashName("ProcEyes"), kEye = ape::HashName("Eye");
            for (ape::XmbNode a = c.FirstChild(kProcEyes); a; a = a.NextSibling(kProcEyes)) {
                std::vector<EyeDef> eyes;
                bool sync = false;
                a.GetBool(0x2a9b2cb7u, &sync, false);
                for (ape::XmbNode e = a.FirstChild(kEye); e; e = e.NextSibling(kEye)) {
                    EyeDef d;
                    d.name = ape::HashName(attr(e, "Name"));
                    d.syncFirst = sync;
                    e.GetBool(ape::HashName("EnableBlink"), &d.blink, false);
                    if (d.blink) {
                        e.GetFloat(0xd9df2696u, &d.rateMin, 0), e.GetFloat(0xd9df25a8u, &d.rateMax, 0);
                        e.GetFloat(0xd211f8d0u, &d.duration, 0);
                    }
                    d.material = attr(e, "material"), d.bone = attr(e, "bone"), d.control = attr(e, "ControlBone");
                    d.lid = attr(e, "EyelidBone"), d.lidControl = attr(e, "EyelidControlBone");
                    e.GetFloat(0xc4e89aa8u, &d.pivots[0], 0.5f), e.GetFloat(0xc4e89aa9u, &d.pivots[1], 0.5f);
                    e.GetFloat(0x1b750329u, &d.pivots[2], 0.5f), e.GetFloat(0x1b75032au, &d.pivots[3], 0.5f);
                    if (!d.material.empty() && !d.bone.empty()) eyes.push_back(std::move(d));
                }
                if (!eyes.empty()) eyeComponents[ape::HashName(attr(a, "Name"))] = std::move(eyes);
            }
            static const uint32_t kProc = ape::HashName("ProcAnim"), kSegment = ape::HashName("segment");
            for (ape::XmbNode a = c.FirstChild(kProc); a; a = a.NextSibling(kProc)) {
                ProcAnimDef pd;   // (0x209678: the defaults are the constructor's)
                pd.name = attr(a, "Name");
                float v[3];
                const float tip[3] = {0, 0, 0}, grav[3] = {0, -9.81f, 0};
                a.GetVec3(0x34bf0b12u, v, tip), pd.tip = {v[0], v[1], v[2]};
                a.GetVec3(ape::HashName("gravity"), v, grav), pd.gravity = {v[0], v[1], v[2]};
                a.GetFloat(ape::HashName("Spring"), &pd.spring, 0.05f);
                a.GetFloat(ape::HashName("DampingWorld"), &pd.dampingWorld, 0.1f);
                a.GetFloat(ape::HashName("DampingLocal"), &pd.dampingLocal, 0.1f);
                a.GetFloat(ape::HashName("AngleMax"), &pd.angleMax, 30);
                float it = 2;
                a.GetFloat(ape::HashName("iterate"), &it, 2), pd.iterate = int(it) & 0xff;
                a.GetBool(ape::HashName("NegX"), &pd.negX, false);
                a.GetBool(0x724f4ddau, &pd.children, false);
                for (ape::XmbNode sg = a.FirstChild(kSegment); sg; sg = sg.NextSibling(kSegment)) pd.segments.push_back(attr(sg, "boneName"));
                if (!pd.segments.empty()) procComponents[ape::HashName(pd.name)] = std::move(pd);
            }
        }
    }
    for (const ape::XmblDocument* doc : level.entityDocs) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        for (ape::XmbNode defs = ents ? ents.FirstChild(kDefs) : ape::XmbNode(); defs; defs = defs.NextSibling(kDefs))
            for (ape::XmbNode d = defs.FirstChild(); d; d = d.NextSibling()) {
                EntityDef def;
                def.name = attr(d, "Name");
                if (def.name.empty()) continue;
                char cls[16];
                const char* known[] = {"Character", "EntitySimple", "Trigger", "TriggerCamera", "TriggerDeath", "TriggerCrawl",
                                       "TriggerJob", "TriggerWeather", "Prop", "Vehicle", "Pickup"};
                def.cls.clear();
                for (const char* k : known)
                    if (d.NameHash() == ape::HashName(k)) def.cls = k;
                if (def.cls.empty()) std::snprintf(cls, sizeof cls, "h_%08x", d.NameHash()), def.cls = cls;
                def.objDefName = attr(d, "objDefName");
                def.objInstName = attr(d, "objInstName");
                def.skeleton = attr(d, "h_46f408db");
                def.animPrefix = attr(d, "animPrefix");
                def.lifetime = attr(d, "ScriptLifetime");
                d.GetBool(0x86fcd30du, &def.triggerOnce, false);
                def.node = d;
                for (ape::XmbNode c = d.FirstChild(kComponents); c; c = c.NextSibling(kComponents))
                    for (ape::XmbNode k = c.FirstChild(kComponent); k; k = k.NextSibling(kComponent))
                    {
                        const uint32_t component = ape::HashName(attr(k, "Name"));
                        if (auto it = animComponents.find(component); it != animComponents.end()) def.animSet = it->second;
                        if (auto it = procComponents.find(component); it != procComponents.end()) def.procAnims.push_back(it->second);
                        if (auto it = eyeComponents.find(component); it != eyeComponents.end()) def.eyes = it->second;
                        if (auto it = hudMarkerComponents.find(component); it != hudMarkerComponents.end()) def.hudMarkers.push_back(it->second);
                        if (auto it = physicsComponents.find(component); it != physicsComponents.end()) {
                            // The character's target point uses the proxy offset and 1.25 times its vertical size.
                            const float zero[3]{};
                            float size[3];
                            if (it->second.GetVec3(ape::HashName("Size"), size, zero) == 0) {
                                it->second.GetVec3(ape::HashName("Offset"), def.characterTargetOffset.data(), zero);
                                def.characterTargetOffset[1] += 1.25f * size[1];
                            }
                        }
                    }
                const Vec3 proxyTarget = def.characterTargetOffset;
                d.GetVec3(ape::HashName("TargetingOffset"), def.characterTargetOffset.data(), proxyTarget.data());
                m_defs.emplace(ape::HashName(def.name), std::move(def));
            }
    }
    for (const ape::XmblDocument* doc : level.animDocs) {
        for (uint32_t r = 0; r < doc->RootCount(); ++r) {
            const ape::XmbNode root = doc->Root(r);
            if (!root || root.NameHash() != ape::HashName("AnimSet")) continue;
            AnimSet set;
            set.name = attr(root, "Name");
            set.inherit = attr(root, "inherit");
            if (const char* m = root.GetString(0xa80f1e14u)) set.skelMap = m;
            for (ape::XmbNode data = root.FirstChild(kAnimClipData); data; data = data.NextSibling(kAnimClipData))
                for (ape::XmbNode c = data.FirstChild(); c; c = c.NextSibling()) {
                    if (c.NameHash() != kSimple && c.NameHash() != kRandom) continue;
                    AnimSetClip clip;
                    clip.name = attr(c, "Name");
                    clip.random = c.NameHash() == kRandom;
                    c.GetFloat(ape::HashName("BlendIn"), &clip.blendIn, 0);
                    c.GetFloat(ape::HashName("speed"), &clip.speed, 1);
                    c.GetBool(ape::HashName("Loop"), &clip.loop, false);
                    static const uint32_t kEvent = ape::HashName("AnimEvent"), kAnimChoice = ape::HashName("Anim"),
                                          kRandomChoice = ape::HashName("AnimRandom");
                    auto events = [&](ape::XmbNode parent, const std::string& anim) {
                        for (ape::XmbNode ev = parent.FirstChild(kEvent); ev; ev = ev.NextSibling(kEvent)) {
                            AnimSetClip::Event e;
                            using Timing = AnimSetClip::Event::Timing;
                            // FUN_004b39c0 reads the timing attributes in this order.
                            ev.GetFloat(kEvent, &e.at, 0);
                            float at;
                            if (ev.GetFloat(ape::HashName("percentage"), &at, 0) == 0) {
                                e.timing = Timing::Percentage;
                                e.at = at >= 0 && at <= 100 ? at : 100;
                            }
                            if (ev.GetFloat(0x27819325u, &at, 0) == 0) {
                                e.timing = Timing::ElapsedTime;
                                e.at = at;
                            }
                            bool onExit;
                            ev.GetBool(ape::HashName("OnExit"), &onExit, false);
                            if (onExit) e.timing = Timing::Exit;
                            const std::string eventAnim = attr(ev, "AnimName");
                            e.animHash = ape::HashName(eventAnim.empty() ? anim : eventAnim);
                            e.node = ev;
                            clip.events.push_back(e);
                        }
                    };
                    events(c, std::string());
                    for (ape::XmbNode a = c.FirstChild(); a; a = a.NextSibling()) {
                        if (a.NameHash() != kAnimChoice && a.NameHash() != kRandomChoice) continue;
                        const std::string an = attr(a, "AnimName");
                        if (an.empty()) continue;
                        events(a, an);
                        int32_t w = 1;
                        a.GetInt(ape::HashName("weight"), &w, 1);
                        clip.anims.push_back({an, w});
                    }
                    set.clips.emplace(ape::HashName(clip.name), std::move(clip));
                }
            m_animSets.emplace(ape::HashName(set.name), std::move(set));
        }
    }
    if (animSetInheritance)
        for (auto& [h, set] : m_animSets)
            if (!set.inherit.empty())
                if (auto it = m_animSets.find(ape::HashName(set.inherit)); it != m_animSets.end() && &it->second != &set) set.parent = &it->second;
    ape::Log("world: %s: %zu instances, %zu entity defs, %zu anim sets, %zu animations", m_name.c_str(), m_level->instances.size(), m_defs.size(),
             m_animSets.size(), m_anims.Count());
    return true;
}

const hp::Instance* World::Instance(const std::string& name) const {
    const hp::Level& S = Scene();
    const auto it = S.instanceByName.find(ape::HashName(name));
    return it == S.instanceByName.end() ? nullptr : &S.instances[size_t(it->second)];
}
Mat4 World::InstanceWorld(const hp::Instance& in) const { return FromTransform(Scene().world(in)); }
bool World::PointWorld(const std::string& name, Mat4* out) const {
    const hp::Instance* in = Instance(name);
    if (!in) return false;
    *out = InstanceWorld(*in);
    return true;
}

const EntityDef* World::Def(const std::string& name) const {
    const auto it = m_defs.find(ape::HashName(name));
    return it == m_defs.end() ? nullptr : &it->second;
}
const AnimSetClip* AnimSet::Find(uint32_t clip, bool* inherited) const {
    int depth = 0;
    for (const AnimSet* s = this; s && depth < 8; s = s->parent, ++depth)
        if (auto it = s->clips.find(clip); it != s->clips.end()) {
            if (inherited) *inherited = depth > 0;
            return &it->second;
        }
    return nullptr;
}

const AnimSet* World::FindAnimSet(const std::string& name) const {
    const auto it = m_animSets.find(ape::HashName(name));
    return it == m_animSets.end() ? nullptr : &it->second;
}

// ---------------------------------------------------------------- entities
// A prefab's light (LINS under the prefab's root): the original gives every placed prefab its own light at the prefab's
// transform (RPCS3's arcade: the seven hanging lamps over the prize counter, the cabinets' screen lights, the street's
// lamp posts, each where its prefab stands; measured in the RSX capture's point-light constants, hp-render4). The
// level's own copy sits at the template's place (near the origin) and lit nothing there in the original: it is off.
// a prefab light's copy for an entity (*source: the light copied); a removed entity's copy of the same light is reused
// (every spawned prefab with a light added one for good before, and the frame's light selection walks them all)
int World::cloneLight(uint32_t nameHash, const Mat4& world, int* source) {
    agl::Level& L = *m_level;
    for (size_t k = 0; k < L.lights.size(); ++k) {
        if (L.lights[k].nameHash != nameHash) continue;
        agl::LightState l = L.lights[k];
        L.lights[k].enabled = false, L.lights[k].entityOwned = true;
        l.entityOwned = false, l.enabled = true;
        l.pos = {world.at(0, 3), world.at(1, 3), world.at(2, 3)};
        std::array<float, 3> z{world.at(0, 2), world.at(1, 2), world.at(2, 2)};
        const float n = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
        if (n > 0) l.dir = {z[0] / n, z[1] / n, z[2] / n};
        agl::InitLightFlicker(l);   // (its own flicker record: own random units and start, 0x46cac0)
        if (source) *source = int(k);
        if (auto f = m_freeLights.find(int(k)); f != m_freeLights.end() && !f->second.empty()) {
            const int slot = f->second.back();
            f->second.pop_back();
            L.lights[size_t(slot)] = l;
            return slot;
        }
        L.lights.push_back(l);
        return int(L.lights.size()) - 1;
    }
    return -1;
}

namespace {
int findBone(const hp::hk::Skeleton& skeleton, uint32_t name) {
    if (!name) return -1;
    int unqualified = -1;
    for (size_t i = 0; i < skeleton.bones.size(); ++i) {
        const std::string_view bone = skeleton.bones[i];
        if (ape::HashName(bone) == name) return int(i);
        const std::string_view shortName = UnqualifiedBoneName(bone);
        if (unqualified < 0 && shortName != bone && ape::HashName(shortName) == name) unqualified = int(i);
    }
    return unqualified;
}

// (no skeleton: an entity child whose skeleton is not in the level, e.g. Rioichi_Crook's SKEL_RioichiCrook outside his
// own jobs: the identity palette draws the mesh in its bind pose on the entity; without a palette of its own the instance
// drew with whatever palette its shared model last had, a metre beside the character)
Mat4 geomBind(const hp::Bone& bone) { return FromTransform(hp::Transform::fromBasis(bone.xBasis, bone.zBasis, bone.position, {1, 1, 1})); }

// a mesh bone the skeleton lacks, under a parent it has (or another such bone): Entity::geomBones (-1: none)
int geomOnlyBone(Entity& e, const hp::GeomDef& geom, const hp::Bone& bone, int depth = 0) {
    const size_t n = e.skeleton ? e.skeleton->bones.size() : 0;
    for (size_t j = 0; j < e.geomBones.size(); ++j)
        if (e.geomBones[j].nameHash == bone.nameHash) return int(n + j);
    if (!e.skeleton || !bone.parentNameHash || depth > 32) return -1;
    const hp::Bone* parent = nullptr;
    for (const hp::Bone& q : geom.bones)
        if (q.nameHash == bone.parentNameHash) parent = &q;
    if (!parent) return -1;
    int p = findBone(*e.skeleton, parent->nameHash);
    if (p < 0) p = geomOnlyBone(e, geom, *parent, depth + 1);
    if (p < 0) return -1;
    e.geomBones.push_back({bone.nameHash, p, geomBind(*parent).inverseAffine() * geomBind(bone)});
    e.geomModel.emplace_back();
    return int(n + e.geomBones.size() - 1);
}

void bindSkin(const hp::Level& scene, const hp::hk::Skeleton* skeleton, Part& part, uint32_t geomHash, Entity* owner = nullptr) {
    const auto geom = scene.geoms.find(geomHash);
    if (geom == scene.geoms.end()) return;
    for (const hp::Bone& bone : geom->second.bones) {
        part.skinBones.push_back(skeleton ? findBone(*skeleton, bone.nameHash) : -1);
        if (owner && skeleton && part.skinBones.back() < 0) part.skinBones.back() = geomOnlyBone(*owner, geom->second, bone);
        part.skinInvBind.push_back(FromTransform(hp::Transform::fromBasis(bone.xBasis, bone.zBasis, bone.position, {1, 1, 1})).inverse());
    }
}

// (Sly 4, geomOnlyBones) the pose an animated entity has before any clip writes to it: from the model's own records,
// not the havok reference. The ApeSkeleton FUN_00581520 builds from the model's 0x70-byte bone records starts its
// model matrices (+0x24 / +0x28) from each record (FUN_00581370 per bone writes the record's inverse: transposed
// rotation, -R^T t; the same matrix for the records at the origin with no rotation, like the crook's); the havok
// skeleton's sampled pose only overwrites them once a clip plays. Here the drawn rest pose (model = bind, skin =
// identity) is kept; the havok reference stays the base of the bones the model lacks. This only differs where a skeleton's reference is
// not the model's bind: SKEL_RioichiCrook's Root_Localizer reference is (1, 1, 0) (a namespaced export), the model's
// (and the RioichiCrook_Stealth_WeaponSplit clip's) is 0, so the unanimated crook drew a metre beside Rioichi's hand
void poseFromGeomBind(Entity& e) {
    if (!e.skeleton) return;
    const hp::hk::Skeleton& sk = *e.skeleton;
    const size_t n = std::min({e.pose.size(), e.model.size(), sk.bones.size()});
    std::vector<Mat4> bind(n);
    std::vector<char> has(n, 0);
    for (const Part& p : e.parts)
        for (size_t k = 0; k < p.skinBones.size() && k < p.skinInvBind.size(); ++k) {
            const int b = p.skinBones[k];
            if (b < 0 || size_t(b) >= n || has[size_t(b)]) continue;
            bind[size_t(b)] = p.skinInvBind[k].inverse(), has[size_t(b)] = 1;
        }
    if (std::find(has.begin(), has.end(), 1) == has.end()) return;
    for (size_t i = 0; i < n; ++i) {
        const int p = i < sk.parents.size() ? sk.parents[i] : -1;
        const Mat4 parent = p >= 0 && size_t(p) < i ? e.model[size_t(p)] : Mat4{};
        if (has[i]) {
            const Mat4 local = parent.inverseAffine() * bind[i];
            const float r00 = local.at(0, 0), r11 = local.at(1, 1), r22 = local.at(2, 2);
            float q[4];   // x y z w
            if (const float tr = r00 + r11 + r22; tr > 0) {
                const float s = 0.5f / std::sqrt(tr + 1.0f);
                q[3] = 0.25f / s, q[0] = (local.at(2, 1) - local.at(1, 2)) * s, q[1] = (local.at(0, 2) - local.at(2, 0)) * s,
                q[2] = (local.at(1, 0) - local.at(0, 1)) * s;
            } else if (r00 > r11 && r00 > r22) {
                const float s = 2.0f * std::sqrt(std::max(1e-12f, 1.0f + r00 - r11 - r22));
                q[3] = (local.at(2, 1) - local.at(1, 2)) / s, q[0] = 0.25f * s, q[1] = (local.at(0, 1) + local.at(1, 0)) / s,
                q[2] = (local.at(0, 2) + local.at(2, 0)) / s;
            } else if (r11 > r22) {
                const float s = 2.0f * std::sqrt(std::max(1e-12f, 1.0f + r11 - r00 - r22));
                q[3] = (local.at(0, 2) - local.at(2, 0)) / s, q[0] = (local.at(0, 1) + local.at(1, 0)) / s, q[1] = 0.25f * s,
                q[2] = (local.at(1, 2) + local.at(2, 1)) / s;
            } else {
                const float s = 2.0f * std::sqrt(std::max(1e-12f, 1.0f + r22 - r00 - r11));
                q[3] = (local.at(1, 0) - local.at(0, 1)) / s, q[0] = (local.at(0, 2) + local.at(2, 0)) / s,
                q[1] = (local.at(1, 2) + local.at(2, 1)) / s, q[2] = 0.25f * s;
            }
            Qs& out = e.pose[i];
            out.t = {local.at(0, 3), local.at(1, 3), local.at(2, 3)};
            out.r = {q[0], q[1], q[2], q[3]};
            out.s = {1, 1, 1};
        }
        e.model[i] = parent * FromQs(e.pose[i]);
    }
}

Mat4 renderTransform(const Entity& e) {
    if (!e.lockRenderY) return e.world;

    // C8dcf30::vf14 builds X = world up cross Z and Z = X cross world up,
    // then normalizes the axes before updating the geometry instance.
    const Vec3 forward = col(e.world, 2);
    const float length = std::hypot(forward[0], forward[2]);
    Mat4 upright = Translate(col(e.world, 3));
    if (length > 0) {
        const float x = forward[0] / length, z = forward[2] / length;
        upright.at(0, 0) = z;
        upright.at(2, 0) = -x;
        upright.at(0, 2) = x;
        upright.at(2, 2) = z;
    }
    return upright;
}

int prefabBone(const hp::Level& scene, const hp::hk::Skeleton& skeleton, const hp::Instance& part, int root) {
    // Rigid descendants inherit the nearest animated ancestor. Their bind transforms are already relative to the prefab root.
    const hp::Instance* node = &part;
    for (int depth = 0; depth < 64; ++depth) {
        const int explicitBone = findBone(skeleton, node->parentPartHash);
        if (explicitBone >= 0) return explicitBone;
        const int instanceBone = findBone(skeleton, node->nameHash);
        if (instanceBone >= 0) return instanceBone;
        if (node == &scene.instances[size_t(root)] || node->parent < 0) break;
        node = &scene.instances[size_t(node->parent)];
    }
    return -1;
}
} // namespace

int World::cloneEmitter(int source) {
    agl::EmitterState copy = m_level->emitters[size_t(source)];
    copy.entityOwned = false;
    if (auto free = m_freeEmitters.find(source); free != m_freeEmitters.end() && !free->second.empty()) {
        const int slot = free->second.back();
        free->second.pop_back();
        m_level->emitters[size_t(slot)] = std::move(copy);
        return slot;
    }
    const int slot = int(m_level->emitters.size());
    m_level->emitters.push_back(std::move(copy));
    return slot;
}

int World::emitterTemplate(uint32_t defHash) {
    if (const auto it = m_emitterTemplates.find(defHash); it != m_emitterTemplates.end()) return it->second;
    const auto& definitions = m_level->emitterDefs;
    // the definition whose key is the name's hash, as the original's table lookup finds it: Japan Village has
    // three STATICParticle_MedBounceImpactB definitions (keys 0x79c543f0 green, 0x9892c0bb blue, 0xf02ce7f3 grey -- the
    // last the name's hash) and the trampolines' bounce puff is the grey one in RPCS3 (ref/drum8); else by the name
    auto definition = std::find_if(definitions.begin(), definitions.end(), [defHash](const agl::EmitterDef& d) { return d.key == defHash; });
    if (definition == definitions.end())
        definition = std::find_if(definitions.begin(), definitions.end(), [defHash](const agl::EmitterDef& d) {
            return ape::HashName(d.name) == defHash;
        });
    if (definition == definitions.end() || definition->ttl <= 0 ||
        (definition->material < 0 && definition->model < 0)) return -1;

    // SpawnObject names the emitter definition. Its editor placement can have a different name or be absent.
    agl::EmitterState source;
    source.name = definition->name;
    source.def = int(definition - definitions.begin());
    source.rate = definition->rate;
    source.ttl = definition->ttl;
    source.farCull = definition->farCull;
    source.material = definition->material;
    source.moving = (definition->spawn && definition->spawn->speed != 0) ||
                    definition->force != std::array<float, 3>{};
    source.visible = false;
    source.entityOwned = true;
    const int index = int(m_level->emitters.size());
    m_level->emitters.push_back(std::move(source));
    m_emitterTemplates.emplace(defHash, index);
    return index;
}

Entity* World::Spawn(const std::string& defName, const Mat4& where, const std::string& entityName, const std::string& object) {
    if (!m_level) return nullptr;
    const EntityDef* def = Def(defName);
    if (!def) {
        ape::Log("world: no entity def %s", defName.c_str());
        return nullptr;
    }
    auto e = std::make_unique<Entity>();
    e->id = m_nextId++;
    e->def = def;
    e->object = object;
    e->base = where;
    e->world = where;
    // FUN_00084b74 loads the limit used by EntitySimple's update at 0x9c388.
    if (def->node && def->node.NameHash() == ape::HashName("EntitySimple"))
        def->node.GetFloat(ape::HashName("LifetimeMax"), &e->lifeRemaining, -1);
    if (!entityName.empty()) e->name = entityName;
    else {
        char n[16];
        std::snprintf(n, sizeof n, "_%02d", ++m_spawnCount[ape::HashName(def->name)]);
        e->name = def->name + n;
    }
    ape::TraceCall("World_Spawn", "%s %s %s", def->name.c_str(), e->name.c_str(), object.c_str());
    // the skeleton (its reference pose, model space)
    if (!def->skeleton.empty()) e->skeleton = m_anims.Skeleton(def->skeleton);
    const bool skinless = !def->skeleton.empty() && !e->skeleton;   // (bindSkin: the identity palette)
    if (e->skeleton) {
        const hp::hk::Skeleton& sk = *e->skeleton;
        e->pose = sk.reference;
        e->model.resize(sk.reference.size());
        e->invBind.resize(sk.reference.size());
        for (size_t i = 0; i < sk.reference.size(); ++i) {
            const int p = i < sk.parents.size() ? sk.parents[i] : -1;
            e->model[i] = p >= 0 && size_t(p) < i ? e->model[size_t(p)] * FromQs(sk.reference[i]) : FromQs(sk.reference[i]);
            e->invBind[i] = e->model[i].inverse();
        }
    }
    auto boneIndex = [&](uint32_t nameHash) {
        return e->skeleton ? findBone(*e->skeleton, nameHash) : -1;
    };
    const hp::Level& S = Scene();
    auto cloneInstance = [&](int templ, const Mat4& local, int bone) {
        agl::InstanceState s = m_level->instances[size_t(templ)];
        s.flags &= ~0x400u;
        s.sceneIndex = -1;
        // (an entity is in the scene: a HUD prefab a minigame places in front of its camera itself is drawn by the
        // scene's camera, not the HUD's: renderPass 0x20 is the HUD layer's, world/hud3d.cpp)
        s.renderPass = 0;
        int slot = -1;
        if (auto f = m_freeInstances.find(templ); f != m_freeInstances.end() && !f->second.empty()) {
            slot = f->second.back();
            f->second.pop_back();
            agl::ReuseInstance(*m_level, slot, s);
        } else {
            m_level->instances.push_back(s);
            slot = int(m_level->instances.size()) - 1;
        }
        Part part;
        part.instance = slot, part.local = local, part.bone = bone, part.templ = templ;
        e->parts.push_back(std::move(part));
    };
    if (!def->objDefName.empty()) {
        // a geometry: a new instance of it (from the level's own instance of the def when there is one: its light
        // group and pass), its skinning bones from the GeomDef's BONS
        const uint32_t gh = ape::HashName(def->objDefName);
        int templ = -1;
        for (size_t i = 0; i < S.instances.size() && templ < 0; ++i)
            if (S.instances[i].defHash == gh)
                if (auto it = m_instanceByHash.find(S.instances[i].nameHash); it != m_instanceByHash.end()) templ = it->second;
        if (templ < 0) {
            // (one hidden template per geometry: every spawn placed another before)
            if (auto pt = m_placedTemplates.find(gh); pt != m_placedTemplates.end()) templ = pt->second;
            else if (agl::PlaceModel(*m_level, def->objDefName, 0, 0, 0, 0)) {
                templ = int(m_level->instances.size()) - 1;
                m_level->instances[size_t(templ)].visible = false;
                m_placedTemplates[gh] = templ;
            }
        }
        if (templ >= 0) cloneInstance(templ, Mat4{}, -1);
        if (!e->parts.empty() && (e->skeleton || skinless)) bindSkin(S, e->skeleton, e->parts.back(), gh, geomOnlyBones ? e.get() : nullptr);
    } else if (!def->objInstName.empty()) {
        // a prefab: its root instance and every instance under it, relative to the root (at the origin)
        const auto rit = S.instanceByName.find(ape::HashName(def->objInstName));
        if (rit != S.instanceByName.end()) {
            const Mat4 rootInv = InstanceWorld(S.instances[size_t(rit->second)]).inverse();
            for (size_t i = 0; i < S.instances.size(); ++i) {
                int p = int(i), guard = 0;
                while (p >= 0 && p != rit->second && guard++ < 64) p = S.instances[size_t(p)].parent;
                if (p != rit->second) continue;
                const hp::Instance& in = S.instances[i];
                const Mat4 local = rootInv * InstanceWorld(in);
                const int bone = e->skeleton ? prefabBone(S, *e->skeleton, in, rit->second) : -1;
                const auto ai = m_instanceByHash.find(in.nameHash);
                if (ai != m_instanceByHash.end()) {
                    cloneInstance(ai->second, local, bone);
                    if (e->skeleton || skinless) bindSkin(S, e->skeleton, e->parts.back(), in.defHash, geomOnlyBones ? e.get() : nullptr);
                    continue;
                }
                if (in.kind == "LINS") {   // (the prefab's light: a copy that follows the entity, applyEntity)
                    int src = -1;
                    const int li = cloneLight(in.nameHash, local, &src);
                    if (li >= 0) {
                        Part part;
                        part.local = local, part.bone = bone, part.light = li, part.lightTempl = src;
                        e->parts.push_back(std::move(part));
                    }
                    continue;
                }
                // the prefab's particle emitters (all entity-owned in the arcade): placed with the entity
                if (in.kind == "EINS")
                    for (size_t k = 0; k < m_level->emitters.size(); ++k)
                        if (m_level->emitters[k].name == in.name && m_level->emitters[k].entityOwned) {
                            Part part;
                            part.local = local, part.bone = bone, part.emitter = cloneEmitter(int(k)), part.templ = int(k);
                            e->parts.push_back(std::move(part));
                            break;
                        }
            }
        }
    }
    if (geomOnlyBones) poseFromGeomBind(*e);
    // (Sly 4) the character definition's OutlineColor (FUN_0011bd90 def +0xb8, "#rrggbbaa", default 0x191919ff): the
    // cel outline's colour on its instances; alpha 0 (the window silhouettes LeParadoxSilhouette etc.): none
    if (defOutlineColour)
        for (const EntityDef* d = def; d && d->node;) {
            // (stored as an XMB colour, R G B A)
            uint8_t rgba[4];
            const uint8_t none[4]{0, 0, 0, 0};
            if (d->node.GetColour(ape::HashName("OutlineColor"), rgba, none) == 0) {
                for (const Part& part : e->parts)
                    if (part.instance >= 0) agl::SetCelOutlineColour(*m_level, part.instance, rgba);
                break;
            }
            const char* from = d->node.GetString("FROM");
            d = from && *from ? Def(from) : nullptr;
            if (d == def) break;
        }
    // the chains (their segment records are made at the first update, from the animation's pose: procAnim); a segment
    // bone may be one of the mesh's own (geomOnlyBones)
    if (e->skeleton) {
        const hp::hk::Skeleton& sk = *e->skeleton;
        for (const ProcAnimDef& pd : def->procAnims) {
            Entity::Chain c;
            c.def = &pd;
            for (const std::string& b : pd.segments) {
                const auto it = std::find(sk.bones.begin(), sk.bones.end(), b);
                int index = it != sk.bones.end() ? int(it - sk.bones.begin()) : -1;
                for (size_t j = 0; index < 0 && j < e->geomBones.size(); ++j)
                    if (e->geomBones[j].nameHash == ape::HashName(b)) index = int(sk.bones.size() + j);
                if (index < 0) break;
                c.bones.push_back(index);
            }
            if (c.bones.empty() || c.bones.size() != pd.segments.size()) continue;
            const size_t b0 = size_t(c.bones[0]);
            c.parent = b0 < sk.bones.size() ? (b0 < sk.parents.size() ? sk.parents[b0] : -1) : e->geomBones[b0 - sk.bones.size()].parent;
            e->chains.push_back(std::move(c));
        }
    }
    // the eyes (ProcEyes): their bones and the part that draws each eye's material
    if (e->skeleton)
        for (const EyeDef& d : def->eyes) {
            Entity::Eye eye;
            eye.def = &d;
            const std::string* names[4] = {&d.bone, &d.control, &d.lid, &d.lidControl};
            for (int k = 0; k < 4; ++k) eye.bones[k] = boneIndex(ape::HashName(*names[k]));
            eye.material = hp::xmbHash(d.material);
            for (const Part& part : e->parts) {
                if (part.instance < 0 || eye.instance >= 0) continue;
                const agl::InstanceState& in = m_level->instances[size_t(part.instance)];
                if (in.model < 0) continue;
                for (int pi : m_level->models[size_t(in.model)].prims) {
                    const int mi = m_level->prims[size_t(pi)].material;
                    const agl::MaterialState* m = mi >= 0 ? &m_level->materials[size_t(mi)] : nullptr;
                    if (!m || !m->src || hp::xmbHash(m->src->name) != eye.material) continue;
                    eye.instance = part.instance;
                    for (size_t k = 0; k < 2 && k < m->src->extra.size(); ++k) std::memcpy(&eye.words01[k], &m->src->extra[k], 4);
                    break;
                }
            }
            if (eye.instance >= 0 && eye.bones[0] >= 0) e->eyes.push_back(eye);
        }
    if (!def->animSet.empty()) e->animSet = FindAnimSet(def->animSet);
    Entity* out = e.get();
    m_entitiesInOrder = m_entities.empty() || (m_entitiesInOrder && m_entities.back()->id < e->id);
    m_entities.push_back(std::move(e));
    entitySpawned(*out);
    registerMotion(*out);
    // the lifetime script starts with the entity's first update (RPCS3: the arcade's entities spawn their cabinets two
    // frames after they were spawned themselves, after the control script's own spawns)
    out->lifetimePending = !def->lifetime.empty();
    spawnChildren(*out);
    return out;
}

void World::spawnChildren(Entity& parent) { spawnChildList(parent, parent.def->node); }

void World::SpawnChildren(Entity& parent, const ape::XmbNode& record) {
    if (record) spawnChildList(parent, record);
}

void World::spawnChildList(Entity& parent, const ape::XmbNode& owner) {
    for (ape::XmbNode list = owner.FirstChild("EntityChildren"); list; list = list.NextSibling("EntityChildren"))
        for (ape::XmbNode c = list.FirstChild("EntityChild"); c; c = c.NextSibling("EntityChild")) {
            const char* name = c.GetString("Name");
            if (!name || !Def(name)) continue;
            const char* bone = c.GetString(0x20c00073u);
            const char* rename = c.GetString("nameOverride");
            if (Entity* child = Spawn(name, parent.world, rename ? rename : "", "")) {
                child->entityChild = true, child->childOf = parent.id;
                Attach(*child, parent, bone ? bone : "", "", Mat4{});
                applyEntity(*child);
            }
        }
}

World::Counts World::Count() const {
    Counts c;
    c.entities = m_entities.size();
    for (const auto& e : m_entities) c.parts += e->parts.size();
    c.defs = m_defs.size(), c.geomDefs = m_geomDefs.size();
    for (const auto& [k, v] : m_freeInstances) c.freeInstances += v.size();
    for (const auto& [k, v] : m_freeEmitters) c.freeEmitters += v.size();
    for (const auto& [k, v] : m_freeLights) c.freeLights += v.size();
    c.clones = m_cloneTemplate.size(), c.placedTemplates = m_placedTemplates.size(), c.spawnNames = m_spawnCount.size();
    return c;
}

Entity* World::Get(int id) {
    // (ids are unique and given in increasing order, and the list keeps the order it was filled in, so a
    // binary search finds nearly every entity (the game asks ~10^4 times a frame in a village of ~1000 entities); an
    // entity pushed after one spawned inside its own Spawn is out of that order, and only then a miss scans the list)
    size_t lo = 0, hi = m_entities.size();
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        const int at = m_entities[mid]->id;
        if (at == id) return m_entities[mid].get();
        if (at < id) lo = mid + 1;
        else hi = mid;
    }
    if (m_entitiesInOrder) return nullptr;
    for (auto& e : m_entities)
        if (e->id == id) return e.get();
    return nullptr;
}
Entity* World::Find(const std::string& entityName) {
    const uint32_t h = ape::HashName(entityName);
    for (auto& e : m_entities)
        if (ape::HashName(e->name) == h) return e.get();
    return nullptr;
}

std::vector<int> World::EntityChildren(int parent) const {
    std::vector<int> ids;
    for (const auto& e : m_entities)
        if (e->entityChild && e->ChildOf() == parent) ids.push_back(e->id);
    return ids;
}

void World::Remove(int id) {
    for (size_t i = 0; i < m_entities.size(); ++i)
        if (m_entities[i]->id == id) {
            for (const Part& p : m_entities[i]->parts) {
                if (p.instance >= 0) m_level->instances[size_t(p.instance)].visible = false;
                if (p.instance >= 0 && p.templ >= 0) m_freeInstances[p.templ].push_back(p.instance);
                if (p.emitter >= 0) {
                    agl::EmitterState& em = m_level->emitters[size_t(p.emitter)];
                    em.visible = false;
                    em.particles.clear();
                    if (p.templ >= 0) m_freeEmitters[p.templ].push_back(p.emitter);
                }
                if (p.light >= 0) {
                    m_level->lights[size_t(p.light)].enabled = false;
                    if (p.lightTempl >= 0) m_freeLights[p.lightTempl].push_back(p.light);
                }
            }
            stopLifetime(*m_entities[i]);
            StopEntitySounds(*m_entities[i]);
            removeHudMarkers(id);
            m_entities.erase(m_entities.begin() + ptrdiff_t(i));
            if (onEntityRemoved) onEntityRemoved(id);
            // (its <EntityChildren> go with it)
            for (size_t k = 0; k < m_entities.size(); ++k)
                if (m_entities[k]->entityChild && m_entities[k]->ChildOf() == id) {
                    Remove(m_entities[k]->id);
                    k = size_t(-1);
                }
            return;
        }
}
bool World::SwapGeometry(Entity& e, uint32_t geomDef) {
    if (!m_level) return false;
    const auto model = m_level->modelByGeom.find(geomDef);
    if (model == m_level->modelByGeom.end()) return false;
    for (const Part& p : e.parts) {
        if (p.instance < 0) continue;
        agl::InstanceState& in = m_level->instances[size_t(p.instance)];
        in.model = model->second;
        in.pvsKnown = false;
        return true;
    }
    return false;
}
void World::SetVisible(Entity& e, bool visible, bool propagateChildren) {
    e.visible = visible;
    applyEntity(e);
    if (!propagateChildren) return;

    std::vector<int> parents{e.id};
    for (size_t i = 0; i < parents.size(); ++i) {
        for (const auto& child : m_entities) {
            if (child->attachTo != parents[i] || std::find(parents.begin(), parents.end(), child->id) != parents.end()) continue;
            SetVisible(*child, visible);
            parents.push_back(child->id);
        }
    }
}
void World::SetTransform(Entity& e, const Mat4& where) {
    e.base = where;
    if (e.player.clip && e.player.extractMotion) e.motionStart = e.player.clip->Motion(e.player.time);
    applyEntity(e);
}
void World::SetSceneToHud(const Mat4& m) {
    if (m_sceneToHud.m == m.m) return;
    m_sceneToHud = m;
    // The camera advances after the entities. Refresh their HUD transforms
    // against the view being drawn, including when simulation skips a draw.
    for (auto& entity : m_entities) {
        if (entity->hudPass && !entity->hudSpace) applyEntity(*entity);
    }
}
Entity* World::SpawnGeom(const std::string& geomName, const Mat4& where, const std::string& object, const std::string& skeleton) {
    const EntityDef* def = Def(geomName);
    if (!def) {
        for (const auto& d : m_geomDefs)
            if (d->name == geomName) def = d.get();
        if (!def) {
            auto d = std::make_unique<EntityDef>();
            d->name = geomName, d->cls = "Geom", d->objDefName = geomName, d->skeleton = skeleton;
            // a prefab root of that name (STATIC_* instances with children) rather than a lone geometry
            if (Instance(geomName)) d->objInstName = geomName, d->objDefName.clear();
            // a lone emitter placement (EINS) whose definition is in the table under the name's hash: that
            // definition, as the original's SpawnObject resolves it by key -- not the first placement of the name, which
            // can use another copy (Japan Village's first STATICParticle_MedBounceImpactB is the green 0x79c543f0, the
            // trampolines' puff the grey 0xf02ce7f3 in RPCS3); the entity gets it below from emitterTemplate
            if (const hp::Instance* in = Instance(geomName); in && in->kind == "EINS" && emitterTemplate(ape::HashName(geomName)) >= 0)
                d->objInstName.clear(), d->objDefName.clear();
            def = d.get();
            m_defs.emplace(ape::HashName(geomName), *d);
            m_geomDefs.push_back(std::move(d));
            def = Def(geomName);
        }
    }
    Entity* entity = def ? Spawn(def->name, where, std::string(), object) : nullptr;
    if (entity && entity->parts.empty()) {
        if (const int source = emitterTemplate(ape::HashName(geomName)); source >= 0) {
            Part part;
            part.emitter = cloneEmitter(source);
            part.templ = source;
            entity->parts.push_back(std::move(part));
            applyEntity(*entity);
        }
    }
    return entity;
}
Entity* World::Adopt(const std::string& instanceName, const std::string& defName) {
    if (!m_level) return nullptr;
    const hp::Level& S = Scene();
    const auto rit = S.instanceByName.find(ape::HashName(instanceName));
    if (rit == S.instanceByName.end()) return nullptr;
    auto e = std::make_unique<Entity>();
    e->id = m_nextId++;
    e->def = Def(defName);
    if (!e->def) {
        auto d = std::make_unique<EntityDef>();
        d->name = defName.empty() ? instanceName : defName, d->cls = "Adopted";
        m_geomDefs.push_back(std::move(d));
        e->def = m_geomDefs.back().get();
    }
    e->name = instanceName;
    const Mat4 root = InstanceWorld(S.instances[size_t(rit->second)]);
    e->base = e->world = root;
    const Mat4 rootInv = root.inverse();
    // the def's skeleton (h_46f408db), as Spawn's: an adopted iProp animates too (Spark Runner's moving boards:
    // SlidingPlatformB_SKEL's STATIC_SlidingPlatformBBoard slides in its lifetime's SlidingPlatformB_A_to_B); its parts
    // hang on the bone of their parentPartHash, else on the bone named like the part (the template's instance)
    if (!e->def->skeleton.empty()) e->skeleton = m_anims.Skeleton(e->def->skeleton);
    if (e->skeleton) {
        const hp::hk::Skeleton& sk = *e->skeleton;
        e->pose = sk.reference;
        e->model.resize(sk.reference.size());
        e->invBind.resize(sk.reference.size());
        for (size_t i = 0; i < sk.reference.size(); ++i) {
            const int p = i < sk.parents.size() ? sk.parents[i] : -1;
            e->model[i] = p >= 0 && size_t(p) < i ? e->model[size_t(p)] * FromQs(sk.reference[i]) : FromQs(sk.reference[i]);
            e->invBind[i] = e->model[i].inverse();
        }
    }
    const size_t firstPart = e->parts.size();
    std::vector<const hp::Instance*> partInst;   // (each part's scene instance: its bone below)
    for (size_t i = 0; i < S.instances.size(); ++i) {
        int p = int(i), guard = 0;
        while (p >= 0 && p != rit->second && guard++ < 64) p = S.instances[size_t(p)].parent;
        if (p != rit->second) continue;
        const hp::Instance& in = S.instances[i];
        const Mat4 local = rootInv * InstanceWorld(in);
        if (const auto ai = m_instanceByHash.find(in.nameHash); ai != m_instanceByHash.end()) {
            Part part;
            part.instance = ai->second, part.local = local;
            m_level->instances[size_t(ai->second)].flags &= ~0x400u;
            e->parts.push_back(std::move(part));
            partInst.push_back(&in);
        } else if (in.kind == "LINS") {
            int src = -1;
            const int li = cloneLight(in.nameHash, root * local, &src);
            if (li >= 0) {
                Part part;
                part.local = local, part.light = li, part.lightTempl = src;
                e->parts.push_back(std::move(part));
                partInst.push_back(&in);
            }
        } else if (in.kind == "EINS") {
            for (size_t k = 0; k < m_level->emitters.size(); ++k)
                if (m_level->emitters[k].name == in.name) {
                    m_level->emitters[k].entityOwned = false;
                    Part part;
                    part.local = local, part.emitter = int(k);
                    // (under a geometry part of this entity with its own motion: placed by that part)
                    for (size_t q = firstPart; q < e->parts.size(); ++q)
                        if (e->parts[q].instance >= 0 && in.parent >= 0 && partInst[q - firstPart] == &S.instances[size_t(in.parent)]) {
                            part.parentPart = int(q);
                            part.local = InstanceWorld(S.instances[size_t(in.parent)]).inverse() * InstanceWorld(in);
                            break;
                        }
                    e->parts.push_back(std::move(part));
                    partInst.push_back(&in);
                    break;
                }
        }
    }
    // an iProp placed by a geometry instance of its prefab's root: the template's parts too (the generators' glows)
    findTemplates();
    const size_t placedParts = partInst.size();
    int templateRoot = -1;
    if (const auto t = m_templates.find(S.instances[size_t(rit->second)].defHash); t != m_templates.end() && t->second != rit->second) {
        templateRoot = t->second;
        addTemplateParts(e.get(), templateRoot, S.instances[size_t(rit->second)], &partInst);
    }
    if (e->skeleton)
        for (size_t i = 0; i < partInst.size(); ++i) {
            const int sourceRoot = i < placedParts ? rit->second : templateRoot;
            Part& part = e->parts[firstPart + i];
            part.bone = prefabBone(S, *e->skeleton, *partInst[i], sourceRoot);
            if (part.instance >= 0) {
                const int model = m_level->instances[size_t(part.instance)].model;
                if (model >= 0) bindSkin(S, e->skeleton, part, m_level->models[size_t(model)].geomHash);
            }
        }
    ape::TraceCall("World_Adopt", "%s %s", instanceName.c_str(), e->def->name.c_str());
    if (e->skeleton) {
        int bound = 0;
        for (size_t i = firstPart; i < e->parts.size(); ++i) bound += e->parts[i].bone >= 0 ? 1 : 0;
        ape::TraceCall("World_AdoptSkeleton", "%s %s bones %zu parts %zu bound %d", instanceName.c_str(), e->def->name.c_str(), e->skeleton->bones.size(),
                       e->parts.size() - firstPart, bound);
    }
    Entity* out = e.get();
    m_entitiesInOrder = m_entities.empty() || (m_entitiesInOrder && m_entities.back()->id < e->id);
    m_entities.push_back(std::move(e));
    entitySpawned(*out);
    registerMotion(*out);
    out->lifetimePending = !out->def->lifetime.empty();
    spawnChildren(*out);
    return out;
}
std::vector<std::pair<int, int>> World::CloneTree(const std::string& rootName) {
    std::vector<std::pair<int, int>> out;
    if (!m_level) return out;
    const hp::Level& S = Scene();
    const auto rit = S.instanceByName.find(ape::HashName(rootName));
    if (rit == S.instanceByName.end()) return out;
    for (size_t i = 0; i < S.instances.size(); ++i) {
        int p = int(i), guard = 0;
        while (p >= 0 && p != rit->second && guard++ < 64) p = S.instances[size_t(p)].parent;
        if (p != rit->second) continue;
        const auto ai = m_instanceByHash.find(S.instances[i].nameHash);
        if (ai == m_instanceByHash.end()) continue;
        agl::InstanceState st = m_level->instances[size_t(ai->second)];
        st.flags &= ~0x400u;
        st.visible = false;
        st.sceneIndex = -1;
        int slot = -1;
        if (auto f = m_freeInstances.find(ai->second); f != m_freeInstances.end() && !f->second.empty()) {
            slot = f->second.back();
            f->second.pop_back();
            agl::ReuseInstance(*m_level, slot, st);
        } else {
            m_level->instances.push_back(st);
            slot = int(m_level->instances.size()) - 1;
        }
        m_cloneTemplate[slot] = ai->second;
        out.emplace_back(slot, int(i));
    }
    return out;
}
void World::ReleaseClones(const std::vector<std::pair<int, int>>& clones) {
    if (!m_level) return;
    for (const auto& [slot, scene] : clones) {
        if (slot < 0 || size_t(slot) >= m_level->instances.size()) continue;
        m_level->instances[size_t(slot)].visible = false;
        if (const auto t = m_cloneTemplate.find(slot); t != m_cloneTemplate.end()) m_freeInstances[t->second].push_back(slot);
    }
}
void World::findTemplates() {
    if (!m_templates.empty()) return;
    const hp::Level& S = Scene();
    std::vector<int> children(S.instances.size(), 0);
    for (const hp::Instance& in : S.instances)
        if (in.parent >= 0) ++children[size_t(in.parent)];
    // (also a placed root that other instances use as their definition: FrontEnd's STATIC_PARHangingLampA (flags 0x01)
    // and its bulb, glow and light, which every INST_PARHangingLampA* repeats in RPCS3's capture, hp-render4)
    std::set<uint32_t> usedAsDef;
    for (const hp::Instance& in : S.instances)
        if (in.kind == "GINS" && in.nameHash != in.defHash) usedAsDef.insert(in.defHash);
    for (size_t i = 0; i < S.instances.size(); ++i) {
        const hp::Instance& in = S.instances[i];
        if (in.parent < 0 && children[i] > 0 && ((in.flags & 0x400) || usedAsDef.count(in.nameHash))) m_templates.emplace(in.nameHash, int(i));
    }
}
void World::addTemplateParts(Entity* e, int templ, const hp::Instance& placement, std::vector<const hp::Instance*>* partInst) {
    addTemplatePartsAt(e, templ, InstanceWorld(placement), placement.nameHash, placement.flags, partInst, 0);
}
// (a prefab's part can itself be a placed prefab: Japan's hideout lamps STATIC_HangingLampA hold INST_LightHaloA1 / A2,
// placements of STATIC_LightHaloA, whose emitter STATICParticle_LightHaloAHalo is the lamp's halo: the placed copy of
// the lamp gets the nested prefab's parts too, at the nested placement's place)
void World::addTemplatePartsAt(Entity* e, int templ, const Mat4& at, uint32_t placementHash, uint32_t placementFlags,
                               std::vector<const hp::Instance*>* partInst, int depth) {
    const hp::Level& S = Scene();
    const Mat4 rootInv = InstanceWorld(S.instances[size_t(templ)]).inverse();
    for (size_t i = 0; i < S.instances.size(); ++i) {
        if (int(i) == templ) continue;
        int p = int(i), guard = 0;
        while (p >= 0 && p != templ && guard++ < 64) p = S.instances[size_t(p)].parent;
        if (p != templ) continue;
        const hp::Instance& in = S.instances[i];
        if (in.kind == "EINS") {
            if (e || !(placementFlags & 0x01)) continue;
            // FUN_0046e870 clones the emitter. A placed root enables its children, including the flame cannon's Trail.
            auto& emitters = m_level->emitters;
            const auto source = std::find_if(emitters.begin(), emitters.end(), [i](const agl::EmitterState& em) {
                return em.sceneIndex == int(i);
            });
            if (source == emitters.end()) continue;
            agl::EmitterState copy = *source;
            copy.sceneIndex = -1;
            copy.entityOwned = false;
            copy.visible = !copy.hud;
            copy.world = at * rootInv * InstanceWorld(in);
            emitters.push_back(std::move(copy));
            continue;
        }
        if (in.kind == "LINS") {
            const Mat4 local = rootInv * InstanceWorld(in);
            int src = -1;
            const int li = cloneLight(in.nameHash, at * local, &src);
            if (e && li >= 0) {
                Part part;
                part.light = li, part.local = local, part.lightTempl = src;
                e->parts.push_back(std::move(part));
                if (partInst) partInst->push_back(&in);
            }
            continue;
        }
        const auto ai = m_instanceByHash.find(in.nameHash);
        if (ai == m_instanceByHash.end()) continue;
        const Mat4 local = rootInv * InstanceWorld(in);
        agl::InstanceState st = m_level->instances[size_t(ai->second)];
        st.flags &= ~0x400u;
        st.visible = true;
        st.world = at * local;
        m_level->instances.push_back(st);
        if (!e) m_prefabParts[placementHash].push_back({in.defHash, int(m_level->instances.size()) - 1});
        if (e) {
            Part part;
            part.instance = int(m_level->instances.size()) - 1, part.local = local;
            e->parts.push_back(std::move(part));
            if (partInst) partInst->push_back(&in);
        }
        if (in.kind == "GINS" && in.nameHash != in.defHash && depth < 4)
            if (const auto nt = m_templates.find(in.defHash); nt != m_templates.end() && nt->second != templ)
                addTemplatePartsAt(e, nt->second, at * local, placementHash, in.flags, partInst, depth + 1);
    }
}
int World::SetPrefabPartVisible(const std::string& placed, const std::string& partGeom, bool visible) {
    const auto it = m_prefabParts.find(ape::HashName(placed));
    if (it == m_prefabParts.end() || !m_level) return 0;
    const uint32_t want = ape::HashName(partGeom);
    int n = 0;
    for (const auto& [def, index] : it->second)
        if ((partGeom.empty() || def == want) && index >= 0 && size_t(index) < m_level->instances.size()) m_level->instances[size_t(index)].visible = visible, ++n;
    return n;
}
int World::ExpandPrefabs(bool placedToo, const std::function<bool(const hp::Instance&)>& placedOk) {
    if (!m_level) return 0;
    findTemplates();
    const hp::Level& S = Scene();
    const size_t before = m_level->instances.size();
    if (std::getenv("BENTLEY_DBG_LINS"))
        for (const hp::Instance& in : S.instances)
            if (in.kind == "LINS") {
                std::fprintf(stderr, "LINS %s flags %x:", in.name.c_str(), in.flags);
                for (int p = in.parent, g = 0; p >= 0 && g < 10; p = S.instances[size_t(p)].parent, ++g)
                    std::fprintf(stderr, " <- %s (%x%s)", S.instances[size_t(p)].name.c_str(), S.instances[size_t(p)].flags, m_templates.count(S.instances[size_t(p)].nameHash) ? " T" : "");
                std::fprintf(stderr, "\n");
            }
    for (const hp::Instance& in : S.instances) {
        if (in.kind != "GINS" || in.nameHash == in.defHash) continue;
        if ((in.flags & 0x400) && !(placedToo && (in.flags & 0x01))) continue;
        if (placedOk && !placedOk(in)) continue;
        const auto t = m_templates.find(in.defHash);
        if (t == m_templates.end()) continue;
        addTemplateParts(nullptr, t->second, in);
    }
    ape::Log("world: %s: %zu prefab parts placed", m_name.c_str(), m_level->instances.size() - before);
    return int(m_level->instances.size() - before);
}

void World::SetCamera(const Mat4& world, float fovY) {
    m_camera.anim = AnimPlayer{};
    m_camera.stack.clear();
    m_camera.animWorld = m_camera.world = world;
    m_camera.animFov = m_camera.fov = fovY;
    m_camera.animDone = true;
}

World::Attachment World::resolveAttachment(const Entity& target, const std::string& part, const std::string& locator) const {
    const hp::Level& S = Scene();
    auto boneByName = [&](const std::string& n) {
        return target.skeleton && !n.empty() ? findBone(*target.skeleton, ape::HashName(n)) : -1;
    };
    Attachment attachment;
    attachment.bone = boneByName(part);
    if (!locator.empty()) {
        // the locator: on one of the target's geometries (LCRD: quat, pos in the model's bind space, its bone)
        const uint32_t lh = ape::HashName(locator);
        const hp::Record* found = nullptr;
        for (const Part& p : target.parts) {
            if (p.instance < 0 || found) continue;
            const int mi = m_level->instances[size_t(p.instance)].model;
            if (mi < 0) continue;
            const auto g = S.geoms.find(m_level->models[size_t(mi)].geomHash);
            if (g == S.geoms.end()) continue;
            for (const hp::Record& l : g->second.locators)
                if (l.u("nameHash") == lh || ape::HashName(l.str("name")) == lh) found = &l;
        }
        if (found) {
            hp::hk::Qs q;
            const auto qv = found->v4("quat");
            q.r = {qv[0], qv[1], qv[2], qv[3]};
            q.t = found->v3("pos");
            if (attachment.bone < 0) attachment.bone = boneByName(found->str("boneName"));
            // The locator is authored in the bone's space.
            attachment.local = FromQs(q);
        }
    }
    if (attachment.bone < 0 && !part.empty() && m_level) {
        const uint32_t ph = ape::HashName(part);
        for (size_t i = 0; i < target.parts.size(); ++i) {
            const Part& p = target.parts[i];
            if (p.instance < 0 || p.emitter >= 0 || p.light >= 0) continue;
            if (m_level->instances[size_t(p.instance)].nameHash == ph || ape::HashName(m_level->instances[size_t(p.instance)].name) == ph) {
                attachment.part = int(i);
                break;
            }
        }
    }
    return attachment;
}

Mat4 World::attachmentFrame(const Entity& target, int bone, int partIndex) const {
    Mat4 frame = renderTransform(target);
    if (bone >= 0 && size_t(bone) < target.model.size()) return frame * target.model[size_t(bone)];
    if (partIndex < 0 || size_t(partIndex) >= target.parts.size()) return frame;
    const Part& part = target.parts[size_t(partIndex)];
    if (!target.prefabMotion) return frame * part.local;
    frame = m_level->instances[size_t(part.instance)].world;
    if (target.hudPass && !target.hudSpace) frame = m_sceneToHud.inverse() * frame;
    return frame;
}

Mat4 World::ObjectPose(const Entity& target, const std::string& part, const std::string& locator) const {
    if (part.empty() && locator.empty()) return target.world;
    const Attachment attachment = resolveAttachment(target, part, locator);
    return attachmentFrame(target, attachment.bone, attachment.part) * attachment.local;
}

bool World::Attach(Entity& e, Entity& target, const std::string& part, const std::string& locator, const Mat4& offset, bool translationOnly) {
    const Attachment attachment = resolveAttachment(target, part, locator);
    e.attachTo = target.id;
    e.attachBone = attachment.bone;
    e.attachPart = attachment.part;
    e.attachLocal = attachment.local * offset;
    e.attachTranslationOnly = translationOnly;
    e.attachOrient = Mat4{};
    e.attachEntityTurn = false;
    return true;
}

int World::SetPartVisible(Entity& e, const std::string& part, bool visible) {
    if (!m_level) return 0;
    const hp::Level& S = Scene();
    const uint32_t h = ape::HashName(part);
    int n = 0;
    for (Part& p : e.parts) {
        if (p.instance < 0) continue;
        bool match = false;
        for (int k = partSceneIndex(p), guard = 0; !match && k >= 0 && guard < 64; k = S.instances[size_t(k)].parent, ++guard)
            match = S.instances[size_t(k)].nameHash == h;
        // (a rigged prefab's parts hang on bones named like the prefab's nodes: the part under that bone)
        if (e.skeleton)
            for (int b = p.bone, guard = 0; !match && b >= 0 && size_t(b) < e.skeleton->bones.size() && guard < 64; ++guard) {
                match = ape::HashName(UnqualifiedBoneName(e.skeleton->bones[size_t(b)])) == h;
                b = size_t(b) < e.skeleton->parents.size() ? e.skeleton->parents[size_t(b)] : -1;
            }
        if (match) p.hidden = !visible, ++n;
    }
    if (n) applyEntity(e);
    return n;
}

// a part's scene record: its own instance's, else (a spawned entity's copy: sceneIndex -1) the template instance it was
// copied from, so the prefab's node names reach spawned entities too (England's INST_Safe1, an EntityChild of
// the airship INST_ENShipA1, found none of its dial gears)
int World::partSceneIndex(const Part& p) const {
    if (p.instance < 0 || !m_level) return -1;
    const int own = m_level->instances[size_t(p.instance)].sceneIndex;
    if (own >= 0 || p.templ < 0 || size_t(p.templ) >= m_level->instances.size()) return own;
    return m_level->instances[size_t(p.templ)].sceneIndex;
}

std::vector<int> World::PartsUnderNode(const Entity& e, const std::string& node, Mat4* nodeLocal, Mat4* parentLocal) const {
    std::vector<int> out;
    if (!m_level) return out;
    const hp::Level& S = Scene();
    const uint32_t h = ape::HashName(node);
    for (size_t i = 0; i < e.parts.size(); ++i) {
        const Part& p = e.parts[i];
        if (p.instance < 0) continue;
        const int own = partSceneIndex(p);
        int k = own;
        for (int guard = 0; k >= 0 && guard < 64 && S.instances[size_t(k)].nameHash != h; ++guard) k = S.instances[size_t(k)].parent;
        if (k < 0 || S.instances[size_t(k)].nameHash != h) continue;
        if (out.empty()) {
            // (the part's space: its local x its scene world inverted)
            const Mat4 toParts = p.local * InstanceWorld(S.instances[size_t(own)]).inverse();
            if (nodeLocal) *nodeLocal = toParts * InstanceWorld(S.instances[size_t(k)]);
            const int parent = S.instances[size_t(k)].parent;
            if (parentLocal) *parentLocal = parent >= 0 ? toParts * InstanceWorld(S.instances[size_t(parent)]) : toParts;
        }
        out.push_back(int(i));
    }
    return out;
}

void World::SetMaterialColour(const std::string& material, const uint8_t rgba[4]) {
    if (m_level) agl::SetMaterialColour(*m_level, ape::HashName(material), rgba);
}
bool World::SetPropTextureColour(uint32_t geometry, uint32_t texture, const uint8_t rgba[4]) {
    if (!m_level) return false;
    const hp::Level& scene = Scene();
    if (const auto it = scene.instanceByName.find(geometry); it != scene.instanceByName.end())
        geometry = scene.instances[size_t(it->second)].defHash;
    return agl::SetPropTextureColour(*m_level, geometry, texture, rgba);
}
void World::SetEmitRate(Entity& e, float rate) {
    for (const Part& p : e.parts)
        if (p.emitter >= 0) {
            agl::EmitterState& em = m_level->emitters[size_t(p.emitter)];
            em.rate = rate >= 0 ? rate : (em.def >= 0 ? m_level->emitterDefs[size_t(em.def)].rate : em.rate);
        }
}

namespace {

Vec3 subtract(const Vec3& a, const Vec3& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
Vec3 mix(const Vec3& a, const Vec3& b, float t) {
    return {std::lerp(a[0], b[0], t), std::lerp(a[1], b[1], t), std::lerp(a[2], b[2], t)};
}

Qs trailPose(Mat4 frame, const Vec3& pivot) {
    Qs pose;
    pose.t = frame.point(pivot);
    for (int axis = 0; axis < 3; ++axis) {
        const Vec3 column = col(frame, axis);
        pose.s[axis] = std::sqrt(dot(column, column));
        const Vec3 direction = norm(column);
        for (int row = 0; row < 3; ++row) frame.at(row, axis) = direction[row];
    }
    pose.r = quatOf(frame);
    return pose;
}

// FUN_002f27d0 interpolates each part's rotation about its pivot. For a
// sufficiently large turn, the authored hint may select the other arc.
float trailArc(const Qs& from, Qs& to, const Vec3& radial, const Vec3& hint) {
    float cosine = 0;
    for (int i = 0; i < 4; ++i) cosine += from.r[i] * to.r[i];
    if (cosine < 0) {
        for (float& component : to.r) component = -component;
        cosine = -cosine;
    }
    float angle = std::acos(std::min(cosine, 1.0f));
    constexpr float hintAngleMin = 0.7853981634f;   // FX.Trail.HintAngleMin = 45 degrees
    if (angle >= hintAngleMin && dot(hint, hint) > 0) {
        const Vec3 a = FromQs(from).dir(radial);
        const Vec3 b = FromQs(to).dir(radial);
        const Vec3 normal{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        if (dot(normal, hint) < 0) {
            angle = 3.1415926536f - angle;
            for (float& component : to.r) component = -component;
        }
    }
    return angle;
}

Vec3 sampleTrailEdge(const Qs& from, const Qs& to, float angle, float fraction, const Vec3& radial) {
    Qs pose = Lerp(from, to, fraction);
    if (angle > 1e-5f) {
        const float invSin = 1.0f / std::sin(angle);
        const float a = std::sin((1 - fraction) * angle) * invSin, b = std::sin(fraction * angle) * invSin;
        for (int i = 0; i < 4; ++i) pose.r[i] = from.r[i] * a + to.r[i] * b;
    }
    return FromQs(pose).point(radial);
}

Mat4 trailPart(const agl::Level& level, const Entity& entity, int bone, int part, const Mat4& locator) {
    Mat4 frame = renderTransform(entity);
    if (bone >= 0 && size_t(bone) < entity.model.size()) frame = frame * entity.model[bone];
    else if (part >= 0 && size_t(part) < entity.parts.size()) frame = level.instances[entity.parts[part].instance].world;
    return frame * locator;
}

} // namespace

void World::StartTrail(int entity, const ape::XmbNode& action) {
    constexpr size_t maxTrails = 96;   // FUN_002f5e00's effect-manager trail allocation
    const Entity* target = Get(entity);
    if (!m_level || !target || m_trails.size() >= maxTrails) return;

    auto trail = std::make_unique<Trail>();
    trail->entity = entity;
    const std::string partName = attr(action, "Part");
    const uint32_t partHash = ape::HashName(partName);
    const Entity* parent = target;
    if (!partName.empty())
        for (const auto& child : m_entities)
            if (child->attachTo == entity && child->entityChild &&
                (ape::HashName(child->name) == partHash || (child->def && ape::HashName(child->def->name) == partHash))) {
                parent = child.get();
                break;
            }
    trail->entity = parent->id;
    trail->anchor = renderTransform(*parent);

    // FUN_00079938 reads these fields into the arguments for FUN_002f0058.
    auto numeric = [&](uint32_t hash, float fallback) {
        float value = fallback;
        action.GetFloat(hash, &value, fallback);
        return std::isfinite(value) ? value : fallback;
    };
    const float rate = numeric(ape::HashName("FrameRate"), -1);
    constexpr float defaultRate = 180, maxAcceleration = 10;
    trail->interval = 1.0f / (rate > 0 ? rate : defaultRate);
    const float length = numeric(ape::HashName("Length"), 0.5f);
    trail->samples.resize(length < 0 ? 576 : size_t(std::clamp(length / trail->interval, 2.0f, 576.0f)));
    trail->remaining = numeric(ape::HashName("Lifetime"), 1.0f);
    if (trail->remaining < 0) trail->remaining = std::numeric_limits<float>::max();
    trail->detachAtEnd = trail->remaining < std::numeric_limits<float>::max() && trail->remaining <= length;
    trail->fade = std::clamp(numeric(ape::HashName("FadeTime"), 0.05f), 0.0f, trail->remaining);
    const float alphaSpeed = numeric(ape::HashName("AlphaSpeed"), 75);
    trail->distanceToAlpha = (alphaSpeed >= 1e-5f ? 1.0f / alphaSpeed : 1e6f) / trail->interval;
    const float acceleration = numeric(0xc1c61801u, -1);
    trail->maxStepChange = (acceleration < 0 ? maxAcceleration : acceleration) * trail->interval;
    trail->uvScale = numeric(0x0028c84au, 1);
    trail->texture = attr(action, "Texture");
    if (trail->texture.empty()) trail->texture = "#eb2f2138";
    trail->additive = ape::HashName(attr(action, "BlendMode")) == ape::HashName("additive");
    const uint8_t white[4] = {255, 255, 255, 255};
    action.GetColour(ape::HashName("Color"), trail->colour.data(), white);
    action.GetBool(ape::HashName("ObjSpace"), &trail->objectSpace, false);
    action.GetBool(0xcd7b5b32u, &trail->keepHidden, false);
    int32_t subdivisions = 1;
    action.GetInt(ape::HashName("Subdivisions"), &subdivisions, 1);
    trail->subdivisions = std::clamp(subdivisions, 1, 7);

    Trail::Sample initial;
    constexpr uint32_t parts[] = {0x03c725edu, 0x03c725eeu};
    constexpr uint32_t offsets[] = {0xce80b9feu, 0xce80b9ffu};
    constexpr uint32_t pivots[] = {0x8cb0b04fu, 0x8cb0b050u};
    constexpr uint32_t hints[] = {0x0418fa8au, 0x0418fa8bu};
    constexpr float zero[3]{};
    const Mat4 toSpace = trail->objectSpace ? trail->anchor.inverseAffine() : Mat4{};
    for (size_t i = 0; i < trail->edges.size(); ++i) {
        Trail::Edge& edge = trail->edges[i];
        const char* name = action.GetString(parts[i]);
        const uint32_t hash = name ? ape::HashName(name) : parent == target ? partHash : 0;
        if (parent->skeleton) edge.bone = findBone(*parent->skeleton, hash);
        if (edge.bone < 0 && hash)
            for (size_t j = 0; j < parent->parts.size(); ++j) {
                const Part& part = parent->parts[j];
                if (part.instance < 0) continue;
                const agl::InstanceState& instance = m_level->instances[part.instance];
                if (instance.nameHash == hash) {
                    edge.part = int(j);
                    break;
                }
                if (instance.model < 0) continue;
                const auto geom = Scene().geoms.find(m_level->models[instance.model].geomHash);
                if (geom == Scene().geoms.end()) continue;
                const auto& locators = geom->second.locators;
                const auto locator = std::find_if(locators.begin(), locators.end(), [hash](const hp::Record& l) {
                    return l.u("nameHash") == hash;
                });
                if (locator == locators.end()) continue;
                Qs local;
                local.t = locator->v3("pos");
                local.r = locator->v4("quat");
                if (parent->skeleton) edge.bone = findBone(*parent->skeleton, ape::HashName(locator->str("boneName")));
                if (edge.bone < 0) edge.part = int(j);
                edge.locator = FromQs(local);
                break;
            }
        action.GetVec3(offsets[i], edge.offset.data(), zero);
        action.GetVec3(pivots[i], edge.pivot.data(), zero);
        action.GetVec3(hints[i], edge.hint.data(), zero);
        const Mat4 frame = toSpace * trailPart(*m_level, *parent, edge.bone, edge.part, edge.locator);
        edge.previous = trailPose(frame, edge.pivot);
        initial.point[i] = frame.point(edge.offset);
    }
    trail->append(initial);
    ape::TraceCall("World_Trail", "%s %s", parent->name.c_str(), trail->texture.c_str());
    m_trails.push_back(std::move(trail));
}

void World::updateTrails(float dt) {
    dt = std::clamp(dt, 0.0f, 0.25f);
    for (const auto& owned : m_trails) {
        Trail& trail = *owned;
        const Entity* entity = Get(trail.entity);
        if (entity && !Runs(entity->id)) continue;
        const float count = (trail.carry + dt) / trail.interval;
        const size_t steps = size_t(std::min(count, 65536.0f));
        trail.carry = std::fmod(trail.carry + dt, trail.interval);
        if (trail.remaining <= 0) {
            trail.count -= std::min(steps, trail.count);
            continue;
        }

        if (entity && (entity->visible || trail.keepHidden)) trail.anchor = renderTransform(*entity);
        else if (trail.entity >= 0) {
            trail.detach();
            entity = nullptr;
        }
        if (!entity) {
            Trail::Sample pinned = trail.recent(0);
            pinned.alpha = {1, 1};
            for (size_t i = 0; i < std::min(steps, trail.samples.size()); ++i) trail.append(pinned);
            trail.detachedSteps += steps;
        } else {
            std::array<Qs, 2> current;
            std::array<Vec3, 2> radial;
            std::array<float, 2> angle;
            const Mat4 toSpace = trail.objectSpace ? trail.anchor.inverseAffine() : Mat4{};
            for (size_t i = 0; i < trail.edges.size(); ++i) {
                const Trail::Edge& edge = trail.edges[i];
                current[i] = trailPose(toSpace * trailPart(*m_level, *entity, edge.bone, edge.part, edge.locator), edge.pivot);
                radial[i] = subtract(edge.offset, edge.pivot);
                angle[i] = trailArc(edge.previous, current[i], radial[i], (toSpace * trail.anchor).dir(edge.hint));
            }
            for (size_t step = 1; step <= steps; ++step) {
                const float fraction = float(step) / float(steps);
                const float fade = trail.fade > 0 ? std::clamp((trail.remaining - dt * fraction) / trail.fade, 0.0f, 1.0f) : 1.0f;
                Trail::Sample sample;
                for (size_t i = 0; i < trail.edges.size(); ++i) {
                    Trail::Edge& edge = trail.edges[i];
                    sample.point[i] = sampleTrailEdge(edge.previous, current[i], angle[i], fraction, radial[i]);
                    const Vec3 delta = subtract(sample.point[i], trail.recent(0).point[i]);
                    const float speed = std::sqrt(dot(delta, delta));
                    edge.distance += std::clamp(speed - edge.distance, -trail.maxStepChange, trail.maxStepChange);
                    sample.alpha[i] = std::min(edge.distance * trail.distanceToAlpha, 1.0f) * fade;
                }
                trail.append(sample);
            }
            for (size_t i = 0; i < trail.edges.size(); ++i) trail.edges[i].previous = current[i];
        }
        trail.remaining -= dt;
        if (entity && trail.detachAtEnd && trail.remaining < 0) trail.detach();
    }
    std::erase_if(m_trails, [](const auto& trail) { return trail->count == 0; });
}

void World::drawTrails() {
    // FUN_002f3c60 draws one strip per subdivision with the same interpolated
    // colour and position across the ribbon. V follows the age of the sample.
    std::vector<agl::HudVertex> vertices;
    for (const auto& owned : m_trails) {
        const Trail& trail = *owned;
        if (trail.count < 2) continue;
        const float capacity = float(trail.samples.size());
        const float head = trail.remaining < 0 ? float(trail.count) / capacity : 1.0f;
        vertices.reserve(trail.count * 2);
        for (int strip = 0; strip < trail.subdivisions; ++strip) {
            vertices.clear();
            for (size_t sampleIndex = 0; sampleIndex < trail.count; ++sampleIndex) {
                const Trail::Sample& sample = trail.recent(sampleIndex);
                const float v = (float(sampleIndex) * trail.uvScale - float(trail.detachedSteps)) / capacity;
                const float taper = std::max(0.0f, head - float(sampleIndex) / (capacity - 1));
                for (int side = 0; side < 2; ++side) {
                    const float u = float(strip + side) / float(trail.subdivisions);
                    Vec3 point = mix(sample.point[1], sample.point[0], u);
                    if (trail.objectSpace) point = trail.anchor.point(point);
                    const float alpha = std::lerp(sample.alpha[1], sample.alpha[0], u) * taper * trail.colour[3];
                    vertices.push_back({point[0], point[1], point[2], u, v, trail.colour[0], trail.colour[1], trail.colour[2], uint8_t(alpha)});
                }
            }
            agl::WorldTrailStrip(*m_level, trail.texture, vertices.data(), int(vertices.size()), trail.additive);
        }
    }
}

void World::SetShade(Entity& e, int shade) {
    e.shade = std::clamp(shade, 0, 255);
    applyEntity(e);
}

int World::SetInstanceTreeVisible(const std::string& name, bool visible) {
    // the level's own instance by name (a placed one first) and everything parented under it
    const hp::Level& S = Scene();
    const uint32_t h = ape::HashName(name);
    int root = -1;
    for (size_t i = 0; i < S.instances.size(); ++i)
        if (S.instances[i].nameHash == h && (root < 0 || (S.instances[i].flags & 0x01))) root = int(i);
    if (root < 0) return 0;
    int n = 0;
    for (agl::InstanceState& in : m_level->instances) {
        for (int k = in.sceneIndex, guard = 0; k >= 0 && guard < 64; k = S.instances[size_t(k)].parent, ++guard)
            if (k == root) {
                in.visible = visible, ++n;
                break;
            }
    }
    return n;
}

bool World::StartCrossfade(Entity& e, const agl::CrossfadeSpec& spec, float from, float to, float duration, bool restore) {
    Entity::Crossfade c;
    c.spec = spec, c.from = from, c.to = to, c.duration = duration, c.restore = restore;
    std::optional<Entity::Crossfade> before = std::move(e.crossfade);
    e.crossfade = std::move(c);
    if (!applyCrossfade(e)) {
        e.crossfade = std::move(before);
        return false;
    }
    return true;
}

// (FUN_001295e8 each frame: alpha = from + (to - from) x min(1, time / duration); FUN_00070bb8 gives the attached
// objects (the entity's +0x154 attachments) the default cross-fade material too)
bool World::applyCrossfade(Entity& e) {
    if (!m_level || !e.crossfade) return false;
    const Entity::Crossfade& c = *e.crossfade;
    const float k = c.duration > 1e-5f ? std::min(1.0f, c.time / c.duration) : 1.0f;
    const float alpha = c.from + (c.to - c.from) * k;
    const bool done = k >= 1.0f;
    std::vector<Entity*> targets{&e};
    for (const auto& o : m_entities)
        if (o->attachTo == e.id && o.get() != &e) targets.push_back(o.get());
    bool ok = true;
    for (Entity* t : targets)
        for (const Part& p : t->parts) {
            if (p.instance < 0) continue;
            if (done && c.restore) agl::ClearInstanceCrossfade(*m_level, p.instance);
            else if (!agl::SetInstanceCrossfade(*m_level, p.instance, c.spec, alpha) && t == &e) ok = false;
        }
    return ok;
}

void World::SetAlpha(Entity& e, float alpha) {
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    if (alpha == e.alpha) return;
    e.alpha = alpha;
    applyEntity(e);
}

bool World::PlayAnim(Entity& e, const std::string& clipOrAnim, float speed, float blend, EndState end, bool extractMotion, float* duration) {
    std::string anim = clipOrAnim;
    bool inherited = false;
    const AnimSetClip* setClip = e.animSet ? e.animSet->Find(ape::HashName(clipOrAnim), &inherited) : nullptr;
    if (setClip && !setClip->anims.empty()) {
            const AnimSetClip& c = *setClip;
            // FUN_00381640: the weights' sum x the game RNG's [0, 1] -> the first animation whose running sum reaches it
            float total = 0;
            for (const auto& [n, w] : c.anims) total += float(w);
            const float at = c.random ? total * m_random.Unit() : 0;
            float sum = 0;
            anim = c.anims.back().first;
            for (const auto& [n, w] : c.anims) {
                sum += float(w);
                if (at <= sum) {
                    anim = n;
                    break;
                }
            }
            if (blend <= 0) blend = c.blendIn;
            if (end == EndState::Authored && c.loop) end = EndState::Loop;
            if (animSetClipSpeed && c.speed > 0) speed *= c.speed;
        }
    const AnimClip* clip = m_anims.Find(anim);
    if (!clip) {
        ape::Log("world: %s: no animation %s", e.name.c_str(), clipOrAnim.c_str());
        return false;
    }
    if (!dispatchAnimExit(e.id, e.setClip, e.setAnimHash)) return false;
    // (another skeleton's clip: an inherited one through the set's skeleton map, or any clip made for another skeleton
    // than this entity's when the set names a map)
    e.retargetFrom = nullptr;
    if (animSetInheritance && e.skeleton && e.animSet && !e.animSet->skelMap.empty() && !clip->skeletonName.empty())
        if (const hp::hk::Skeleton* src = m_anims.Skeleton(clip->skeletonName); src && src != e.skeleton && (inherited || src->name != e.skeleton->name))
            e.retargetFrom = src;
    if (e.animSet) {
        if (setClip && !setClip->events.empty()) e.setClip = setClip, e.setAnimHash = ape::HashName(anim);
        // an animation played by its own name (the vignettes' GamePlayAnim animation="FrontEnd_Exterior_Murray_Vignette_B"):
        // the AnimSet clip that plays it brings its AnimEvents (the vignettes' RPlaySndSFX: the cars, puddles, voices)
        if (!e.setClip)
            for (const auto& [h, c] : e.animSet->clips) {
                (void)h;
                if (c.events.empty()) continue;
                bool has = false;
                for (const auto& [n, w] : c.anims) has = has || ape::HashName(n) == ape::HashName(anim);
                if (has) {
                    e.setClip = &c, e.setAnimHash = ape::HashName(anim);
                    break;
                }
            }
    }
    e.animFresh = true;
    ape::TraceCall("World_PlayAnim", "%s %s %.3f", e.name.c_str(), clip->name.c_str(), speed);
    e.player.from = e.pose;
    e.player.Play(clip, speed, blend, end == EndState::Authored ? EndState::Hold : end, extractMotion);
    e.motionStart = clip->Motion(e.player.time);
    if (std::getenv("BENTLEY_ABS_MOTION")) {
        std::fprintf(stderr, "motion0 %s %s %.3f %.3f %.3f %.3f\n", e.name.c_str(), clip->name.c_str(), e.motionStart[0], e.motionStart[1], e.motionStart[2], e.motionStart[3]);
        if (*std::getenv("BENTLEY_ABS_MOTION") == '1') e.motionStart = {0, 0, 0, 0};
    }
    if (duration) *duration = clip->duration;
    return true;
}
void World::SetLayer(Entity& e, uint32_t layer, std::vector<float> rotAlpha, std::vector<float> transAlpha, bool additive, float alpha) {
    Entity::Layer* l = nullptr;
    for (Entity::Layer& x : e.layers)
        if (x.name == layer) l = &x;
    if (!l) l = &e.layers.emplace_back(), l->name = layer;
    l->rotAlpha = std::move(rotAlpha), l->transAlpha = std::move(transAlpha), l->additive = additive, l->alpha = alpha;
}

bool World::PlayLayer(Entity& e, uint32_t layer, const std::string& clipOrAnim, float speed, float blendIn, EndState end, float* duration) {
    const auto found = std::find_if(e.layers.begin(), e.layers.end(), [layer](const Entity::Layer& l) { return l.name == layer; });
    if (found == e.layers.end()) return false;
    const size_t index = size_t(found - e.layers.begin());
    std::string anim = clipOrAnim;
    const AnimSetClip* c = e.animSet ? e.animSet->Find(ape::HashName(clipOrAnim)) : nullptr;
    if (c && !c->anims.empty()) {
        anim = c->anims.front().first;
        if (end == EndState::Authored && c->loop) end = EndState::Loop;
        if (animSetClipSpeed && c->speed > 0) speed *= c->speed;
    }
    const AnimClip* clip = m_anims.Find(anim);
    if (!clip) {
        ape::Log("world: %s: no animation %s (layer)", e.name.c_str(), clipOrAnim.c_str());
        return false;
    }
    if (!dispatchAnimExit(e.id, found->setClip, found->setAnimHash)) return false;
    Entity::Layer* l = &e.layers[index];
    ape::TraceCall("World_PlayLayer", "%s %08x %s %.3f", e.name.c_str(), layer, clip->name.c_str(), speed);
    l->player.Play(clip, speed, 0, end == EndState::Authored ? EndState::Hold : end, false);
    l->setClip = c;
    l->retargetFrom = nullptr;
    if (animSetInheritance && e.skeleton && e.animSet && !e.animSet->skelMap.empty() && !clip->skeletonName.empty())
        if (const hp::hk::Skeleton* source = m_anims.Skeleton(clip->skeletonName); source && source != e.skeleton)
            l->retargetFrom = source;
    l->setAnimHash = ape::HashName(anim);
    l->animFresh = true;
    l->fadeIn = blendIn, l->stopping = false;
    if (blendIn <= 0) l->weight = 1;
    if (duration) *duration = clip->duration;
    return true;
}

void World::StopLayer(Entity& e, uint32_t layer, float blendOut) {
    const auto found = std::find_if(e.layers.begin(), e.layers.end(), [layer](const Entity::Layer& l) { return l.name == layer; });
    if (found == e.layers.end() || !found->player.clip) return;
    const size_t index = size_t(found - e.layers.begin());
    if (!dispatchAnimExit(e.id, found->setClip, found->setAnimHash)) return;
    Entity::Layer& l = e.layers[index];
    l.stopping = true, l.fadeOut = blendOut;
    if (blendOut <= 0) l.player.clip = nullptr, l.weight = 0;
}

void World::SetLayerIk(Entity& e, std::vector<Entity::LayerIk> solvers) { e.layerIk = std::move(solvers); }

const Entity::Layer* World::FindLayer(const Entity& e, uint32_t layer) const {
    for (const Entity::Layer& l : e.layers)
        if (l.name == layer) return &l;
    return nullptr;
}

void World::StopAnim(Entity& e) {
    // (h_f5c11b05 "StopAnim": the layer's animation stops; the pose stays)
    if (!dispatchAnimExit(e.id, e.setClip, e.setAnimHash)) return;
    if (e.player.clip && e.player.extractMotion) {
        // keep where the root motion took it
        e.base = e.world;
        e.player.extractMotion = false;
    }
    e.player.clip = nullptr;
}

// the skeleton's model transforms from the pose, the root motion, then the chains' bones as the solver left them
void World::poseModels(Entity& e) {
    auto localPose = [&](size_t bone) {
        Mat4 local = FromQs(e.pose[bone]);
        for (const Entity::BoneRotation& adjustment : e.boneRotations) {
            if (adjustment.bone != bone) continue;
            const Vec3 pivot = col(local, 3);
            local = adjustment.rotation * local;
            for (int axis = 0; axis < 3; ++axis) local.at(axis, 3) = pivot[size_t(axis)];
            break;
        }
        return local;
    };
    if (e.skeleton)
        for (size_t i = 0; i < e.pose.size(); ++i) {
            const int p = i < e.skeleton->parents.size() ? e.skeleton->parents[i] : -1;
            Mat4 local = localPose(i);
            for (const Entity::BoneRotation& r : e.boneModelRotations) {
                if (r.bone != i) continue;
                // (the model-space rotation in the parent's frame: P^-1 R P, about the joint's pivot)
                if (r.aboutPoint) {
                    // (the bone's model transform turned about the point, back into its parent's frame)
                    const Mat4 full = p >= 0 && size_t(p) < i ? e.model[size_t(p)] : Mat4{};
                    const Vec3 back{-r.point[0], -r.point[1], -r.point[2]};
                    local = full.inverse() * (Translate(r.point) * r.rotation * Translate(back) * (full * local));
                    continue;
                }
                Mat4 parent = p >= 0 && size_t(p) < i ? e.model[size_t(p)] : Mat4{};
                parent.at(0, 3) = parent.at(1, 3) = parent.at(2, 3) = 0;
                const Vec3 pivot = col(local, 3);
                local = parent.inverse() * r.rotation * parent * local;
                for (int axis = 0; axis < 3; ++axis) local.at(axis, 3) = pivot[size_t(axis)];
            }
            e.model[i] = p >= 0 && size_t(p) < i ? e.model[size_t(p)] * local : local;
        }
    for (size_t j = 0; j < e.geomBones.size(); ++j) e.geomModel[j] = e.BoneModel(e.geomBones[j].parent) * e.geomBones[j].rel;
    for (const Entity::Chain& c : e.chains) {
        if (!c.solved) continue;
        std::vector<char> moved(e.model.size(), 0);
        for (size_t k = 0; k < c.bones.size(); ++k) {
            e.BoneModel(c.bones[k]) = c.out[k];
            if (size_t(c.bones[k]) < moved.size()) moved[size_t(c.bones[k])] = 1;
        }
        if (!c.def->children) continue;   // (the other children keep the animation's transforms)
        for (size_t i = 0; i < e.model.size(); ++i) {
            const int p = i < e.skeleton->parents.size() ? e.skeleton->parents[i] : -1;
            if (p < 0 || !moved[size_t(p)] || moved[i]) continue;
            e.model[i] = e.model[size_t(p)] * localPose(i), moved[i] = 1;
        }
    }
    // root motion (ExtractMotion: the clip's extracted reference frame moves the entity)
    e.world = e.base;
    if (e.player.clip && e.player.extractMotion && !e.player.accumulateMotion) {
        const auto m = e.player.clip->Motion(e.player.time);
        e.world = e.base * Translate({m[0] - e.motionStart[0], m[1] - e.motionStart[1], m[2] - e.motionStart[2]}) * RotateY(m[3] - e.motionStart[3]);
    }
    if (e.postPose && e.skeleton) e.postPose(e);
}

static Mat4 extractedMotion(const AnimClip& clip, float time) {
    const auto frame = clip.Motion(time);
    return Translate({frame[0], frame[1], frame[2]}) * RotateY(frame[3]);
}

static void advanceRootMotion(Entity& e, float before, float dt) {
    const AnimPlayer& player = e.player;
    const AnimClip& clip = *player.clip;
    if (clip.motion.empty() || player.speed == 0) return;
    const float next = before + dt * player.speed;
    const int wraps = player.end == EndState::Loop && clip.duration > 0
        ? int(std::floor(next / clip.duration)) : 0;
    if (wraps == 0 && before == player.time) return;

    Mat4 delta = extractedMotion(clip, before).inverseAffine();
    if (wraps != 0) {
        const Mat4 start = extractedMotion(clip, wraps > 0 ? 0 : clip.duration);
        const Mat4 end = extractedMotion(clip, wraps > 0 ? clip.duration : 0);
        const Mat4 cycle = end * start.inverseAffine();
        for (int i = 0; i < std::abs(wraps); ++i) delta = delta * cycle;
    }
    e.base = e.base * delta * extractedMotion(clip, player.time);
}

void World::procAnim(Entity& e, float dt) {
    for (Entity::Chain& c : e.chains) c.solved = false;
    if (!e.skeleton || dt <= 0) return;
    poseModels(e);   // (the animation's this frame)
    const Mat4 E = ProcAnimAxesNormalized(e.world);   // (the job's copy of the instance matrix, 0x4375a8)
    // the entity's velocity (vf8c), from its motion
    const Vec3 pos = {e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
    const Vec3 vel = e.hasLastPos ? v3mul(v3sub(pos, e.lastPos), 1 / dt) : Vec3{0, 0, 0};
    e.lastPos = pos, e.hasLastPos = true;
    static const float cutSpeed = 40;   // EntityComp.ProcAnim.CutSpeed (0xe052d0)
    for (Entity::Chain& c : e.chains) {
        const ProcAnimDef& d = *c.def;
        if (c.made.empty()) {
            // (the game makes them with the component, from the pose object as the entity's Anim component left it:
            // here at the first update with a clip playing, or at once when the entity has no animations)
            if (!e.player.clip && e.animSet) continue;
            if (size_t(c.bones[0]) < e.model.size() && std::all_of(c.bones.begin(), c.bones.end(), [&](int b) { return size_t(b) < e.model.size(); }))
                ProcAnimMake(d, c, e.model, FromQs(e.pose[size_t(c.bones[0])]));
            else {   // (a mesh-only bone: its bind transform under its parent)
                std::vector<Mat4> all = e.model;
                all.insert(all.end(), e.geomModel.begin(), e.geomModel.end());
                const size_t b0 = size_t(c.bones[0]);
                ProcAnimMake(d, c, all, b0 < e.model.size() ? FromQs(e.pose[b0]) : e.geomBones[b0 - e.model.size()].rel);
            }
            static const bool dbg = std::getenv("BENTLEY_WORLD_PROCANIM") != nullptr;   // (the records, vs RPCS3's)
            if (dbg) {
                std::fprintf(stderr, "procanim %s %s (%08x) clip %s t %.3f:", e.name.c_str(), d.name.c_str(), ape::HashName(d.name), e.player.clip ? e.player.clip->name.c_str() : "-", e.player.time);
                for (float l : c.length) std::fprintf(stderr, " %.6f", l);
                std::fprintf(stderr, "\n");
            }
        }
        // 0x20b628: the root (the first bone's origin under its animated parent) and the point it aims away from
        const Mat4 parentModel = c.parent >= 0 ? e.BoneModel(c.parent) : Mat4{};
        const Mat4 parentWorld = e.world * parentModel;
        const Vec3 root = parentWorld.point({c.rootLocal.at(0, 3), c.rootLocal.at(1, 3), c.rootLocal.at(2, 3)});
        const Vec3 rest = parentWorld.dir({c.rootLocal.at(0, 0), c.rootLocal.at(1, 0), c.rootLocal.at(2, 0)});
        const Vec3 aim = v3add(root, v3mul(rest, 0.1f * (d.negX ? 1.0f : -1.0f)));
        if (dt >= 1e-5f && v3len(v3sub(root, c.lastRoot)) > cutSpeed * dt) c.cut = true;
        if (c.gravitySet) {
            ProcAnimDef g = d;
            g.gravity = c.gravity;
            ProcAnimStep(g, c, root, aim, vel, dt, E);
        } else
            ProcAnimStep(d, c, root, aim, vel, dt, E);   // the job (0xb78 / 0x20a180)
        ProcAnimBones(d, c, parentModel, E);
        c.solved = true;
    }
}

// every entity's instances get their own procedural motion (TAG2) channels, as the original registers each entity's
// render instance tree with ApeProceduralMatrixAnimMgr whatever the entity is: a placed instance at the level's load
// (FUN_0045f9bc -> FUN_00449d10 over every ApeGeomInstance), an entity's clone of its placed instance in its render
// setup (FUN_0009075c -> FUN_0046a92c), a spawned prefab's parts as they are made (FUN_0046ae34 -> FUN_0046a92c)
void World::registerMotion(Entity& e) {
    EnablePrefabMotion(e);
    if (!e.prefabMotion) applyEntity(e);
}
void World::EnablePrefabMotion(Entity& e) {
    if (!m_level || e.prefabMotion) return;
    const hp::Level& scene = Scene();
    std::map<int, const Part*> sceneParts;
    for (const Part& p : e.parts) {
        if (p.instance < 0) continue;
        const int source = p.templ >= 0 ? p.templ : p.instance;
        const int sceneIndex = m_level->instances[size_t(source)].sceneIndex;
        if (sceneIndex >= 0) sceneParts.emplace(sceneIndex, &p);
    }

    // FUN_0045ed70 registers the TAG2 channels for each placed instance.
    std::map<int, size_t> animated;
    auto motion = std::make_unique<Entity::PrefabMotion>();
    const auto start = [](agl::ProcAnim& anim) {
        for (auto& channel : anim.rot) channel.Restart(agl::FxRandom);
        for (auto& channel : anim.pos) channel.Restart(agl::FxRandom);
        anim.advance(0);
    };
    for (const auto& [index, part] : sceneParts) {
        const int source = part->templ >= 0 ? part->templ : part->instance;
        const int proc = m_level->instances[size_t(source)].procAnim;
        if (proc < 0) continue;
        agl::ProcAnim& anim = motion->parts.emplace_back(m_level->procAnims[size_t(proc)]);
        anim.instance = part->instance;
        anim.followers.clear();
        // The first registration evaluates a local pose before the entity's copy
        // is registered again by FUN_0009075c. That pose is the live motion's base.
        start(anim);
        anim.base = anim.local;
        start(anim);
        animated.emplace(index, motion->parts.size() - 1);
    }
    if (motion->parts.empty()) return;

    for (const auto& [index, part] : sceneParts) {
        int depth = 0;
        for (int parent = scene.instances[size_t(index)].parent; parent >= 0 && depth < 64; parent = scene.instances[size_t(parent)].parent, ++depth) {
            const auto found = animated.find(parent);
            if (found == animated.end()) continue;
            const Mat4 local = sceneParts.at(parent)->local.inverse() * part->local;
            motion->parts[found->second].followers.emplace_back(part->instance, local);
            break;
        }
    }
    static const bool logMotion = std::getenv("APE_LOG_PREFAB_MOTION") != nullptr;   // (developers: which entities move)
    if (logMotion) ape::Log("world: %s (%s) prefab motion, %zu parts", e.name.c_str(), e.def ? e.def->name.c_str() : "?", motion->parts.size());
    e.prefabMotion = std::move(motion);
    applyEntity(e);
}

void World::applyEntity(Entity& e, float dt) {
    poseModels(e);
    const float shade = float(e.shade) / 255.0f;
    const Mat4 renderWorld = renderTransform(e);
    for (const Part& p : e.parts) {
        Mat4 w = renderWorld;
        if (p.bone >= 0 && size_t(p.bone) < e.model.size() && p.skinBones.empty()) w = w * e.model[size_t(p.bone)] * e.invBind[size_t(p.bone)];
        if (p.light >= 0) {
            agl::LightState& l = m_level->lights[size_t(p.light)];
            const Mat4 lw = w * p.local;
            l.pos = {lw.at(0, 3), lw.at(1, 3), lw.at(2, 3)};
            std::array<float, 3> z{lw.at(0, 2), lw.at(1, 2), lw.at(2, 2)};
            const float n = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
            if (n > 0) l.dir = {z[0] / n, z[1] / n, z[2] / n};
            l.enabled = e.visible && !e.offscreenView;
            continue;
        }
        if (p.emitter >= 0) {
            agl::EmitterState& em = m_level->emitters[size_t(p.emitter)];
            em.world = w * p.local, em.visible = e.visible && e.alpha > 0 && !e.offscreenView;
            // (in the HUD's pass: the HUD camera's space; under a moving part: that part's instance, already placed)
            em.hud = e.hudPass;
            // (a mesh-particle emitter -- GeoParticle -- of an entity that only follows a FreezeEntity into the HUD's
            // pass is not drawn there: RPCS3 scN_rsxwin draws the muzzle rings STATICParticle_SShipMuzRingA before the
            // post chain, at one place behind the ship (they do not turn with the gun), faint (additive, a dark green
            // vertex colour) and covered by the ship over HACK COMPLETE's swirl; only the flash sprites follow the gun in
            // the HUD's pass. Ours, drawn at the turning gun 5 m from the camera, were the large green slabs)
            if (em.hud && e.hudFromAttach && em.def >= 0 && size_t(em.def) < m_level->emitterDefs.size() && m_level->emitterDefs[size_t(em.def)].objType == 1)
                em.visible = false, em.particles.clear();
            if (em.hud && !e.hudSpace) em.world = m_sceneToHud * em.world;
            if (p.parentPart >= 0 && size_t(p.parentPart) < e.parts.size() && e.parts[size_t(p.parentPart)].instance >= 0)
                em.world = m_level->instances[size_t(e.parts[size_t(p.parentPart)].instance)].world * p.local;
            static const bool dbg = std::getenv("BENTLEY_WORLD_EMITTERS") != nullptr;
            if (dbg && em.visible)
                std::fprintf(stderr, "entity emitter %s: %s bone %d entity (%.2f %.2f %.2f) local (%.2f %.2f %.2f) -> (%.2f %.2f %.2f)\n", e.def ? e.def->name.c_str() : "?",
                             em.name.c_str(), p.bone, e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3), p.local.at(0, 3), p.local.at(1, 3), p.local.at(2, 3),
                             em.world.at(0, 3), em.world.at(1, 3), em.world.at(2, 3));
            continue;
        }
        agl::InstanceState& in = m_level->instances[size_t(p.instance)];
        in.world = w * p.local;
        Mat4 motion;   // its template's procedural motion (spinning pickups, holograms: RENDER.md "Procedural motion")
        if (!e.prefabMotion) {
            if (p.templ >= 0 && agl::ProceduralMotion(*m_level, p.templ, motion)) in.world = in.world * motion;
            else if (p.ownMotion && agl::ProceduralMotion(*m_level, p.instance, motion)) in.world = in.world * motion;
        }
        in.visible = e.visible && e.alpha > 0 && !p.hidden;
        in.colour[3] = e.alpha;
        if (e.tinted) in.colour[0] = e.tint[0], in.colour[1] = e.tint[1], in.colour[2] = e.tint[2];
        if (e.outlineSet) std::copy(e.outline, e.outline + 4, in.celOutline), in.celOutlineOwn = e.outlineWidth;
        in.cubeScale[0] = in.cubeScale[1] = in.cubeScale[2] = shade;
        in.overlay = e.overlay;
        in.offscreenView = e.offscreenView;
        in.hudAccentLight = e.hudAccentLight;
        in.boundRadius = e.boundRadius;
        in.lightGroupOverride = e.lightGroupOverride;
        in.scaledHudLighting = e.scaledHudLighting;
        in.lightFromScene = e.hudPass && !e.hudSpace && e.hudSceneLit;
        if (in.lightFromScene) in.lightWorld = in.world;
        if (e.hudPass) {
            if (p.pass0 < 0) p.pass0 = in.renderPass;
            if (!e.hudSpace) in.world = m_sceneToHud * in.world;
            in.renderPass = agl::kHudRenderPass;
        } else if (p.pass0 >= 0) {
            in.renderPass = uint8_t(p.pass0), p.pass0 = -1;   // (back in the scene)
        }
    }
    if (e.prefabMotion) {
        for (agl::ProcAnim& a : e.prefabMotion->parts) {
            agl::InstanceState& in = m_level->instances[size_t(a.instance)];
            const Vec3 offset = v3sub(in.world.point({0, 0, 0}), m_level->lastEye);
            if (dt > 0 && (!m_level->eyeKnown || v3dot(offset, offset) <= a.cullDist * a.cullDist))
                a.advance(std::min(dt, 0.25f));
            in.world = in.world * a.base * a.local;
            for (const auto& [child, local] : a.followers)
                m_level->instances[size_t(child)].world = in.world * local;
        }
    }
    // the skinning palettes (3 rows x 4 per GeomDef bone)
    for (const Part& p : e.parts) {
        if (p.skinBones.empty() || p.instance < 0) continue;
        std::vector<float> rows(p.skinBones.size() * 12);
        for (size_t i = 0; i < p.skinBones.size(); ++i) {
            const int b = p.skinBones[i];
            const Mat4 m = b >= 0 && size_t(b) < e.model.size() + e.geomModel.size() ? e.BoneModel(b) * p.skinInvBind[i] : Mat4{};
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) rows[i * 12 + size_t(r * 4 + c)] = m.at(r, c);
        }
        setBonesImpl(*m_level, p.instance, rows.data(), int(p.skinBones.size()), 0);
        // (the frustum box follows the pose: FUN_00449540 moves the instance's bounding sphere by the root offset through
        // the instance's rotation, FUN_004440a0 grows the box's half extents by that offset's largest component. The
        // offset is the float triple at +0x30 of the skin's sampled local pose (skin +0x20 -> +4: an hkQsTransform
        // array, 0x30 bytes each), i.e. bone 1's local translation -- the characters' Root under Root_Localizer, which
        // carries the clips' travel: Alter Ego's intro Start flies Bentley in ~13 m from his entity, RPCS3 draws him;
        // the model matrices FUN_00449014 builds are the 0x40-strided array at skin +0x28, read only by the other path).
        // Sly 4 only grows: its draw record (FUN_00579cd0) copies the ApeObj's sphere centre (+0xf0) unmoved into +0x40
        // and adds the same rotated offset's largest component to the half extents at +0x50; nothing moves the centre.
        // Bone 1 there is often a prop bone (Sly's GearA, ~13.5 m below him in the pole flashback), so the moved box
        // culled Sly out of his own cutscenes 
        if (!e.model.empty()) {
            agl::InstanceState& in = m_level->instances[size_t(p.instance)];
            const Vec3 r = e.pose.size() > 1 ? Vec3{e.pose[1].t[0], e.pose[1].t[1], e.pose[1].t[2]} : Vec3{0, 0, 0};
            float grow = -1e30f;
            for (int k = 0; k < 3; ++k) {
                const float shift = in.world.at(k, 0) * r[0] + in.world.at(k, 1) * r[1] + in.world.at(k, 2) * r[2];
                in.skinShift[size_t(k)] = skinBoxFollowsPose ? shift : 0.0f;
                grow = std::max(grow, shift);
            }
            in.skinCull = true, in.skinGrow = grow;
        }
    }
    // the eye controller (ProcEyes, FUN_0020c4d8): the eye material's projector words from the bones' model transforms,
    // positions relative to the root bone's: words 3-5 the control bone, 6-8 the eyeball, 9-11 the eyeball's y axis
    // (the iris projector: from, to, up), 12-14 / 15-17 / 18-20 the same for the lid bones; 0-2 the iris frames, the
    // fov, the frame (1), 21-23 near 0.1, far 2, aspect 1, 24 / 25 the lids' blink offsets (the blink timer in Update),
    // 26 / 27 the lids' angles (the clips' float tracks), 28-31 the pivots (RPCS3's arcade: the same layout and values)
    for (const Entity::Eye& eye : e.eyes) {
        auto pos = [&](int b) -> std::array<float, 3> {
            if (b < 0 || size_t(b) >= e.model.size() || e.model.empty()) return {0, 0, 0};
            const Mat4& m = e.model[size_t(b)];
            const Mat4& r = e.model[0];
            return {m.at(0, 3) - r.at(0, 3), m.at(1, 3) - r.at(1, 3), m.at(2, 3) - r.at(2, 3)};
        };
        auto yAxis = [&](int b) -> std::array<float, 3> {
            if (b < 0 || size_t(b) >= e.model.size()) return {0, 1, 0};
            const Mat4& m = e.model[size_t(b)];
            return {m.at(0, 1), m.at(1, 1), m.at(2, 1)};
        };
        float w[32] = {eye.words01[0], eye.words01[1] * 3.14159265f / 180.0f, 1};   // (the fov: degrees in MTLH)
        auto put = [&](int at, const std::array<float, 3>& v) { w[at] = v[0], w[at + 1] = v[1], w[at + 2] = v[2]; };
        const int lid = eye.bones[2] >= 0 ? eye.bones[2] : eye.bones[0], lidCtl = eye.bones[3] >= 0 ? eye.bones[3] : eye.bones[1];
        put(3, pos(eye.bones[1])), put(6, pos(eye.bones[0])), put(9, yAxis(eye.bones[0]));
        put(12, pos(lidCtl)), put(15, pos(lid)), put(18, yAxis(lid));
        w[21] = 0.1f, w[22] = 2, w[23] = 1;
        w[24] = eye.words24[0], w[25] = eye.words24[1], w[26] = eye.upperAngle, w[27] = eye.lowerAngle;
        for (int k = 0; k < 4; ++k) w[28 + k] = eye.def->pivots[k];
        agl::SetMaterialWords(*m_level, eye.instance, eye.material, w, 32);
        const Mat4& root = e.model[0];
        m_level->instances[size_t(eye.instance)].wordsOrigin = {root.at(0, 3), root.at(1, 3), root.at(2, 3)};
    }
}

// ---------------------------------------------------------------- the camera
bool World::PlayCamera(const std::string& anim, float speed, float blend, EndState end) {
    const AnimClip* clip = m_anims.Find(anim);
    if (!clip) {
        ape::Log("world: no camera animation %s", anim.c_str());
        return false;
    }
    ape::TraceCall("World_PlayCamera", "%s %.3f (%.3f s)", clip->name.c_str(), speed, clip->duration);
    m_camera.anim.Play(clip, speed, blend, end == EndState::Loop ? EndState::Loop : EndState::Hold, false);
    m_camera.animDone = false;
    updateCamera(0, 0, 0);
    return true;
}
void World::SetStaticCamera(const Mat4& world, float fovY) {
    m_camera.anim = AnimPlayer{};
    m_camera.stack.clear();
    m_camera.animWorld = m_camera.world = world;
    m_camera.animFov = m_camera.fov = fovY;
    m_camera.animDone = true;
}
void World::PushCamera(const CameraRig::Pushed& p, float ease) {
    m_camera.stack.push_back(p);
    m_camera.stack.back().from = m_camera.animWorld;
    m_camera.easingOut = false;
    m_camera.easeTime = std::max(0.0f, ease);
    m_camera.ease = ease > 0 ? 0.0f : 1.0f;
}
void World::PopCamera(float easeTime) {
    if (m_camera.stack.empty()) return;
    m_camera.easingOut = true;
    m_camera.easeTime = std::max(0.0f, easeTime);
    if (easeTime <= 0) m_camera.stack.pop_back(), m_camera.ease = 0, m_camera.easingOut = false;
}

void World::updateCamera(float dt, float sx, float sy) {
    CameraRig& c = m_camera;
    // the animated camera: the "Camera" bone under its export root
    if (const AnimClip* clip = c.anim.clip) {
        const bool ended = c.anim.Advance(dt);
        std::vector<Qs> tracks;
        std::vector<float> floats;
        clip->Sample(c.anim.time, tracks, &floats);
        // (root, camera: a chain) under the clip's extracted motion, as an entity's clip moves it (from the clip's
        // start: e.base * the motion's translation and yaw since frame 0, World::poseModels). The camera clips' export
        // root (Camera_ExportRoot) carries the motion extraction's remainder: the reference frame holds a yaw of
        // ~1/1024 rad and the root track the opposite, each with its own quantization steps (THREECOMP48 on the root:
        // 4 steps at Shot06's 0.13 s / 0.3 s). Alone, the root track's steps turn a camera 160 m from the export
        // origin by centimetres for a frame (IGC_End's rooftop and van shots shook in ours; RPCS3 ref/jit: still);
        // with the motion they cancel to the quantization's remainder
        const auto m = cameraClipMotion ? clip->Motion(c.anim.time) : std::array<float, 4>{}, m0 = cameraClipMotion ? clip->Motion(0) : std::array<float, 4>{};
        Mat4 w = Translate({m[0] - m0[0], m[1] - m0[1], m[2] - m0[2]}) * RotateY(m[3] - m0[3]);
        for (size_t i = 0; i < tracks.size(); ++i) w = w * FromQs(tracks[i]);
        if (const Entity* p = c.parent >= 0 ? Get(c.parent) : nullptr) w = p->world * w;
        c.animWorld = w;
        const float fov = clip->Float(floats, "FOV", 0);
        if (fov > 1) c.animFov = fov;
        if (ended && !c.animDone) {
            c.animDone = true;
            if (onCameraDone) onCameraDone();
        }
    }
    Mat4 out = c.animWorld;
    if (!c.stack.empty()) {
        CameraRig::Pushed& p = c.stack.back();
        const auto [orbitX, orbitY] = p.mouseOrbit.Apply(mouseState(), sx, sy);
        // The stick or a left-button drag turns within the authored ranges and speeds.
        p.yaw = std::clamp(p.yaw - orbitX * p.horizSpeed * dt, -p.horizRange, p.horizRange);
        // (stick up = ly 0 = sy < 0 turns the camera to look up, as RPCS3 does: routes/arcade_ceiling.json; it was inverted)
        p.pitch = std::clamp(p.pitch - orbitY * p.vertSpeed * dt, -p.vertRange, p.vertRange);
        // the shot the camera had when pushed (measured in RPCS3: Bentley's Arcade's CloseUp shot is the end of the
        // camera's clip, within 0.16 units), turned about the target: yaw about +y, pitch about the camera's x
        const float yr = p.yaw * 3.14159265f / 180, pr = p.pitch * 3.14159265f / 180;
        const Vec3 ax = norm(col(p.from, 0));
        const float pc = std::cos(pr), ps = std::sin(pr);
        Mat4 pitch;   // Rodrigues about ax
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                pitch.at(i, j) = (i == j ? pc : 0) + (1 - pc) * ax[size_t(i)] * ax[size_t(j)] +
                                 ps * (i == 0 ? (j == 1 ? -ax[2] : j == 2 ? ax[1] : 0) : i == 1 ? (j == 0 ? ax[2] : j == 2 ? -ax[0] : 0) : (j == 0 ? -ax[1] : j == 1 ? ax[0] : 0));
        const Mat4 pushed = Translate(p.target) * RotateY(yr) * pitch * Translate(mul(p.target, -1)) * p.from;
        if (c.easeTime > 0) c.ease = std::clamp(c.ease + (c.easingOut ? -dt : dt) / c.easeTime, 0.0f, 1.0f);
        else c.ease = c.easingOut ? 0.0f : 1.0f;
        out = blendCamera(c.animWorld, pushed, smooth(c.ease));
        if (c.easingOut && c.ease <= 0) c.stack.pop_back(), c.easingOut = false;
    }
    c.world = out;
    c.fov = c.animFov;
}

agl::View World::View(float aspect) const {
    agl::View v;
    v.view = m_camera.world.inverse();
    v.fovY = m_camera.fov;
    v.nearZ = m_camera.nearZ, v.farZ = m_camera.farZ;
    v.aspect = aspect;
    return v;
}

// ---------------------------------------------------------------- the frame
bool World::Runs(int id) {
    if (!m_frozen) return true;
    for (int depth = 0; id >= 0 && depth < 16; ++depth) {
        if (std::find(m_freezeRun.begin(), m_freezeRun.end(), id) != m_freezeRun.end()) return true;
        const Entity* e = Get(id);
        id = e ? e->attachTo : -1;
    }
    return false;
}

bool World::StartPendingLifetime(int id) {
    Entity* le = Get(id);
    if (!le || !le->lifetimePending) return le != nullptr;
    le->lifetimePending = false;
    ape::Director* lifetime = startLifetime(*le);
    if (Get(id) != le) return false;
    le->lifetime = lifetime;
    if (lifetime && !le->pendingLifetimeState.empty()) {
        applyPendingLifetimeState(*le);
        if (Get(id) != le) return false;
    }
    return true;
}

bool World::dispatchAnimExit(int id, const AnimSetClip*& setClip, uint32_t animHash) {
    // FUN_00254564 dispatches mode 5 for the outgoing clip before its replacement (FUN_002775a8).
    const AnimSetClip* outgoing = std::exchange(setClip, nullptr);
    if (!outgoing) return true;
    for (const AnimSetClip::Event& ev : outgoing->events) {
        if (ev.timing != AnimSetClip::Event::Timing::Exit || (ev.animHash && ev.animHash != animHash)) continue;
        animEvent(id, ev.node);
        if (!Get(id)) return false;
    }
    return true;
}

bool World::dispatchAnimEvents(size_t entityIndex, const AnimSetClip& setClip, uint32_t animHash,
                               const AnimPlayer& player, float before, float previousLoopOffset, bool fresh) {
    const int id = m_entities[entityIndex]->id;
    const float after = player.time;
    const float duration = player.clip->duration;
    const bool forward = player.speed >= 0;
    const float elapsedBefore = before + previousLoopOffset;
    const float elapsedAfter = after + player.loopOffset;
    const auto [elapsedStart, elapsedEnd] = std::minmax(elapsedBefore, elapsedAfter);
    for (const AnimSetClip::Event& ev : setClip.events) {
        using Timing = AnimSetClip::Event::Timing;
        if (ev.timing == Timing::Exit || (ev.animHash && ev.animHash != animHash)) continue;
        bool hit;
        if (ev.timing == Timing::ElapsedTime) {
            // FUN_00299050 checks mode 3 against time including completed loops.
            hit = ev.at >= elapsedStart && ev.at < elapsedEnd;
        } else {
            const float at = ev.timing == Timing::Percentage ? ev.at / 100.0f * duration : ev.at;
            const bool from = fresh ? at >= before : at > before;
            hit = forward
                ? (after >= before ? from && at <= after : from || at <= after)
                : (after <= before ? at < before && at >= after : at < before || at >= after);
        }
        if (hit) {
            animEvent(id, ev.node);
            if (entityIndex >= m_entities.size() || m_entities[entityIndex]->id != id) return false;
        }
    }
    return true;
}

void World::Update(float dt, float sx, float sy, const Vec3* listenerTarget) {
    if (!m_level) return;
    std::vector<int> expired;
    auto running = [this](int id) { return Runs(id); };
    for (size_t i = 0; i < m_entities.size(); ++i) {
        if (!running(m_entities[i]->id)) continue;   // (a freeze screen: held)
        if (m_entities[i]->lifetimePending) {
            Entity* le = m_entities[i].get();
            if (!StartPendingLifetime(le->id) || i >= m_entities.size() || m_entities[i].get() != le) continue;   // the script may remove the entity
        }
        Entity& e = *m_entities[i];
        if (e.crossfade && e.crossfade->time < e.crossfade->duration) {
            e.crossfade->time += dt;
            applyCrossfade(e);
            if (e.crossfade->time >= e.crossfade->duration && e.crossfade->restore) e.crossfade.reset();
        }
        if (e.lifeRemaining >= 0 && (e.lifeRemaining -= dt) <= 0) {
            ape::TraceCall("World_Expire", "%s @%d", e.name.c_str(), frameNumber());
            expired.push_back(e.id);
        }
        if (e.player.clip) {
            const float before = e.player.time;
            const float previousLoopOffset = e.player.loopOffset;
            const AnimClip* playing = e.player.clip;
            const bool wasDone = e.player.done;
            e.player.Advance(dt);
            if (!wasDone && e.player.extractMotion && e.player.accumulateMotion)
                advanceRootMotion(e, before, dt);
            if (e.setClip && !wasDone && e.player.clip == playing && playing->duration > 0 &&
                !dispatchAnimEvents(i, *e.setClip, e.setAnimHash, e.player, before, previousLoopOffset, e.animFresh))
                continue;
            e.animFresh = false;
            if (e.skeleton) {
                // Advance the layers before sampling the pose. Their events can remove the owner.
                bool removed = false;
                for (size_t layer = 0; layer < e.layers.size(); ++layer) {
                    Entity::Layer& l = e.layers[layer];
                    const AnimClip* clip = l.player.clip;
                    if (!clip) continue;
                    const float prev = l.player.time;
                    const float layerLoopOffset = l.player.loopOffset;
                    const bool events = l.setClip && !l.stopping && !l.player.done && clip->duration > 0;
                    l.player.Advance(dt);
                    const bool layerFresh = l.animFresh;
                    l.animFresh = false;
                    if (events && !dispatchAnimEvents(i, *l.setClip, l.setAnimHash, l.player, prev, layerLoopOffset, layerFresh)) {
                        removed = true;
                        break;
                    }
                }
                if (removed) continue;
                std::vector<Qs> tracks;
                std::vector<float> floats;
                e.player.clip->Sample(e.player.time, tracks, e.eyes.empty() ? nullptr : &floats);
                // the clip's float tracks reach the eye controller by name (0x20ce08: "<eye Name>_<channel>"):
                // _UpperLid_Blink / _LowerLid_Blink the lids' values while the eye does not blink by itself,
                // _UpperLid_Angle / _LowerLid_Angle the lids' angles in degrees
                const auto& slots = e.player.clip->floatSlots;
                for (size_t k = 0; k < floats.size() && k < slots.size(); ++k) {
                    const size_t us = slots[k].find('_');
                    if (us == std::string::npos) continue;
                    const uint32_t eyeName = ape::HashName(slots[k].substr(0, us)), ch = ape::HashName(slots[k].substr(us));
                    for (Entity::Eye& eye : e.eyes) {
                        if (eye.def->name != eyeName) continue;
                        const bool auto_ = eye.def->blink;   // (+0x20 != 0: the blink values are the timer's)
                        if (ch == 0xff411741u) { if (!auto_) eye.upperBlink = floats[k]; }
                        else if (ch == 0x55cd7fc2u) { if (!auto_) eye.lowerBlink = floats[k]; }
                        else if (ch == 0xff33e0b8u) eye.upperAngle = floats[k] * 0.017453292f;
                        else if (ch == 0x55c04939u) eye.lowerAngle = floats[k] * 0.017453292f;
                        break;
                    }
                }
                std::vector<Qs> pose = e.skeleton->reference;
                const SkeletonMapper* mapper = nullptr;
                if (e.retargetFrom)
                    for (const SkeletonMapper& sm : skeletonMappers)
                        if (sm.skeletonA == e.retargetFrom->name && sm.skeletonB == e.skeleton->name && !sm.simple.empty()) mapper = &sm;
                if (mapper) {
                    // (the game's map: the clip sampled on its own skeleton, then mapped)
                    std::vector<Qs> srcPose = e.retargetFrom->reference;
                    const std::vector<int>& bones = e.player.clip->BoneMap(*e.retargetFrom);
                    for (size_t t = 0; t < tracks.size() && t < bones.size(); ++t) {
                        const int b = bones[t];
                        if (b >= 0 && size_t(b) < srcPose.size()) srcPose[size_t(b)] = tracks[t];
                    }
                    mapPose(*mapper, *e.retargetFrom, *e.skeleton, srcPose, pose);
                } else {
                    const std::vector<int>& bones = e.player.clip->BoneMap(*e.skeleton);   // (by name, once per skeleton)
                    for (size_t t = 0; t < tracks.size() && t < bones.size(); ++t) {
                        const int b = bones[t];
                        if (b >= 0 && size_t(b) < pose.size()) pose[size_t(b)] = tracks[t];
                    }
                    if (e.retargetFrom) retarget(*e.retargetFrom, *e.skeleton, pose);
                }
                if (e.player.blend > 0 && e.player.blendTime < e.player.blend && e.player.from.size() == pose.size()) {
                    const float k = e.player.blendTime / e.player.blend;
                    for (size_t b = 0; b < pose.size(); ++b) pose[b] = Lerp(e.player.from[b], pose[b], k);
                }
                // the reference for the IK component's "layer" solvers: the AnimTree's first node, the base
                // pose before the layers (FUN_0034cc34 with the name hash 0)
                std::vector<Qs> refModel;
                bool layered = false;
                for (const Entity::Layer& l : e.layers) layered = layered || l.player.clip;
                if (!e.layerIk.empty() && layered) modelPose(*e.skeleton, pose, refModel);
                // the AnimTree's layers over the base pose (Entity::Layer)
                for (Entity::Layer& l : e.layers) {
                    if (!l.player.clip) continue;
                    if (l.stopping) l.weight = l.fadeOut > 0 ? std::max(0.0f, l.weight - dt / l.fadeOut) : 0;
                    else l.weight = l.fadeIn > 0 ? std::min(1.0f, l.weight + dt / l.fadeIn) : 1;
                    if (l.stopping && l.weight <= 0) {
                        l.player.clip = nullptr;
                        continue;
                    }
                    std::vector<Qs> tracks;
                    l.player.clip->Sample(l.player.time, tracks);
                    const float w = l.weight * l.alpha;
                    auto blendBone = [&](size_t bone, Qs target) {
                        const float ra = w * (bone < l.rotAlpha.size() ? l.rotAlpha[bone] : 1.0f);
                        const float ta = w * (bone < l.transAlpha.size() ? l.transAlpha[bone] : 1.0f);
                        const Qs& base = pose[bone];
                        if (l.additive) {
                            const Qs delta = target;
                            target = base;
                            target.r = qmul(base.r, delta.r);
                            for (size_t k = 0; k < 3; ++k) target.t[k] += delta.t[k];
                        }
                        Qs blended = Lerp(base, target, ra);
                        blended.t = Lerp(base, target, ta).t;
                        pose[bone] = blended;
                    };
                    const SkeletonMapper* layerMap = nullptr;
                    if (l.retargetFrom)
                        for (const SkeletonMapper& candidate : skeletonMappers)
                            if (candidate.skeletonA == l.retargetFrom->name &&
                                candidate.skeletonB == e.skeleton->name && !candidate.simple.empty()) {
                                layerMap = &candidate;
                                break;
                            }
                    if (layerMap) {
                        // An inherited layer has its own source skeleton, independent of the base clip.
                        const auto& src = *l.retargetFrom;
                        std::vector<Qs> source = src.reference;
                        std::vector<bool> animated(source.size());
                        const auto& bones = l.player.clip->BoneMap(src);
                        for (size_t t = 0; t < tracks.size() && t < bones.size(); ++t) {
                            const int b = bones[t];
                            if (b < 0 || size_t(b) >= source.size()) continue;
                            source[b] = tracks[t];
                            animated[b] = true;
                        }
                        std::vector<Qs> mapped = e.skeleton->reference;
                        mapPose(*layerMap, src, *e.skeleton, source, mapped);
                        const auto& srcOf = mapperIndex(*layerMap, src, *e.skeleton).srcOf;
                        for (size_t b = 0; b < mapped.size() && b < srcOf.size() && b < pose.size(); ++b) {
                            const int a = srcOf[b];
                            if (a >= 0 && size_t(a) < animated.size() && animated[a]) blendBone(b, mapped[b]);
                        }
                    } else {
                        const auto& bones = l.player.clip->BoneMap(*e.skeleton);
                        if (l.retargetFrom) {
                            std::vector<Qs> mapped = e.skeleton->reference;
                            for (size_t t = 0; t < tracks.size() && t < bones.size(); ++t)
                                if (bones[t] >= 0 && size_t(bones[t]) < mapped.size()) mapped[bones[t]] = tracks[t];
                            retarget(*l.retargetFrom, *e.skeleton, mapped);
                            for (size_t t = 0; t < tracks.size() && t < bones.size(); ++t)
                                if (bones[t] >= 0 && size_t(bones[t]) < mapped.size()) blendBone(bones[t], mapped[bones[t]]);
                        } else {
                            for (size_t t = 0; t < tracks.size() && t < bones.size(); ++t)
                                if (bones[t] >= 0 && size_t(bones[t]) < pose.size()) blendBone(bones[t], tracks[t]);
                        }
                    }
                }
                // the "layer" two-joint solvers (FUN_0034d1a8): each one's weight approaches its gain at
                // Animation.IK.TwoJointSolver.Interp (FUN_004a8458's 60 Hz step), then, with a weight, the solve
                for (Entity::LayerIk& ik : e.layerIk) {
                    const float k = 1.0f - std::pow(std::clamp(1.0f - ik.interp, 0.0f, 1.0f), std::max(dt, 0.0f) * 60.0f);
                    ik.weight = std::clamp(ik.weight + (ik.gain - ik.weight) * k, 0.0f, 1.0f);
                    if (ik.weight > 0 && !refModel.empty() && ik.layer == 0) solveLayerIk(*e.skeleton, pose, refModel, ik);
                }
                e.pose = std::move(pose);
            }
        }
        // the eye controller's blink (0x20c4d8): wait a random BlinkRateMin..Max (the game's RNG; with the
        // ProcEyes' sync the later eyes take the first eye's wait and duration), then the lids' blink values run
        // 0 -> 0.5 over the duration and snap open; the next wait is drawn the frame after
        for (size_t k = 0; k < e.eyes.size(); ++k) {
            Entity::Eye& eye = e.eyes[k];
            const Entity::Eye& first = e.eyes[0];
            eye.words24[0] = eye.upperBlink, eye.words24[1] = eye.lowerBlink;
            if (!eye.def->blink) continue;
            const bool synced = k > 0 && eye.def->syncFirst;
            if (eye.wait <= 0)
                eye.wait = synced ? first.wait : eye.def->rateMin + (eye.def->rateMax - eye.def->rateMin) * m_random.Unit();
            if (eye.waited < eye.wait) eye.waited += dt;
            const float duration = synced ? first.def->duration : eye.def->duration;
            if (eye.waited < eye.wait || duration < eye.blinkTime) {
                if (eye.wait <= eye.waited) eye.blinkTime = eye.waited = eye.wait = 0;
            } else {
                eye.blinkTime += dt;
                const float v = eye.blinkTime / duration * 0.5f;
                eye.words24[0] = eye.words24[1] = v - 0.5f < 0 ? v : 0.5f;
            }
        }
        if (!e.chains.empty()) {
            if (e.visible) procAnim(e, dt);
            else
                for (Entity::Chain& c : e.chains) c.solved = false;   // (the job is not queued: the animation's pose)
        }
        applyEntity(e, dt);
    }
    for (int id : expired) Remove(id);
    // the attached entities (AttachObject), after the entities they follow
    for (auto& up : m_entities) {
        Entity& e = *up;
        if (e.attachTo < 0) continue;
        if (!running(e.id) && !running(e.attachTo)) continue;
        Entity* t = Get(e.attachTo);
        if (!t) {
            e.attachTo = -1;
            if (e.hudFromAttach) e.hudPass = e.hudSpace = e.hudSceneLit = e.hudFromAttach = false;
            continue;
        }
        Mat4 frame = attachmentFrame(*t, e.attachBone, e.attachPart);
        if (e.attachEntityTurn) {
            const Mat4 own = renderTransform(*t);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) frame.at(r, c) = own.at(r, c);
        }
        Mat4 placed = frame * e.attachLocal;
        if (e.attachTranslationOnly) {
            // (TranslationOnly: the locator / offset point's position on the target, the offset's own turn, none of
            // the target's)
            Mat4 turn = e.attachLocal;
            turn.at(0, 3) = turn.at(1, 3) = turn.at(2, 3) = 0;
            placed = Translate({placed.at(0, 3), placed.at(1, 3), placed.at(2, 3)}) * turn;
        }
        e.base = e.world = placed * e.attachOrient;
        if (t->hudPass && !e.hudPass) {
            e.hudPass = e.hudFromAttach = true;
            e.hudSpace = t->hudSpace, e.hudSceneLit = t->hudSceneLit;
        } else if (e.hudFromAttach && !t->hudPass) {
            e.hudPass = e.hudSpace = e.hudSceneLit = e.hudFromAttach = false;
        } else if (e.hudFromAttach) {
            e.hudSpace = t->hudSpace, e.hudSceneLit = t->hudSceneLit;
        }
        applyEntity(e);
    }
    updateTrails(dt);
    updateCamera(dt, sx, sy);
    updateHudMarkers();
    agl::Advance(*m_level, dt);   // the materials' UV animations and the emitters' particles (RENDER.md)
    afterAdvance(listenerTarget);
}

void World::Draw(int width, int height) {
    if (!m_level) return;
    agl::BeginFrame(width, height);
    agl::View v = View(float(width) / float(std::max(1, height)));
    // (debug: BENTLEY_CAMERA_EYES=ENTITY,DIST: the camera DIST m in front of that entity's first eye, looking at it)
    if (const char* ce = std::getenv("BENTLEY_CAMERA_EYES")) {
        const std::string spec = ce;
        const size_t comma = spec.find(',');
        const float dist = comma == std::string::npos ? 0.6f : float(std::atof(spec.c_str() + comma + 1));
        for (const auto& e : m_entities)
            if (!e->eyes.empty() && e->name.find(spec.substr(0, comma)) != std::string::npos && e->eyes[0].bones[0] >= 0) {
                const Mat4& b = e->model[size_t(e->eyes[0].bones[0])];
                const Mat4 w = e->world;
                const auto c = w.point({b.at(0, 3), b.at(1, 3), b.at(2, 3)});
                const auto f = w.dir({b.at(0, 2), b.at(1, 2), b.at(2, 2)});
                const float fl = std::max(1e-4f, std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]));
                const std::array<float, 3> eye{c[0] + f[0] / fl * dist, c[1] + f[1] / fl * dist, c[2] + f[2] / fl * dist};
                // look-at (camera looks down -z): z = eye - target
                std::array<float, 3> z{eye[0] - c[0], eye[1] - c[1], eye[2] - c[2]};
                const float zl = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
                for (float& k : z) k /= zl;
                std::array<float, 3> x{z[2], 0, -z[0]};   // (up = +y: x = up x z)
                const float xl = std::max(1e-4f, std::sqrt(x[0] * x[0] + x[2] * x[2]));
                x[0] /= xl, x[2] /= xl;
                const std::array<float, 3> y{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
                Mat4 cam;
                for (int r = 0; r < 3; ++r) cam.at(r, 0) = x[size_t(r)], cam.at(r, 1) = y[size_t(r)], cam.at(r, 2) = z[size_t(r)], cam.at(r, 3) = eye[size_t(r)];
                v.view = cam.inverse();
                v.fovY = 30;
                break;
            }
    }
    if (m_viewHook) m_viewHook(v);   // (the debug menu's free / frozen camera: game/debugmenu.cpp)
    drawTrails();
    agl::DrawLevel(*m_level, v);
}

void World::Dump(FILE* out) {
    if (!m_level) return;
    const hp::Level& S = Scene();
    std::fprintf(out, "world %s: %zu render instances, %zu scene instances, %zu entity defs, %zu anim sets, %zu animations\n", m_name.c_str(),
                 m_level->instances.size(), S.instances.size(), m_defs.size(), m_animSets.size(), m_anims.Count());
    for (const std::string& n : m_anims.Names()) std::fprintf(out, "anim %s\n", n.c_str());
    for (const auto& [h, d] : m_defs)
        std::fprintf(out, "def %-32s %-14s geom=%s prefab=%s skel=%s animset=%s lifetime=%s\n", d.name.c_str(), d.cls.c_str(), d.objDefName.c_str(),
                     d.objInstName.c_str(), d.skeleton.c_str(), d.animSet.c_str(), d.lifetime.c_str());
    for (const auto& e : m_entities) {
        const Vec3 p = col(e->world, 3);
        std::fprintf(out, "entity %3d %-28s %-24s object=%s at (%.3f %.3f %.3f) parts=%zu skel=%zu skin=%zu anim=%s t=%.3f visible=%d\n", e->id,
                     e->name.c_str(), e->def->name.c_str(), e->object.c_str(), p[0], p[1], p[2], e->parts.size(), e->pose.size(), e->parts.empty() ? size_t(0) : e->parts.front().skinBones.size(),
                     e->player.clip ? e->player.clip->name.c_str() : "-", e->player.time, int(e->visible));
        if (std::getenv("BENTLEY_WORLD_DUMP_BONES") && e->player.clip && e->player.extractMotion) {
            const auto m = e->player.clip->Motion(e->player.time);
            const Vec3 bx = col(e->base, 0), bz = col(e->base, 2), bp = col(e->base, 3);
            std::fprintf(out, "  base at (%.2f %.2f %.2f) x (%.2f %.2f %.2f) z (%.2f %.2f %.2f) motion (%.2f %.2f %.2f yaw %.2f)\n", bp[0], bp[1], bp[2], bx[0], bx[1], bx[2],
                         bz[0], bz[1], bz[2], m[0], m[1], m[2], m[3]);
        }
        if (std::getenv("BENTLEY_WORLD_DUMP_BONES") && e->skeleton && e->player.clip) {
            const AnimClip& c = *e->player.clip;
            size_t named = 0, mapped = 0;
            std::string missing;
            for (size_t t = 0; t < c.trackNames.size(); ++t) {
                if (c.trackNames[t].empty()) continue;
                ++named;
                if (std::find(e->skeleton->bones.begin(), e->skeleton->bones.end(), c.trackNames[t]) != e->skeleton->bones.end()) ++mapped;
                else if (missing.size() < 200) missing += c.trackNames[t] + " ";
            }
            for (const Part& pt : e->parts) {
                std::string un;
                const hp::Level& S = Scene();
                (void)S;
                int miss = 0;
                for (size_t q = 0; q < pt.skinBones.size(); ++q)
                    if (pt.skinBones[q] < 0) ++miss;
                if (!pt.skinBones.empty()) std::fprintf(out, "  skin part: %zu bones, %d unmatched\n", pt.skinBones.size(), miss);
            }
            std::fprintf(out, "  clip tracks %zu named %zu mapped %zu bindings %zu skeleton bones %zu missing: %s\n", c.trackNames.size(), named, mapped,
                         c.trackToBone.size(), e->skeleton->bones.size(), missing.c_str());
        }
        if (std::getenv("BENTLEY_WORLD_DUMP_BONES") && e->skeleton)
            for (size_t b = 0; b < e->pose.size(); ++b) {
                if (b >= 6 && e->skeleton->bones[b].find(std::getenv("BENTLEY_WORLD_DUMP_BONES")) == std::string::npos) continue;
                const Qs& r = e->skeleton->reference[b];
                const Qs& q = e->pose[b];
                const Vec3 m = col(e->model[b], 3);
                std::fprintf(out, "  bone %zu %-20s ref t(%.3f %.3f %.3f) r(%.3f %.3f %.3f %.3f) pose t(%.3f %.3f %.3f) r(%.3f %.3f %.3f %.3f) model at (%.3f %.3f %.3f)\n", b,
                             e->skeleton->bones[b].c_str(), r.t[0], r.t[1], r.t[2], r.r[0], r.r[1], r.r[2], r.r[3], q.t[0], q.t[1], q.t[2], q.r[0], q.r[1], q.r[2], q.r[3], m[0], m[1], m[2]);
            }
    }
    const Vec3 cp = col(m_camera.world, 3), cz = col(m_camera.world, 2);
    std::fprintf(out, "camera at (%.3f %.3f %.3f) back (%.3f %.3f %.3f) fov %.2f anim %s t=%.3f pushed %zu ease %.2f\n", cp[0], cp[1], cp[2], cz[0], cz[1], cz[2],
                 m_camera.fov, m_camera.anim.clip ? m_camera.anim.clip->name.c_str() : "-", m_camera.anim.time, m_camera.stack.size(), m_camera.ease);
    const Vec3 ap = col(m_camera.animWorld, 3), ax = col(m_camera.animWorld, 0), ay = col(m_camera.animWorld, 1), az = col(m_camera.animWorld, 2);
    std::fprintf(out, "anim camera at (%.3f %.3f %.3f) x (%.3f %.3f %.3f) y (%.3f %.3f %.3f) z (%.3f %.3f %.3f)\n", ap[0], ap[1], ap[2], ax[0], ax[1], ax[2],
                 ay[0], ay[1], ay[2], az[0], az[1], az[2]);
    for (const CameraRig::Pushed& p : m_camera.stack)
        std::fprintf(out, "pushed %s target (%.3f %.3f %.3f) offset (%.3f %.3f %.3f)\n", p.type.c_str(), p.target[0], p.target[1], p.target[2], p.offset[0],
                     p.offset[1], p.offset[2]);
}

// ---------------------------------------------------------------- event listeners (world.h)
void World::RegisterListener(uint32_t group, int entity) {
    if (!Get(entity)) return;
    std::vector<int>& list = m_listeners[group];
    if (std::find(list.begin(), list.end(), entity) == list.end()) list.push_back(entity);
}

void World::UnregisterListener(uint32_t group, int entity) {
    const auto it = m_listeners.find(group);
    if (it == m_listeners.end()) return;
    std::erase(it->second, entity);
}

size_t World::BroadcastEvent(uint32_t group, uint32_t event, int sender, float range, uint32_t dataType, uint32_t data) {
    const auto it = m_listeners.find(group);
    if (it == m_listeners.end()) return 0;
    std::erase_if(it->second, [this](int id) { return !Get(id); });   // (gone entities leave their groups)
    const Entity* from = Get(sender);
    size_t n = 0;
    for (int id : it->second) {
        if (m_events.size() >= 0x80) break;
        if (range > 0) {
            // (FUN_0048f92c: the sender's and the listener's positions, entity +0x90)
            const Entity* to = Get(id);
            if (!from || !to) continue;
            const float dx = to->world.at(0, 3) - from->world.at(0, 3), dy = to->world.at(1, 3) - from->world.at(1, 3),
                        dz = to->world.at(2, 3) - from->world.at(2, 3);
            if (!(dz * dz + dx * dx + dy * dy < range * range)) continue;
        }
        m_events.push_back({sender, id, group, event, dataType, data});
        ++n;
    }
    return n;
}

void World::DeliverEvents(const std::function<void(const ListenerEvent&)>& handler) {
    const std::vector<ListenerEvent> events = std::exchange(m_events, {});
    for (const ListenerEvent& e : events)
        if (Get(e.listener) && handler) handler(e);
}

}  // namespace world
