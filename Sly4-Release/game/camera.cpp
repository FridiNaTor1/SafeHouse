#include "camera.h"

#include "bphys.h"
#include "tag2.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace cane::sly4 {
namespace {

constexpr float kDeg = 0.017453292f;

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(const float a[3]) { return std::sqrt(dot(a, a)); }
void norm(float a[3]) {
    const float l = len(a);
    if (l > 1e-6f) a[0] /= l, a[1] /= l, a[2] /= l;
}
// the original's easing (FUN_004a8458): cur + (target - cur) (1 - (1 - d)^frames), frames = dt x 60
float easeK(float d, float dt) {
    if (d >= 1) return 1;
    if (d <= 0) return 0;
    return 1.0f - std::pow(1.0f - d, dt * 60.0f);
}
// a rotated towards b by at most angle (FUN_001007d0): b itself when within it
void towards(const float a0[3], const float b0[3], float angle, float out[3]) {
    float a[3]{a0[0], a0[1], a0[2]}, b[3]{b0[0], b0[1], b0[2]};
    norm(a), norm(b);
    angle = std::clamp(angle, 0.0f, 3.1415927f);
    const float c = dot(a, b);
    if (std::cos(angle) <= c || angle >= 3.1415926f) {
        std::copy(b, b + 3, out);
        return;
    }
    // the part of b across a, a turned that way by angle
    float p[3]{b[0] - c * a[0], b[1] - c * a[1], b[2] - c * a[2]};
    if (len(p) < 1e-6f) p[0] = -a[2], p[1] = 0, p[2] = a[0];   // (opposite: any axis across)
    norm(p);
    const float ca = std::cos(angle), sa = std::sin(angle);
    for (int i = 0; i < 3; ++i) out[i] = ca * a[i] + sa * p[i];
}
float pitchOf(const float f[3]) { return std::asin(std::clamp(f[1] / std::max(len(f), 1e-6f), -1.0f, 1.0f)); }
float yawOf(const float f[3]) { return std::atan2(f[0], f[2]); }
void fromYawPitch(float yaw, float pitch, float out[3]) {
    out[0] = std::sin(yaw) * std::cos(pitch), out[1] = std::sin(pitch), out[2] = std::cos(yaw) * std::cos(pitch);
}
// the eye's forward with its pitch kept within [lo, hi] (radians, + up; FUN_00101958: the two cones round up / down,
// 89 degrees at most)
void clampPitch(float f[3], float lo, float hi) {
    const float lim = 1.553343f;
    lo = std::clamp(lo, -lim, lim), hi = std::clamp(hi, -lim, lim);
    const float p = pitchOf(f);
    if (p >= lo && p <= hi) return;
    fromYawPitch(yawOf(f), std::clamp(p, lo, hi), f);
}
// a turned towards b by the fraction t of the yaw between them, then of the pitch (FUN_001026d0)
void turnFraction(const float a[3], const float b[3], float t, float out[3]) {
    t = std::clamp(t, 0.0f, 1.0f);
    float dy = yawOf(b) - yawOf(a);
    while (dy > 3.1415927f) dy -= 6.2831853f;
    while (dy < -3.1415927f) dy += 6.2831853f;
    const float pa = pitchOf(a), pb = pitchOf(b);
    fromYawPitch(yawOf(a) + dy * t, pa + (pb - pa) * t, out);
}
// the original's spring (FUN_000f8c70, implicit): stiffness (36 f^2), damping (9 d f), f = 1 / time
void spring(float pos[3], float vel[3], const float target[3], float f, float damping, float dt) {
    if (dt <= 0) return;
    const float k = f * f * 36.0f, c = damping * f * 9.0f;
    const float den = 1.0f / (1.0f + dt * c + dt * dt * k);
    const float a = (c + dt * k) * den, b = k * den;
    for (int i = 0; i < 3; ++i) {
        vel[i] += (b * (target[i] - pos[i]) - a * vel[i]) * dt;
        pos[i] += dt * vel[i];
    }
}

}  // namespace

struct FollowCamera::CollisionRig {
    explicit CollisionRig(bphys::World& source, float radius, float maxAngVel)
        : source(&source), world(source.cinfo()), capsule(std::make_shared<bphys::CapsuleShape>(
              bphys::Vec3{}, bphys::Vec3{0, 0, 7.0f}, radius)) {
        world.filter() = source.filter();
        bphys::BodyCinfo a;
        a.shape = std::make_shared<bphys::SphereShape>(0.4f);
        a.motion = bphys::MotionType::SphereInertia;
        a.quality = bphys::Quality::Debris;
        a.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(26, kRigGroup);
        a.mass = 1000.0f;
        a.name = "camera focus";
        a.inertiaInvLocal = {1.0f, 1.0f, 1.0f};
        a.gravityFactor = 0;
        a.material.friction = a.material.restitution = 0;
        a.linearDamping = 0.1f;
        a.angularDamping = 0;
        a.maxAngularVelocity = kPi;
        pivot = world.addBody(a);

        bphys::BodyCinfo b;
        b.shape = capsule;
        b.motion = bphys::MotionType::SphereInertia;
        b.quality = bphys::Quality::User;
        b.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(16, kRigGroup);
        b.mass = 0.01f;
        b.name = "camera eye";
        const float inertia = 0.4f * b.mass * 4.5f * 4.5f;
        b.inertiaInvLocal = {1.0f / inertia, 1.0f / inertia, 1.0f / inertia};
        b.centerOfMassLocal = capsule->b;
        b.gravityFactor = 0;
        b.angularDamping = 7.0f;
        b.material.friction = b.material.restitution = 0;
        b.maxAngularVelocity = std::clamp(maxAngVel, 0.5f, 10.0f) * kPi;
        b.allowedPenetrationDepth = radius * 0.25f;
        eye = world.addBody(b);
        joint = world.addPointToPath({pivot, eye, {}, start, capsule->b});
        bphys::BodyCinfo query;
        query.shape = std::make_shared<bphys::SphereShape>(radius * 2.0f);
        query.collisionFilterInfo = b.collisionFilterInfo;
        clearance = world.addBody(query);
    }

    void syncScene() {
        // The gameplay world supplies authored geometry and the current poses of keyframed parts.
        // The follow rig owns the solver clock, so each local seat can update from the same scene.
        const auto accepts = [&](const bphys::Body& body) {
            return !body.trigger && (world.filter().isCollisionEnabled(body.filterInfo, world.body(eye)->filterInfo) ||
                                     world.filter().isCollisionEnabled(body.filterInfo, world.body(pivot)->filterInfo));
        };
        std::erase_if(sceneBodies, [&](const auto& entry) {
            const auto* body = source->body(entry.first);
            if (body && accepts(*body)) return false;
            world.removeBody(entry.second);
            return true;
        });
        source->forEachBody([&](const bphys::Body& body) {
            if (!accepts(body)) return;
            const auto [it, inserted] = sceneBodies.try_emplace(body.id, bphys::kNoBody);
            if (inserted) {
                bphys::BodyCinfo c;
                c.shape = body.shape;
                c.name = body.name;
                c.position = body.xf.t;
                c.rotation = body.xf.r;
                c.motion = body.isFixed() ? bphys::MotionType::Fixed : bphys::MotionType::Keyframed;
                c.quality = body.isFixed() ? bphys::Quality::Fixed : bphys::Quality::Keyframed;
                c.material = body.material;
                c.collisionFilterInfo = body.filterInfo;
                it->second = world.addBody(c);
            } else if (!body.isFixed()) {
                world.setTransform(it->second, body.xf);
            }
        });
    }

    void updateLength(float distance) {
        const float length = std::clamp(distance, 0.5f, 16.0f) + 1.0f;
        if (std::abs(length - requestedLength) < 0.01f) return;
        requestedLength = length;
        if (std::abs(length - capsule->b.z) < 0.05f) return;
        capsule->b.z = length;
        world.setPointToPathSegment(joint, start, capsule->b);
        world.setPosition(eye, world.body(eye)->xf.t);
    }

    void place(const bphys::Vec3& target, bphys::Vec3& position) {
        const bphys::SphereShape sphere(capsule->radius);
        const bphys::Vec3 offset = position - target;
        if (len(offset) > requestedLength) position = target + normalized(offset) * requestedLength;
        bphys::CastHit hit;
        const bool blocked = world.linearCast(sphere, {{}, target}, position, hit,
                                               world.body(eye)->filterInfo, eye, 0.0f, false,
                                               [&](const bphys::Body& body) { return body.id != clearance; });
        if (blocked) position = target + (position - target) * hit.fraction;
        const auto axis = normalized(target - position);
        const bphys::Vec3 forward{0, 0, 1};
        const bphys::Vec3 turn = cross(forward, axis);
        const bphys::Quat rotation = axis.z <= -0.999999f ? bphys::Quat{0, 1, 0, 0} :
            normalized(bphys::Quat{turn.x, turn.y, turn.z, 1.0f + axis.z});
        world.setPosition(pivot, target);
        world.setCenterOfMassLocal(eye, {0, 0, len(target - position)});
        world.setTransform(eye, {rotation, position});
        world.setLinearVelocity(pivot, {});
        world.setLinearVelocity(eye, {});
        world.setAngularVelocity(eye, {});
        updateLength(len(target - position));
        world.setPosition(clearance, position);
        world.recollide();
    }

    bool nearContact() {
        world.getClosestPoints(clearance, 0, nearby);
        return !nearby.empty();
    }

    bphys::Vec3 step(float dt, const bphys::Vec3& focus, bphys::Vec3 wanted, float angularRate) {
        const auto* b = world.body(eye);
        if (dt <= 0) return b->xf.t;
        const auto* a = world.body(pivot);
        const auto axis = rotate(b->xf.r, {0, 0, 1});
        const float projection = dot(a->xf.t - b->xf.t, axis);
        updateLength(projection);
        // FUN_00104508 repositions a rig whose point projects past either end for 0.3 s.
        retryDelay = std::max(0.0f, retryDelay - dt);
        const float margin = capsule->radius + 0.4f;
        farFromSegment = projection < -margin || projection > requestedLength + margin ? farFromSegment + dt : 0;
        if (farFromSegment >= 0.3f && retryDelay == 0) {
            wanted = b->xf.t;
            place(a->xf.t, wanted);
            farFromSegment = 0;
            retryDelay = 1.0f;
        } else {
            // FUN_0091e090 sets the capsule's local mass centre to the projection each frame.
            world.setCenterOfMassLocal(eye, {0, 0, projection});
        }
        world.setLinearVelocity(pivot, (focus - a->xf.t) / dt);
        world.setLinearVelocity(eye, (wanted - b->xf.t) / dt);
        const auto from = normalized(a->xf.t - b->xf.t);
        const auto to = normalized(focus - wanted);
        const auto angular = cross(from, to) * (0.01f * angularRate / dt);
        world.setAngularVelocity(eye, len(angular) < 0.01f ? bphys::Vec3{} : angular);
        world.recollide();
        world.stepFrame(dt);
        world.setPosition(clearance, b->xf.t);
        return b->xf.t;
    }

    static constexpr float kPi = 3.14159265358979323846f;
    static constexpr uint32_t kRigGroup = 0xfffe;
    static constexpr bphys::Vec3 start{0, 0, 0.5f};
    bphys::World* source;
    bphys::World world;
    std::shared_ptr<bphys::CapsuleShape> capsule;
    std::map<bphys::BodyId, bphys::BodyId> sceneBodies;
    std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>> nearby;
    bphys::BodyId pivot, eye, clearance;
    bphys::PointToPathId joint;
    float requestedLength = 7.0f;
    float farFromSegment = 0, retryDelay = 0;
};

FollowCamera::FollowCamera() = default;
FollowCamera::~FollowCamera() = default;
FollowCamera::FollowCamera(FollowCamera&&) noexcept = default;
FollowCamera& FollowCamera::operator=(FollowCamera&&) noexcept = default;

void FollowCamera::SetTuning(const Tuning* t) {
    if (!t) return;
    Params& p = m_p;
    auto f = [&](const char* key, float& v) { v = t->Float(key, v); };
    f("Entity.Character.Move.Air.Glide.CameraRadius", p.glideRadius);
    f("Entity.Character.Move.Air.Glide.CameraInterp", p.glideInterp);
    f("Entity.Character.Move.Air.Glide.CameraHeadingInterp", p.glideHeading);
    auto v3 = [&](const char* key, float* v) {
        if (!t->Has(key)) return;
        const auto a = t->Vec3(key);
        std::copy(a.begin(), a.end(), v);
    };
    f("Camera.Default.Interp", p.interp);
    f("Camera.Default.FOV", p.fov);
    v3("Camera.Default.PosAdjust", p.posAdjust);
    v3("Camera.Default.PosAdjustMin", p.posAdjustMin);
    f("Camera.Default.PosAdjustThreshold", p.posAdjustThreshold);
    f("Camera.Default.PosAjustTime", p.posAdjustTime);
    f("Camera.Default.GimbalRadius", p.gimbalRadius);
    f("Camera.Default.AngleHome", p.angleHome);
    f("Camera.Default.AngleMin", p.angleMin);
    f("Camera.Default.AngleMax", p.angleMax);
    f("Camera.Default.TargetYMinSoft", p.yMinSoft);
    f("Camera.Default.TargetYMaxSoft", p.yMaxSoft);
    f("Camera.Default.HorzInputRotScalar", p.horzRot);
    f("Camera.Default.VertInputRotScalar", p.vertRot);
    f("Camera.Default.AdjustJoyMin", p.joyMin);
    f("Camera.Default.LookAtXZInterp", p.lookXZ);
    f("Camera.Default.LookAtYUpInterp", p.lookYUp);
    f("Camera.Default.LookAtYDownInterp", p.lookYDown);
    f("Camera.Default.ColRadius", p.colRadius);
    f("Camera.Default.ColMaxAngularVelocity", p.colMaxAngularVelocity);
    f("Camera.Default.SecretCameraAntiDampingNumber", p.colAngularRate);
    f("Camera.Default.HeadingInterp.MaxRate", p.headMaxRate);
    f("Camera.Default.HeadingInterp.LowSpeed", p.headLowSpeed);
    f("Camera.Default.HeadingInterp.HighSpeed", p.headHighSpeed);
    f("Camera.Default.HeadingInterp.LowSpeedInterp", p.headLowInterp);
    f("Camera.Default.HeadingInterp.HighSpeedInterp", p.headHighInterp);
    f("Camera.Default.AdjustSqVelMin", p.sqVelMin);
    f("Camera.Default.FallPitch", p.fallPitch);
    f("Camera.Default.FallPitchRate", p.fallPitchRate);
    f("Camera.Default.CorneredThreshold", p.corneredThreshold);
    f("Camera.Default.CorneredAngle", p.corneredAngle);
    m_tuningSrc = t;
    if (m_behavior) {
        const ape::XmbNode& b = m_behavior;
        const auto g = [&](const ape::XmbNode& n, const char* key, float& v) { n.GetFloat(ape::HashName(key), &v, v); };
        g(b, "fov", p.fov);
        g(b, "CamInterp", p.interp);
        b.GetVec3(ape::HashName("PosAdjust"), p.posAdjust, p.posAdjust);
        g(b, "GimbalRadius", p.gimbalRadius);
        g(b, "AngleHome", p.angleHome);
        g(b, "AngleMin", p.angleMin);
        g(b, "AngleMax", p.angleMax);
        g(b, "HorzInputRotScalar", p.horzRot);
        g(b, "VertInputRotScalar", p.vertRot);
        g(b, "LookAtXZInterp", p.lookXZ);
        g(b, "LookAtYUpInterp", p.lookYUp);
        g(b, "LookAtYDownInterp", p.lookYDown);
        g(b, "ColRadius", p.colRadius);
        if (const ape::XmbNode h = b.FirstChild(ape::HashName("HeadingInterp"))) {
            g(h, "MaxRate", p.headMaxRate);
            g(h, "LowSpeed", p.headLowSpeed);
            g(h, "HighSpeed", p.headHighSpeed);
            g(h, "LowSpeedInterp", p.headLowInterp);
            g(h, "HighSpeedInterp", p.headHighInterp);
        }
    }
    m_base = p;
    applyOverrides();
    if (!m_init) m_live = m_p;
}

void FollowCamera::SetBehavior(const ape::XmbNode& block) {
    m_behavior = block;
    if (m_tuningSrc) {
        m_p = Params{};
        SetTuning(m_tuningSrc);
    }
}

void FollowCamera::PushOverride(uint32_t key, const Override& o) {
    for (const auto& e : m_overrides)
        if (e.first == key) return;
    m_overrides.emplace_back(key, o);
    applyOverrides();
}

void FollowCamera::RemoveOverride(uint32_t key) {
    std::erase_if(m_overrides, [key](const auto& e) { return e.first == key; });
    applyOverrides();
}

void FollowCamera::ClearOverrides() {
    m_overrides.clear();
    applyOverrides();
}

// FUN_000fe3e8: Camera.Default.* (cam +0x2e0 ..), then each stack entry's present fields, bottom to top
void FollowCamera::applyOverrides() {
    m_p = m_base;
    for (const auto& [key, o] : m_overrides) {
        auto set = [&](uint32_t bit, float& dst, float v) { if (o.mask & bit) dst = v; };
        set(Override::Interp, m_p.interp, o.interp);
        set(Override::Fov, m_p.fov, o.fov);
        if (o.mask & Override::PosAdjust) std::copy(o.posAdjust, o.posAdjust + 3, m_p.posAdjust);
        set(Override::GimbalRadius, m_p.gimbalRadius, o.gimbalRadius);
        set(Override::AngleHome, m_p.angleHome, o.angleHome);
        set(Override::AngleMin, m_p.angleMin, o.angleMin);
        set(Override::AngleMax, m_p.angleMax, o.angleMax);
        set(Override::HorzRot, m_p.horzRot, o.horzRot);
        set(Override::LookXZ, m_p.lookXZ, o.lookXZ);
        set(Override::LookYUp, m_p.lookYUp, o.lookYUp);
        set(Override::LookYDown, m_p.lookYDown, o.lookYDown);
        set(Override::VertRot, m_p.vertRot, o.vertRot);
        set(Override::ColRadius, m_p.colRadius, o.colRadius);
    }
}

// the character's camera focus, the entity's vtable +0x9c point (FUN_00128230): the camera point (the proxy's offset with
// its half height, + Entity.Character.CamPosOffset) through the entity's world matrix, its full rotation (RPCS3
// ref/cam: on the bent drain pipe, tilted ~30 deg, the focus is 0.48 m off the feet across and 0.83 m above them, where
// an upright frame put it 0.96 m straight over them). Upright (RPCS3 cam1): 0.95 m over Sly's feet, 0.15 m ahead.
namespace {
bool hasBasis(const FollowCamera::Subject& s) { return dot(s.up, s.up) > 0.5f && dot(s.forward, s.forward) > 0.5f; }
}

void FollowCamera::focus(const Subject& s, float out[3]) const {
    if (hasBasis(s)) {
        for (int i = 0; i < 3; ++i)
            out[i] = s.pos[i] + s.right[i] * s.anchor[0] + s.up[i] * s.anchor[1] + s.forward[i] * s.anchor[2];
        return;
    }
    const float fx = std::sin(s.yaw), fz = std::cos(s.yaw);
    out[0] = s.pos[0] + fz * s.anchor[0] + fx * s.anchor[2];
    out[1] = s.pos[1] + s.anchor[1];
    out[2] = s.pos[2] - fx * s.anchor[0] + fz * s.anchor[2];
}

// PosAdjust blended to PosAdjustMin as the camera closes in ((dist - 0.5) / (PosAdjustThreshold - 0.5)), in the
// character's frame (FUN_00100c18: x = world up x his forward (the entity's z row; its y row when that leans 45 deg or
// more from upright), y = world up, z = x x up: his heading's)
void FollowCamera::targetOffset(const Subject& s, float out[3]) const {
    const float thr = std::max(m_p.posAdjustThreshold, 0.6f);
    const float k = std::clamp((m_dist - 0.5f) / (thr - 0.5f), 0.0f, 1.0f);
    float l[3];
    for (int i = 0; i < 3; ++i) l[i] = m_p.posAdjustMin[i] + (m_live.posAdjust[i] - m_p.posAdjustMin[i]) * k;
    float fx = std::sin(s.yaw), fz = std::cos(s.yaw);
    if (hasBasis(s)) {
        const float* f = std::acos(std::min(1.0f, std::fabs(s.up[1]))) >= 0.7853982f ? s.up : s.forward;
        const float h = std::hypot(f[0], f[2]);
        if (h > 1e-5f) fx = f[0] / h, fz = f[2] / h;
    }
    // right = up x forward
    out[0] = l[0] * fz + l[2] * fx;
    out[1] = std::clamp(l[1], m_live.yMinSoft, m_live.yMaxSoft);
    out[2] = -l[0] * fx + l[2] * fz;
}

// FUN_00100c18: the target the look-at eases to
void FollowCamera::updateTarget(float dt, const Subject& s) {
    float f[3];
    focus(s, f);
    // the anchor: his focus while on the ground; in the air it holds (no bob through a jump) until he drops
    // TargetYMinSoft below it, then follows him
    if (s.anchored) {
        m_follow = false;
        std::copy(f, f + 3, m_anchor);
    } else {
        if (s.follow || f[1] < m_anchor[1] + m_live.yMinSoft) m_follow = true;
        if (m_follow) std::copy(f, f + 3, m_anchor);
    }
    float off[3];
    targetOffset(s, off);
    spring(m_off, m_offVel, off, 1.0f / std::max(0.05f, m_live.posAdjustTime), m_p.springDamping, dt);
    m_target[0] = f[0] + m_off[0];
    m_target[1] = m_anchor[1] + m_off[1];
    m_target[2] = f[2] + m_off[2];
}

// FUN_000fdb88 (each update, after FUN_000fe3e8 built the target block): the live block +0x260 eased to it, the
// target's Interp the rate (FUN_004a8458) for PosAdjust (FUN_004a8618), PosAjustTime, AngleHome / Min / Max, the soft
// limits, LookAtXZ / YUp / YDown and VertInputRotScalar; then AngleMin / Max within +-89 and AngleHome between them.
// (GimbalRadius is not in it: the distance itself eases to the target's, FUN_00101cc0; FOV eases at the block's +4 rate,
// not ported: no behaviour trigger sets FOV, the target's is used.) RPCS3 ref/cam: entering Paris' Rooftop
// volume (AngleHome 40, GimbalRadius 7, PosAdjust (0, .75, .75)) the live block read 35.16 / 6.85 / (0, .78, .71) a
// moment later -- part way, not switched.
void FollowCamera::blendLive(float dt) {
    const float k = easeK(m_p.interp, dt);
    auto e = [&](float& v, float t) { if (std::fabs(v - t) >= 1e-5f) v += (t - v) * k; };
    for (int i = 0; i < 3; ++i) e(m_live.posAdjust[i], m_p.posAdjust[i]);
    e(m_live.posAdjustTime, m_p.posAdjustTime);
    e(m_live.angleHome, m_p.angleHome);
    e(m_live.angleMin, m_p.angleMin);
    e(m_live.angleMax, m_p.angleMax);
    e(m_live.yMinSoft, m_p.yMinSoft);
    e(m_live.yMaxSoft, m_p.yMaxSoft);
    e(m_live.lookXZ, m_p.lookXZ);
    e(m_live.lookYUp, m_p.lookYUp);
    e(m_live.lookYDown, m_p.lookYDown);
    e(m_live.vertRot, m_p.vertRot);
    m_live.angleMax = std::clamp(m_live.angleMax, -89.0f, 89.0f);
    m_live.angleMin = std::clamp(m_live.angleMin, -89.0f, 89.0f);
    m_live.angleHome = std::max(std::min(m_live.angleHome, m_live.angleMax), m_live.angleMin);
}

void FollowCamera::Reset(const Subject& s) {
    m_live = m_p;   // (FUN_00104f80 / FUN_00105f90: FUN_000fe3e8 straight into the live block +0x260)
    m_follow = false;
    focus(s, m_anchor);
    m_dist = m_p.gimbalRadius;
    targetOffset(s, m_off);
    std::fill(m_offVel, m_offVel + 3, 0.0f);
    float f[3];
    focus(s, f);
    m_target[0] = f[0] + m_off[0], m_target[1] = m_anchor[1] + m_off[1], m_target[2] = f[2] + m_off[2];
    std::copy(m_target, m_target + 3, m_lookAt);
    // behind him, looking down at AngleHome
    fromYawPitch(s.yaw, -m_live.angleHome * kDeg, m_fwd);
    for (int i = 0; i < 3; ++i) m_eye[i] = m_lookAt[i] - m_fwd[i] * m_dist;
    std::copy(m_fwd, m_fwd + 3, m_view);
    m_init = true;
    m_placed = false;
}

void FollowCamera::ResetFrom(const Subject& s, const float eye[3]) {
    Reset(s);
    float d[3]{m_lookAt[0] - eye[0], m_lookAt[1] - eye[1], m_lookAt[2] - eye[2]};
    const float dl = len(d);
    if (dl < 1e-4f) return;
    for (int i = 0; i < 3; ++i) m_fwd[i] = d[i] / dl;
    clampPitch(m_fwd, -m_live.angleMax * kDeg, -m_live.angleMin * kDeg);
    m_dist = std::clamp(dl, 0.5f, 16.0f);
    for (int i = 0; i < 3; ++i) m_eye[i] = m_lookAt[i] - m_fwd[i] * m_dist;
    std::copy(m_fwd, m_fwd + 3, m_view);
}

void FollowCamera::Update(float dt, const Subject& s, float lookX, float lookY, bphys::World* scene) {
    if (!m_init) Reset(s);
    float focusPoint[3];
    focus(s, focusPoint);
    const bphys::Vec3 target{focusPoint[0], focusPoint[1], focusPoint[2]};
    if (!scene) m_rig.reset();
    if (scene && (!m_rig || m_rig->source != scene)) {
        m_rig = std::make_unique<CollisionRig>(*scene, m_p.colRadius, m_p.colMaxAngularVelocity);
        m_placed = false;
    }
    if (m_rig) m_rig->syncScene();
    if (m_rig && !m_placed) {
        bphys::Vec3 initial{m_eye[0], m_eye[1], m_eye[2]};
        m_rig->place(target, initial);
        m_eye[0] = initial.x;
        m_eye[1] = initial.y;
        m_eye[2] = initial.z;
        m_placed = true;
    }
    blendLive(dt);
    const float lo = -m_live.angleMax * kDeg, hi = -m_live.angleMin * kDeg;   // (the forward's pitch: down to AngleMax)
    // -- update (vtable +0x10, FUN_00101cc0): the eye (its body's place) stays and looks at the look-at
    float d[3]{m_lookAt[0] - m_eye[0], m_lookAt[1] - m_eye[1], m_lookAt[2] - m_eye[2]};
    const float dl = len(d);
    if (dl > 1e-5f) {
        for (int i = 0; i < 3; ++i) m_fwd[i] = d[i] / dl;
        clampPitch(m_fwd, lo, hi);
    }
    m_dist = std::clamp(dl, 0.5f, 17.0f);
    // the distance back to GimbalRadius (not outwards while the eye's body is held)
    const float radius = s.gliding ? m_p.glideRadius : m_p.gimbalRadius;
    const float radiusInterp = s.gliding ? m_p.glideInterp : m_p.interp;
    if ((!m_rig || !m_rig->nearContact() || radius < m_dist) && std::fabs(m_dist - radius) >= 1e-5f)
        m_dist += (radius - m_dist) * easeK(radiusInterp, dt);
    updateTarget(dt, s);
    // the look-at: all three at LookAtXZInterp, then y at the up / down rate, within the soft limits of the target
    const float y0 = m_lookAt[1];
    const float kxz = easeK(m_live.lookXZ, dt);
    for (int i = 0; i < 3; i += 2) m_lookAt[i] += (m_target[i] - m_lookAt[i]) * kxz;
    m_lookAt[1] = y0 + (m_target[1] - y0) * easeK(y0 <= m_target[1] ? m_live.lookYUp : m_live.lookYDown, dt);
    m_lookAt[1] = m_target[1] - std::clamp(m_target[1] - m_lookAt[1], m_live.yMinSoft, m_live.yMaxSoft);
    // cornered (closer than CorneredThreshold + 0.5): the lowest pitch rises to CorneredAngle
    const float thr = std::clamp(m_p.corneredThreshold, 0.1f, 3.0f);
    const float c = std::clamp((thr + 0.5f - m_dist) / thr, 0.0f, 1.0f);
    const float minAngle = (m_p.corneredAngle - m_live.angleMin) * c + m_live.angleMin;
    clampPitch(m_fwd, -1.553343f, -minAngle * kDeg);

    // -- input (vtable +0x14, FUN_00102be8): the stick, else the heading interp, else the fall's pitch
    if (std::fabs(lookX) >= m_p.joyMin || std::fabs(lookY) >= m_p.joyMin) {
        float yaw = yawOf(m_fwd), pitch = pitchOf(m_fwd);
        if (std::fabs(lookX) >= m_p.joyMin) yaw -= lookX * m_p.horzRot * kDeg * dt;
        if (std::fabs(lookY) >= m_p.joyMin) pitch += lookY * m_live.vertRot * kDeg * dt;
        fromYawPitch(yaw, pitch, m_fwd);
    } else if (s.autoTurn && s.speedXZ >= m_p.sqVelMin) {
        // behind him, AngleHome down: a fraction a second of the way (HeadingInterp), at most MaxRate
        const float t = std::clamp((s.speedXZ - m_p.headLowSpeed) / std::max(m_p.headHighSpeed - m_p.headLowSpeed, 1e-3f), 0.0f, 1.0f);
        const float rate = s.gliding ? m_p.glideHeading : m_p.headLowInterp + (m_p.headHighInterp - m_p.headLowInterp) * t;
        float want[3], next[3];
        fromYawPitch(s.yaw, -m_live.angleHome * kDeg, want);
        turnFraction(m_fwd, want, easeK(rate / 60.0f, dt), next);
        towards(m_fwd, next, m_p.headMaxRate * kDeg * dt, m_fwd);
    } else if (s.autoTurn && s.falling && m_follow) {
        float want[3];
        fromYawPitch(yawOf(m_fwd), -m_p.fallPitch * kDeg, want);
        towards(m_fwd, want, m_p.fallPitchRate * kDeg * dt, m_fwd);
    }
    clampPitch(m_fwd, lo, hi);
    float want[3];
    for (int i = 0; i < 3; ++i) want[i] = m_lookAt[i] - m_fwd[i] * m_dist;

    // FUN_00104508 drives both bodies. The constraint and the world contacts share the solver.
    const bphys::Vec3 wanted{want[0], want[1], want[2]};
    const bphys::Vec3 position = m_rig ? m_rig->step(dt, target, wanted, m_p.colAngularRate) : wanted;
    m_eye[0] = position.x;
    m_eye[1] = position.y;
    m_eye[2] = position.z;
    // the view from the body's place at the look-at
    float v[3]{m_lookAt[0] - m_eye[0], m_lookAt[1] - m_eye[1], m_lookAt[2] - m_eye[2]};
    if (len(v) > 1e-4f) norm(v), std::copy(v, v + 3, m_view);
    else std::copy(m_fwd, m_fwd + 3, m_view);
}

void FollowCamera::Matrix(float out[16]) const {
    // z = back (the view looks down -z), x = up x z, y = z x x
    float z[3]{-m_view[0], -m_view[1], -m_view[2]};
    float x[3]{z[2], 0, -z[0]};
    const float xl = std::hypot(x[0], x[2]);
    if (xl > 1e-6f) x[0] /= xl, x[2] /= xl;
    else x[0] = 1, x[2] = 0;
    const float y[3]{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    const float m[16]{x[0], x[1], x[2], 0, y[0], y[1], y[2], 0, z[0], z[1], z[2], 0, m_eye[0], m_eye[1], m_eye[2], 1};
    std::copy(m, m + 16, out);
}

float FollowCamera::Yaw() const { return yawOf(m_view); }

void FollowCamera::SetYaw(float yaw) {
    m_placed = false;
    fromYawPitch(yaw, pitchOf(m_fwd), m_fwd);
    for (int i = 0; i < 3; ++i) m_eye[i] = m_lookAt[i] - m_fwd[i] * m_dist;
    std::copy(m_fwd, m_fwd + 3, m_view);
}

namespace {

bool beginsWith(std::string_view name, std::string_view prefix) {
    return name.size() >= prefix.size() && ape::HashName(name.substr(0, prefix.size())) == ape::HashName(prefix);
}

bphys::Vec3 vector3(const std::array<float, 3>& v) { return {v[0], v[1], v[2]}; }

bphys::Quat viewRotation(bphys::Vec3 eye, bphys::Vec3 target) {
    const auto back = normalized(eye - target);
    const auto right = normalized(cross(std::fabs(back.y) < 0.999f ? bphys::Vec3{0, 1, 0} : bphys::Vec3{0, 0, 1}, back));
    const auto up = cross(back, right);
    return bphys::toQuat({{{right.x, up.x, back.x}, {right.y, up.y, back.y}, {right.z, up.z, back.z}}});
}

bphys::Vec3 angularDifference(const bphys::Quat& from, const bphys::Quat& to) {
    const auto delta = normalized(to * conj(from));
    const auto axis = delta.v();
    const float sine = len(axis);
    if (sine <= 1e-5f) return {};
    const float angle = 2.0f * std::atan2(sine, std::fabs(delta.w));
    return axis * (std::copysign(angle, delta.w) / sine);
}

}  // namespace

std::map<uint32_t, SplineCameraVolume> LoadSplineCameras(const world::World& world, const Tuning& tuning) {
    std::map<uint32_t, SplineCameraVolume> volumes;
    const auto& scene = world.Scene();
    constexpr std::string_view eyePrefix = "Spline_Camera_Pos", targetPrefix = "Spline_Camera_Tgt";
    for (const auto& in : scene.instances) {
        if (in.kind != "SPIS") continue;
        const bool eye = beginsWith(in.name, eyePrefix);
        if (!eye && !beginsWith(in.name, targetPrefix)) continue;
        auto spline = agl::LoadSceneSpline(scene, in.nameHash);
        if (spline.segments.empty()) continue;
        // FUN_00215128 uses the part of the trigger name after its underscore.
        const std::string suffix = in.name.substr((eye ? eyePrefix : targetPrefix).size());
        auto& volume = volumes[ape::HashName("TriggerCamera_" + suffix)];
        if (!eye) {
            volume.target = std::move(spline);
            continue;
        }
        volume.speed = tuning.Float("Camera.Spline.SpeedMax", 10);
        volume.interpolation = tuning.Float("Camera.Spline.SpeedInterp", 0.15f);
        volume.fov = tuning.Float("Camera.Spline.FOV", 53.5f);
        volume.enter = tuning.Float("Camera.Spline.EaseInTime", 1.5f);
        volume.leave = tuning.Float("Camera.Spline.EaseOutTime", 1.5f);
        if (in.chunk && scene.cooked)
            for (const auto& child : in.chunk->children) {
                if (child.name() != "TAG2") continue;
                const auto tag = hp::Tag2::parse(child.inlinePayload(scene.cooked->raw));
                if (!tag || tag->type() != ape::HashName("Spline")) continue;
                // FUN_00108af8 reads camera tuning from the eye spline's tag.
                volume.speed = tag->f(0xaf9edbbdu, volume.speed);
                volume.interpolation = tag->f(0x216839fbu, volume.interpolation);
                volume.fov = tag->f(ape::HashName("FOV"), volume.fov);
                volume.enter = tag->f(0xee3f6ae0u, volume.enter);
                volume.leave = tag->f(0x230a334du, volume.leave);
                // The paired ledge cameras use the ordinary projected target mode.
                if (tag->u8(0x791455e7u, 0)) spline = {};
                break;
            }
        volume.eye = std::move(spline);
        volume.length = 0;
        const size_t steps = volume.eye.segments.size() * 8;
        bphys::Vec3 last = vector3(volume.eye.Sample(0));
        for (size_t step = 1; step <= steps; ++step) {
            const auto point = vector3(volume.eye.Sample(float(step) / float(steps)));
            volume.length += len(point - last);
            last = point;
        }
    }
    std::erase_if(volumes, [](const auto& entry) { return entry.second.length <= 1e-5f; });
    return volumes;
}

void SplineCamera::Update(const SplineCameraVolume* volume, const std::array<float, 3>& focus,
                          const float fallback[16], float fallbackFov, float damping, float dt) {
    bphys::Vec3 eye{fallback[12], fallback[13], fallback[14]};
    bphys::Quat rotation = bphys::toQuat({{{fallback[0], fallback[4], fallback[8]},
                                          {fallback[1], fallback[5], fallback[9]},
                                          {fallback[2], fallback[6], fallback[10]}}});
    float fov = fallbackFov;
    if (volume != m_volume) {
        if (!Active()) {
            m_eye = m_targetEye = eye;
            m_rotation = m_targetRotation = rotation;
            m_fov = fallbackFov;
        }
        m_velocity = m_angularVelocity = {};
        m_fovVelocity = 0;
        m_remaining = volume ? volume->enter : m_volume->leave;
        m_volume = volume;
        if (volume) {
            const auto& projection = volume->target.segments.empty() ? volume->eye : volume->target;
            m_parameter = projection.Closest(focus);
        }
    }
    if (volume) {
        // FUN_00109b38 limits the speed along the eye spline after
        // easing the projected parameter from the subject.
        const auto& projection = volume->target.segments.empty() ? volume->eye : volume->target;
        const float target = projection.Closest(focus);
        const bool closed = volume->eye.Closed();
        const float delta = closed ? std::remainder(target - m_parameter, 1.0f) : target - m_parameter;
        const float maxStep = std::max(0.0f, volume->speed) * dt / volume->length;
        m_parameter += std::clamp(delta * easeK(volume->interpolation, dt), -maxStep, maxStep);
        m_parameter = closed ? m_parameter - std::floor(m_parameter) : std::clamp(m_parameter, 0.0f, 1.0f);
        eye = vector3(volume->eye.Sample(m_parameter));
        const auto aim = vector3(volume->target.segments.empty() ? focus : volume->target.Sample(target));
        if (len2(aim - eye) > 1e-5f) rotation = viewRotation(eye, aim);
        fov = volume->fov > 0 ? volume->fov : 55.0f;
    }
    if (m_remaining > 0 && dt > 0) {
        // FUN_000fb8fc applies the camera manager's position and rotation
        // springs over the remaining entry or exit blend time.
        const float frequency = 1.0f / (m_remaining >= 0.05f ? m_remaining : 1.325f);
        const float stiffness = 36 * frequency * frequency, resist = 9 * damping * frequency;
        const float inv = 1 / (1 + dt * (resist + dt * stiffness));
        const float k = stiffness * inv, c = (resist + dt * stiffness) * inv;
        const auto targetVelocity = (eye - m_targetEye) / dt;
        m_velocity += ((eye - m_eye) * k + (targetVelocity - m_velocity) * c) * dt;
        m_eye += m_velocity * dt;
        const auto angularTarget = angularDifference(m_targetRotation, rotation) / dt;
        m_angularVelocity += (angularDifference(m_rotation, rotation) * k + (angularTarget - m_angularVelocity) * c) * dt;
        const float angularSpeed = len(m_angularVelocity);
        if (angularSpeed > 1e-5f)
            m_rotation = normalized(bphys::axisAngle(m_angularVelocity / angularSpeed, angularSpeed * dt) * m_rotation);
        m_fovVelocity += ((fov - m_fov) * k - m_fovVelocity * c) * dt;
        m_fov += m_fovVelocity * dt;
        m_remaining = std::max(0.0f, m_remaining - dt);
    } else {
        m_eye = eye;
        m_rotation = rotation;
        m_fov = fov;
    }
    m_targetEye = eye;
    m_targetRotation = rotation;
}

void SplineCamera::Ease(const float view[16], float fov, float time) {
    m_volume = nullptr;
    m_eye = m_targetEye = {view[12], view[13], view[14]};
    m_rotation = m_targetRotation = bphys::toQuat({{{view[0], view[4], view[8]},
                                                     {view[1], view[5], view[9]},
                                                     {view[2], view[6], view[10]}}});
    m_fov = fov;
    m_velocity = m_angularVelocity = {};
    m_fovVelocity = 0;
    m_remaining = std::max(0.0f, time);
}

void SplineCamera::Matrix(float out[16]) const {
    const auto basis = bphys::fromQuat(m_rotation);
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row) out[col * 4 + row] = basis.m[row][col];
        out[col * 4 + 3] = 0;
    }
    out[12] = m_eye.x;
    out[13] = m_eye.y;
    out[14] = m_eye.z;
    out[15] = 1;
}

}  // namespace cane::sly4
