#include "debris.h"

#if BENTLEY_AGL && BENTLEY_PHYSICS
#include <algorithm>
#include <array>
#include <cmath>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/rng.h"
#include "../world/world.h"
#include "director.h"

namespace game {
namespace {

using world::Mat4;
using V3 = std::array<float, 3>;

V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 mul(V3 a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a) {
    const float l = len(a);
    return l > 1e-6f ? mul(a, 1.0f / l) : V3{0, 0, 0};
}
V3 colOf(const Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }
std::string attr(const ape::XmbNode& node, const char* name) {
    const char* value = node.GetString(ape::HashName(name));
    return value ? value : "";
}
float fattr(const ape::XmbNode& node, const char* name, float fallback) {
    float value = fallback;
    node.GetFloat(ape::HashName(name), &value, fallback);
    return value;
}
bphys::Quat quatOf(const Mat4& m) {
    bphys::Mat3 rotation;
    for (int column = 0; column < 3; ++column) {
        const V3 axis = norm(colOf(m, column));
        for (int row = 0; row < 3; ++row) rotation.m[row][column] = axis[row];
    }
    return bphys::toQuat(rotation);
}

}  // namespace

void Debris::Spawn(bphys::World& physics, Director& d, const ape::XmbNode& a, const char* trace) {
    // FUN_00065b20 composes the chunk transform and radial launch, then the Item
    // constructor installs those vectors as linear and angular velocities.
    if (!m_template.shape) return;
    world::World& w = world::Current();
    const world::Entity* reference = w.Get(d.Object(attr(a, "RefObject")));
    const Mat4 ref = reference ? reference->world : Mat4{};
    V3 impulseOffset{}, angularLimit{};
    const float zero[3]{};
    a.GetVec3(ape::HashName("ImpulseOffset"), impulseOffset.data(), zero);
    a.GetVec3(0x425e8628u, angularLimit.data(), zero);
    const V3 impulseCenter = ref.point(impulseOffset);
    const float impulse = fattr(a, "Impulse", 0), impulseRand = fattr(a, "ImpulseRand", 0);
    constexpr float rad = 0.017453292f;
    auto& rng = ape::GameRng();
    for (ape::XmbNode c = a.FirstChild("Chunk"); c; c = c.NextSibling("Chunk")) {
        const world::EntityDef* def = w.Def(attr(c, "Def"));
        if (!def || attr(def->node, "colObjName") != m_template.name) continue;
        V3 offset{}, angles{};
        c.GetVec3(ape::HashName("OffsetPos"), offset.data(), zero);
        c.GetVec3(ape::HashName("OffsetRot"), angles.data(), zero);
        const bphys::Quat local = bphys::axisAngle({0, 1, 0}, angles[1] * rad) *
                                  bphys::axisAngle({0, 0, 1}, angles[2] * rad) *
                                  bphys::axisAngle({1, 0, 0}, angles[0] * rad);
        const V3 position = ref.point(offset);
        const bphys::Quat orientation = quatOf(ref) * local;
        world::Qs pose;
        pose.t = position;
        pose.r = {orientation.x, orientation.y, orientation.z, orientation.w};
        world::Entity* chunk = w.Spawn(def->name, world::FromQs(pose));
        if (!chunk) continue;

        const float speed = impulse + impulseRand * (2 * rng.Unit() - 1);
        V3 direction = sub(position, impulseCenter);
        if (std::fabs(speed) >= 1e-5f && len(direction) < 1e-5f)
            direction = {2 * rng.Unit() - 1, 2 * rng.Unit() - 1, 2 * rng.Unit() - 1};
        const V3 velocity = mul(norm(direction), speed);
        bphys::BodyCinfo body = m_template;
        body.position = {position[0], position[1], position[2]};
        body.rotation = orientation;
        body.linearVelocity = {velocity[0], velocity[1], velocity[2]};
        for (size_t axis = 0; axis < 3; ++axis)
            body.angularVelocity[axis] = angularLimit[axis] * rad * (2 * rng.Unit() - 1);
        // The Item factory replaces these two fields from the asset template.
        body.centerOfMassLocal = {};
        body.inertiaInvLocal = {1, 1, 1};
        body.mass = fattr(def->node, "Mass", body.mass);
        body.material.friction = fattr(def->node, "Friction", body.material.friction);
        body.material.restitution = fattr(def->node, "Restitution", body.material.restitution);
        body.linearDamping = bphys::halfToFloat(bphys::floatToHalf(fattr(def->node, "LinearDamping", body.linearDamping)));
        body.angularDamping = bphys::halfToFloat(bphys::floatToHalf(fattr(def->node, "AngularDamping", body.angularDamping)));
        body.gravityFactor = bphys::halfToFloat(bphys::floatToHalf(fattr(def->node, "GravityScalar", body.gravityFactor)));
        body.quality = bphys::Quality::Debris;
        body.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(CollisionLayer, m_group);
        m_group = m_group == 0xffff ? 0x100 : m_group + 1;
        const float lifetime = fattr(def->node, "LifetimeMax", -1), fade = fattr(def->node, "fadeOutTime", 0);
        m_chunks.push_back({chunk->id, physics.addBody(body), lifetime, fade});
        ape::TraceCall(trace, "%s %.4f %.4f %.4f vel %.4f %.4f %.4f @%d", def->name.c_str(),
                       position[0], position[1], position[2], velocity[0], velocity[1], velocity[2], ape::Frame());
    }
}

void Debris::Update(bphys::World& physics, float dt) {
    world::World& w = world::Current();
    std::erase_if(m_chunks, [&](Chunk& chunk) {
        world::Entity* entity = w.Get(chunk.entity);
        const bphys::Body* body = physics.body(chunk.body);
        chunk.age += dt;
        if (!entity || !body || (chunk.lifetime >= 0 && chunk.age >= chunk.lifetime + chunk.fade)) {
            if (entity) w.Remove(chunk.entity);
            physics.removeBody(chunk.body);
            return true;
        }
        if (chunk.fade > 0 && chunk.lifetime >= 0 && chunk.age > chunk.lifetime)
            w.SetAlpha(*entity, 1.0f - (chunk.age - chunk.lifetime) / chunk.fade);
        world::Qs pose;
        pose.t = {body->xf.t.x, body->xf.t.y, body->xf.t.z};
        pose.r = {body->xf.r.x, body->xf.r.y, body->xf.r.z, body->xf.r.w};
        w.SetTransform(*entity, world::FromQs(pose));
        return false;
    });
}

}  // namespace game
#endif
