// Bentley's RC car (see rccar.h for the retail functions)
#include "rccar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "player.h"

namespace cane::sly4 {
namespace {
using bphys::Vec3;
constexpr float kDeg = 0.017453292f;

// FUN_004a8458: cur + (target - cur) (1 - (1 - d)^(dt 60))
float interp(float cur, float target, float d, float dt) {
    return cur + (target - cur) * (1.0f - std::pow(1.0f - d, dt * 60.0f));
}
float clampf(float v, float lo, float hi) { return std::min(hi, std::max(lo, v)); }
// moves v toward 0 by step (FUN_0024a4d0's decelerations)
float toward0(float v, float step) { return v > step ? v - step : v < -step ? v + step : 0.0f; }
// the speed tables: x over (0, MaxSpeed, turbo speed), the values lerped between
float table(const float v[3], float x, float maxSpeed, float turboSpeed) {
    if (x < 0) return v[0];
    if (x > turboSpeed) return v[2];
    const float knots[3]{0, maxSpeed, turboSpeed};
    for (int i = 0; i < 2; ++i)
        if (x <= knots[i + 1]) {
            const float t = clampf((x - knots[i]) / (knots[i + 1] - knots[i]), 0, 1);
            return v[i] + (v[i + 1] - v[i]) * t;
        }
    return v[0];
}
// FUN_001007d0: from turned toward to by at most angle (radians); unit vectors
Vec3 rotateToward(float angle, const Vec3& from, const Vec3& to) {
    const float c = clampf(bphys::dot(from, to), -1, 1);
    const float between = std::acos(c);
    if (between <= angle || between < 1e-6f) return to;
    Vec3 axis = bphys::cross(from, to);
    if (bphys::len2(axis) < 1e-12f) axis = bphys::perpendicular(from);
    return bphys::rotate(bphys::axisAngle(bphys::normalized(axis), angle), from);
}
// FUN_00553e98 + FUN_00554270: the rows turned about their own up by yaw (row vectors: A = RotY(yaw) A)
void yawLocal(float yaw, Vec3& right, const Vec3& up, Vec3& fwd) {
    (void)up;
    const float c = std::cos(yaw), s = std::sin(yaw);
    const Vec3 r = right * c - fwd * s, f = right * s + fwd * c;
    right = r, fwd = f;
}
bphys::Quat basisQuat(const Vec3& right, const Vec3& up, const Vec3& fwd) {
    bphys::Mat3 m;
    for (int i = 0; i < 3; ++i) {
        m.m[0][i] = i == 0 ? right.x : i == 1 ? up.x : fwd.x;
        m.m[1][i] = i == 0 ? right.y : i == 1 ? up.y : fwd.y;
        m.m[2][i] = i == 0 ? right.z : i == 1 ? up.z : fwd.z;
    }
    return bphys::toQuat(m);
}
}  // namespace

void RcCarDef::Read(const ape::XmbNode& node) {
    *this = RcCarDef{};
    if (!node) return;
    valid = true;
    if (const char* n = node.GetString("Name")) name = n;
    const auto f = [&](uint32_t h, float& v) { node.GetFloat(h, &v, v); };
    f(ape::HashName("Mass"), mass);
    node.GetVec3(ape::HashName("ColSize"), colSize, colSize);
    f(0x08de1355u, sphereSink);
    f(0xcedd3816u, gravityScalar);
    f(ape::HashName("MaxSpeed"), maxSpeed);
    f(0x34fdb56bu, accelInterp);
    f(ape::HashName("maxAcceleration"), maxAccel);
    f(0x8659c161u, turboSpeed);
    f(0xb2858f69u, turboInterp);
    f(0x80bf8e06u, turboAccel);
    node.GetBool(0x48bc6763u, &turboEnabled, turboEnabled);
    f(0xf477b0acu, coastDecel);
    f(0x985f9b85u, airDecel);
    f(0x985f5d44u, brakeDecel);
    f(0x7701a7e3u, steerAngle[0]), f(0xb4da8649u, steerAngle[1]), f(0x69458c5cu, steerAngle[2]);
    f(0xbced0d42u, steerRate[0]), f(0x2d820fe8u, steerRate[1]), f(0xe0c6d2ddu, steerRate[2]);
    f(0xf153d684u, turboMinPower);
    f(0x834837a3u, turboStartCost);
    f(0x281281d6u, turboDrain);
    f(0xc6b383e2u, wallTurnRate[0]), f(0xdf855e88u, wallTurnRate[1]), f(0x0fcf303du, wallTurnRate[2]);
    reticle = "FX_RCCarReticle";
    if (const char* s = node.GetString(0x6350bdb4u)) reticle = s;
    if (const char* s = node.GetString("TurboScript")) turboScript = s;
    if (const char* s = node.GetString("HornScript")) hornScript = s;
    if (const char* s = node.GetString("DisguiseDef")) disguiseDef = s;
}

RcCar::~RcCar() { Destroy(); }

bool RcCar::Create(bphys::World& phys, const ape::XmbNode& def, const float pos[3], float yaw, uint32_t filter, Host host) {
    Destroy();
    m_def.Read(def);
    if (!m_def.valid) return false;
    m_phys = &phys;
    m_host = std::move(host);
    using namespace bphys;
    // FUN_00247068: the sphere (r = min(x, z) / 2, its centre r - sink up) and the box (half ColSize, half its height up)
    const float* cs = m_def.colSize;
    m_sphereR = std::min(cs[0], cs[2]) * 0.5f;
    std::vector<CompoundShape::Child> parts;
    parts.push_back({std::make_shared<SphereShape>(m_sphereR), {{}, {0, m_sphereR - m_def.sphereSink, 0}}});
    parts.push_back({std::make_shared<BoxShape>(Vec3{cs[0] * 0.5f, cs[1] * 0.5f, cs[2] * 0.5f}, 0),
                     {{}, {0, cs[1] * 0.5f, 0}}});
    BodyCinfo ci;
    ci.name = "RcCar";
    ci.shape = std::make_shared<CompoundShape>(std::move(parts));
    // hkpCharacterRigidBody: a character motion (no rotation from contacts), its own gravity (FUN_00248470), no friction
    // (the hkpCharacterRigidBodyCinfo default)
    ci.motion = MotionType::Character;
    ci.quality = Quality::Character;
    ci.mass = m_def.mass;
    ci.gravityFactor = 0;
    ci.deactivationClass = 0;
    ci.material.friction = 0;
    ci.material.restitution = 0;
    ci.collisionFilterInfo = filter;
    m_pos = {pos[0], pos[1], pos[2]};
    m_up = {0, 1, 0};
    m_fwd = {std::sin(yaw), 0, std::cos(yaw)};
    m_right = bphys::cross(m_up, m_fwd);
    m_wantRight = m_right, m_wantUp = m_up, m_wantFwd = m_fwd;
    ci.position = m_pos;
    ci.rotation = basisQuat(m_right, m_up, m_fwd);
    m_body = phys.addBody(ci);
    m_vel = m_prevVel = m_leanVel = {};
    m_speed = m_steer = m_throttle = m_lean = m_push = m_airTime = 0;
    m_tiltRate = 90;
    m_turbo = false;
    m_dir = 0;
    m_lifeState = m_turboState = 0;
    m_fireT = 0;
    // the scripts the entity starts (FUN_00247ab8 / its spawn: TurboScript at +0x548, HornScript at +0x154): at the
    // first Update (the car is attached while the player is placed, before the job hands the player its script
    // host, so starting them here never did)
    m_scriptsStarted = false;
    return true;
}

void RcCar::startScripts() {
    if (m_scriptsStarted || !m_host.start || (m_host.ready && !m_host.ready())) return;
    m_scriptsStarted = true;
    if (!m_def.turboScript.empty()) m_turboFx = m_host.start(m_def.turboScript);
    if (!m_def.hornScript.empty()) m_hornFx = m_host.start(m_def.hornScript);
}

void RcCar::Destroy() {
    if (m_host.end) {
        if (m_turboFx) m_host.end(m_turboFx);
        if (m_hornFx) m_host.end(m_hornFx);
    }
    m_turboFx = m_hornFx = nullptr;
    if (m_phys && m_body != bphys::kNoBody) m_phys->removeBody(m_body);
    m_body = bphys::kNoBody;
    m_phys = nullptr;
}

void RcCar::Place(const float pos[3], float yaw) {
    m_pos = {pos[0], pos[1], pos[2]};
    m_up = {0, 1, 0};
    m_fwd = {std::sin(yaw), 0, std::cos(yaw)};
    m_right = bphys::cross(m_up, m_fwd);
    m_wantRight = m_right, m_wantUp = m_up, m_wantFwd = m_fwd;
    m_vel = m_prevVel = {};
    m_speed = 0;
    if (m_phys && m_body != bphys::kNoBody) {
        m_phys->setTransform(m_body, {basisQuat(m_right, m_up, m_fwd), m_pos});
        m_phys->setLinearVelocity(m_body, {});
        m_phys->setAngularVelocity(m_body, {});
    }
}

void RcCar::Matrix(float out[16]) const {
    const Vec3 c[4]{m_right, m_up, m_fwd, m_pos};
    for (int i = 0; i < 4; ++i) out[i * 4] = c[i].x, out[i * 4 + 1] = c[i].y, out[i * 4 + 2] = c[i].z, out[i * 4 + 3] = i == 3 ? 1.0f : 0.0f;
}

// vf5 0x24c230 + FUN_0024bd80
void RcCar::post(float dt) {
    const bphys::Body* b = m_phys->body(m_body);
    if (!b) return;
    // FUN_0024b064: the entity matrix from the body
    const bphys::Mat3 r = bphys::fromQuat(b->xf.r);
    m_right = r.col(0), m_up = r.col(1), m_fwd = r.col(2), m_pos = b->xf.t;
    // the step's change of the velocity at most 5 m/s^2; the body keeps the limited velocity
    m_prevVel = m_vel;
    const Vec3 delta = b->linVel - m_vel;
    m_vel = b->linVel;
    const float rate = bphys::len(delta) / dt;
    if (rate > 5.0f) {
        m_vel = m_prevVel + delta * (5.0f / rate);
        m_phys->setLinearVelocity(m_body, m_vel);
    }
    // FUN_0024bd80: the character body's checkSupport (down) and the step push. The contacts within the support
    // distance (hkpCharacterRigidBodyCinfo: 0.1) below the body; supported within the max slope (its default pi / 3),
    // sliding on a steeper one, else in the air.
    std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>> contacts;
    m_phys->getClosestPoints(m_body, 0.1f, contacts, ~(1u << Player::kLayerTrigger));
    const float* cs = m_def.colSize;
    const float radius = std::min(cs[0], cs[2]) * 0.5f;
    const Vec3 centre = m_pos + m_up * (radius - m_def.sphereSink);
    const float far2 = (radius + 0.05f) * (radius + 0.05f);
    const float flat = std::cos(0.2617994f);
    Vec3 support, wall;
    int supportCount = 0, steep = 0;
    float gap = 1e9f;
    for (const auto& [id, cp] : contacts) {
        const bphys::Body* other = m_phys->body(id);
        if (!other || other->trigger) continue;
        const Vec3 n = cp.normal;   // (from the other body to the car)
        // the step push: a flat contact above the origin, away from the sphere: drive away from it
        const Vec3 d = cp.position - centre;
        if (bphys::len2(d) > far2 && bphys::dot(m_up, n) > flat && cp.position.y >= m_pos.y)
            m_push = bphys::dot(m_fwd, d) > 0 ? -1.0f : 1.0f;
        // the contact callback 0x24ddd0: the steep contacts' normals (|n.y| < sin 30) summed for the wall normal
        if (std::fabs(n.y) < 0.5f && cp.distance <= 0) wall = wall + n;
        if (n.y > 0) {
            if (n.y >= std::cos(1.0471976f)) support = support + n, ++supportCount, gap = std::min(gap, cp.distance);
            else ++steep;
        }
    }
    int state = supportCount ? 2 : steep ? 1 : 0;
    if (state) m_normal = bphys::normalized(supportCount ? support : Vec3{0, 1, 0});
    if (state == 1) {
        Vec3 s;
        for (const auto& [id, cp] : contacts)
            if (cp.normal.y > 0) s = s + cp.normal;
        if (bphys::len2(s) > 1e-8f) m_normal = bphys::normalized(s);
    }
    m_supported = state == 2;
    // (hkpSurfaceInfo::m_surfaceDistanceExcess at +0x1f0: how far the supporting surface is below the car)
    m_excess = m_supported ? std::max(0.0f, gap) : 0.0f;
    m_sliding = state == 1;
    if (state) m_airTime = 0;
    else m_airTime += dt;
    // the wanted orientation = the entity's; the wall normal from the step's sum
    m_wantRight = m_right, m_wantUp = m_up, m_wantFwd = m_fwd;
    m_wall = bphys::len2(wall) > 1e-10f ? bphys::normalized(wall) : Vec3{};
}

// FUN_0024c860
void RcCar::tilt(float dt) {
    if (!m_supported && !m_sliding) {
        m_tiltRate = 90;
        if (m_airTime > 0.4f) {
            m_wantUp = rotateToward(dt * 0.7853982f, m_up, {0, 1, 0});
            m_wantRight = bphys::normalized(bphys::cross(m_wantUp, m_wantFwd));
            m_wantFwd = bphys::cross(m_wantRight, m_wantUp);
        }
        return;
    }
    Vec3 target = m_normal;
    if (dt > 0.001f) {
        const float side = clampf(bphys::dot(m_right, (m_vel - m_leanVel) * (1.0f / dt)), -1, 1);
        m_lean = interp(m_lean, side * -0.15f, 0.03f, dt);
        m_leanVel = m_vel;
        target = target + m_right * m_lean;
    }
    target = bphys::normalized(target);
    Vec3 up = rotateToward(m_tiltRate * kDeg * dt, m_up, target);
    m_tiltRate = bphys::len2(m_vel) <= 1.0f ? interp(m_tiltRate, 0, 0.1f, dt) : 90.0f;
    up = rotateToward(0.7853982f, {0, 1, 0}, up);
    m_wantUp = up;
    m_wantRight = bphys::normalized(bphys::cross(m_wantUp, m_wantFwd));
    m_wantFwd = bphys::cross(m_wantRight, m_wantUp);
}

// FUN_0024a4d0 (the input record's buttons: Cross 4 drive, Square 0x10 reverse, L1 0x20000 / 0x10000 turbo)
void RcCar::drive(float dt, const PlayerInput& in) {
    m_throttle = in.jumpHeld ? 1.0f : in.squareHeld ? -1.0f : 0.0f;
    m_dir = in.jumpHeld ? 1 : in.squareHeld ? 2 : 0;
    const float power = m_host.power ? m_host.power() : 0;
    if (!m_turbo) {
        if (m_def.turboEnabled && m_def.turboSpeed > 0 && power >= m_def.turboMinPower && power >= m_def.turboStartCost &&
            m_throttle > 0 && in.l1) {
            m_turbo = true;
            if (m_host.spend) m_host.spend(m_def.turboStartCost);
        }
    } else {
        const float left = std::max(0.0f, power - m_def.turboDrain * dt);
        if (m_host.spend) m_host.spend(power - left);
        if (left <= 0.01f || !in.l1Held) m_turbo = false;
    }
    // the tables' speed: the velocity along the forward axis
    const float x = std::fabs(bphys::dot(m_vel, m_fwd));
    const float angle = table(m_def.steerAngle, x, m_def.maxSpeed, m_def.turboSpeed);
    const float steerTarget = -(angle * kDeg * in.moveX);
    const float rate = table(m_def.steerRate, x, m_def.maxSpeed, m_def.turboSpeed) * kDeg * dt;
    m_steer = clampf(steerTarget, m_steer - rate, m_steer + rate);
    float speed = m_speed;
    // into a wall: turned along it, slowed by how square the hit is
    if (std::fabs(speed) > 2.0f) {
        const float wl = m_wall.x * m_wall.x + m_wall.z * m_wall.z;
        if (std::fabs(wl) >= 1e-5f) {
            const float inv = 1.0f / std::sqrt(wl);
            const Vec3 w{m_wall.x * inv, 0, m_wall.z * inv};
            const Vec3 f = speed < 0 ? m_fwd * -1.0f : m_fwd;
            const float d = bphys::dot(f, w);
            if (d < 0) {
                if (std::sin(-1.3089969f) < d) {
                    const Vec3 r = m_speed < 0 ? m_right * -1.0f : m_right;
                    float turn = table(m_def.wallTurnRate, x, m_def.maxSpeed, m_def.turboSpeed) * kDeg * dt;
                    if (bphys::dot(r, w) < 0) turn = -turn;
                    yawLocal(turn * std::fabs(d), m_wantRight, m_wantUp, m_wantFwd);
                }
                speed = interp(speed, speed * clampf(d + 1.0f, 0, 1), 0.1f, dt);
                m_speed = speed;
            }
        }
    }
    if (!m_supported) {
        if (!m_sliding) {
            // the air: the horizontal speed decays, the vertical kept
            const float vy = m_vel.y;
            Vec3 h{m_vel.x, 0, m_vel.z};
            const float hl = bphys::len(h);
            float s = bphys::dot(m_fwd, h) < 0 ? -hl : hl;
            s = toward0(s, m_def.airDecel * dt);
            m_speed = s;
            const float a = std::fabs(s);
            m_vel = a >= 0.01f ? h * (a / hl) : Vec3{};
            m_vel.y = vy;
        } else {
            m_speed = toward0(speed, m_def.coastDecel * dt);
        }
        return;
    }
    if (std::fabs(m_push) >= 0.1f) {
        m_throttle = clampf(m_push, -1, 1);
        m_push = 0;
    }
    float result;
    if (std::fabs(m_throttle) < 0.1f) {
        result = toward0(speed, m_def.coastDecel * dt);
    } else {
        const float target = m_throttle * (m_turbo ? m_def.turboSpeed : m_def.maxSpeed);
        if (speed * target < -0.1f) {
            result = toward0(speed, m_def.brakeDecel * dt);
        } else if (!m_turbo) {
            if (std::fabs(speed) < std::fabs(target)) {
                result = interp(speed, target, m_def.accelInterp, dt);
                result = clampf(result, speed - m_def.maxAccel * dt, speed + m_def.maxAccel * dt);
            } else {
                const float c = m_def.coastDecel * dt;
                result = speed > target + c ? speed - c : speed < target - c ? speed + c : target;
            }
        } else {
            result = interp(speed, target, m_def.turboInterp, dt);
            result = clampf(result, speed - m_def.turboAccel * dt, speed + m_def.turboAccel * dt);
        }
    }
    m_speed = result;
    m_vel = m_fwd * result;
    // the turn: the steering angle over the wheelbase (ColSize.z - 0.2, at least 0.1)
    const float yaw = std::atan2(std::sin(m_steer) * m_speed * dt, std::max(0.1f, m_def.colSize[2] - 0.2f));
    yawLocal(yaw, m_wantRight, m_wantUp, m_wantFwd);
}

// FUN_00248bb0 (the lifetime) and FUN_00248958 (the turbo script): the drive states, the end state of a start one first
void RcCar::scripts() {
    const bool ground = m_supported || m_sliding;
    const uint32_t groundStates[3]{0x002237d4u, 0xce2e6b3du, 0x594b024bu};   // idle, startDriveForward / Backward
    const uint32_t airStates[3]{0xe15d38c8u, 0xe15d38c8u, 0xab6ada7au};      // startDrive{Forward,Forward,Backward}InAir
    const auto endOf = [](uint32_t s) -> uint32_t {
        switch (s) {
        case 0xce2e6b3du: return 0x9b04be36u;   // endDriveForward
        case 0x594b024bu: return 0x273f0e72u;   // endDriveBackward
        case 0xe15d38c8u: return 0x4090d96fu;   // endDriveForwardInAir
        case 0xab6ada7au: return 0x32ab4eb3u;   // endDriveBackwardInAir
        case 0x7d22e5cdu: return 0x7a29a6b4u;   // startOff -> endOff
        default: return 0;
        }
    };
    const auto hashState = [](uint32_t h) {
        static char buf[16];
        std::snprintf(buf, sizeof buf, "#%08x", h);
        return buf;
    };
    const uint32_t life = (ground ? groundStates : airStates)[m_dir];
    if (life != m_lifeState && m_host.lifetime) {
        const uint32_t e = endOf(m_lifeState);
        if (e && e != 0x7a29a6b4u) m_host.lifetime(hashState(e));
        m_lifeState = life;
        m_host.lifetime(hashState(life));
    }
    m_lifeState = life;
    if (m_turboFx) {
        const uint32_t want = !m_turbo ? 0x7d22e5cdu : life;
        if (want != m_turboState) {
            const uint32_t e = endOf(m_turboState);
            if (e && m_host.state) m_host.state(m_turboFx, hashState(e));
            m_turboState = want;
            if (m_host.state) m_host.state(m_turboFx, hashState(want));
        }
    }
}

// FUN_00248470
void RcCar::gravityAndVelocity(float dt, const Vec3& worldG) {
    if (dt <= 0.001f) return;
    const Vec3 g = worldG * m_def.gravityScalar;
    if (!m_supported) {
        if (!m_sliding) m_vel = m_vel + g * dt;
        else {
            const Vec3 gd = g * dt;
            m_vel = m_vel + gd - m_normal * bphys::dot(gd, m_normal);
        }
    }
    else {
        // supported: the support's distance excess pulls down, at most |g.y| dt
        const float pull = std::clamp(m_excess / dt, 0.0f, std::fabs(g.y) * dt);
        m_vel.y -= pull;
    }
    m_phys->activate(m_body);
    m_phys->setLinearVelocity(m_body, m_vel);
    // the angular velocity that turns the body to the wanted orientation within the step
    const bphys::Body* b = m_phys->body(m_body);
    if (!b) return;
    const bphys::Quat want = basisQuat(m_wantRight, m_wantUp, m_wantFwd);
    bphys::Quat q = bphys::normalized(want * bphys::conj(b->xf.r));
    if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
    const float s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    Vec3 w;
    if (s > 1e-7f) {
        const float a = 2.0f * std::atan2(s, q.w);
        w = Vec3{q.x, q.y, q.z} * (a / s / dt);
    }
    m_phys->setAngularVelocity(m_body, w);
}

void RcCar::Update(float dt, const PlayerInput& in, bool control, const Vec3& gravity) {
    if (!m_phys || m_body == bphys::kNoBody || dt <= 0) return;
    static const bool trace = std::getenv("SLY4_RCCAR_TRACE") != nullptr;
    startScripts();
    post(dt);
    tilt(dt);
    const PlayerInput none{};
    const PlayerInput& use = control ? in : none;
    drive(dt, use);
    // the gun (FUN_0024a2e0): R1 held once the car has run 0.25 s; the reticle on the targeting's first target
    m_fireT += dt;
    m_fire = use.sprint && m_fireT >= 0.25f;
    scripts();
    // the horn: Circle pressed sends the horn script "on" (its own state machine plays the horn, "off" after 1 s)
    if (use.circle && m_hornFx && m_host.state && !(m_host.inState && m_host.inState(m_hornFx, "on"))) m_host.state(m_hornFx, "on");
    gravityAndVelocity(dt, gravity);
    if (trace)
        std::fprintf(stderr, "rccar: pos %.3f %.3f %.3f vel %.3f %.3f %.3f speed %.3f steer %.3f sup %d slide %d air %.2f turbo %d\n",
                     m_pos.x, m_pos.y, m_pos.z, m_vel.x, m_vel.y, m_vel.z, m_speed, m_steer, m_supported, m_sliding, m_airTime,
                     m_turbo);
}

}  // namespace cane::sly4
