#include "actors.h"

#include "awards.h"
#include "progress.h"

#include "agl/agl_internal.h"
#include "director.h"
#include "name_hash.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <utility>

namespace cane::sly4 {
namespace {

using bphys::Vec3;

constexpr float kRadians = std::numbers::pi_v<float> / 180.0f;
constexpr uint32_t kArmsLayer = ape::HashName("RobotArms");
// FUN_004a3210 traces the preview without a layer filter. The armed BRemote uses the projectile layer.
constexpr uint32_t kBombRayFilter = 0;
constexpr uint32_t kBombLayer = 6;

Vec3 throwPivot(const Player& player) {
    const float* feet = player.Position();
    // FUN_001440c0 adds twice the character proxy's local height before transforming.
    return {feet[0], 2.0f * player.BodyCentre().y - feet[1], feet[2]};
}
constexpr const char* kBombDef[] = {
    "Bentley_Bomb_Explosive", "Bentley_Bomb_Sleep", "Bentley_Bomb_Electric",
    "Bentley_Bomb_Confusion", "Bentley_Bomb_Shrink"
};

Vec3 tunedVector(const Tuning& t, const char* key, Vec3 fallback) {
    if (!t.Has(key)) return fallback;
    const auto value = t.Vec3(key);
    return {value[0], value[1], value[2]};
}

float attribute(const world::World& w, const world::EntityDef* def, uint32_t key, float fallback) {
    for (int depth = 0; def && def->node && depth < 8; ++depth) {
        float value;
        if (def->node.GetFloat(key, &value, fallback) == 0) return value;
        const char* parent = def->node.GetString("FROM");
        def = parent ? w.Def(parent) : nullptr;
    }
    return fallback;
}

void updateRate(float& rate, float input, float limit, float accel, float damping, float dt) {
    rate = std::clamp(rate * std::pow(1.0f - damping, dt * 60.0f) + input * accel * dt, -limit, limit);
}

world::Mat4 oriented(Vec3 position, Vec3 side, Vec3 up, Vec3 forward) {
    auto pose = world::Translate({position.x, position.y, position.z});
    for (int row = 0; row < 3; ++row) {
        pose.at(row, 0) = side[row];
        pose.at(row, 1) = up[row];
        pose.at(row, 2) = forward[row];
    }
    return pose;
}

void tintArc(world::World& w, const world::Entity& arc, const uint8_t rgba[4]) {
    auto* render = w.Render();
    if (!render) return;
    for (const auto& part : arc.parts) {
        if (part.instance < 0) continue;
        const auto& instance = render->instances[size_t(part.instance)];
        if (instance.model < 0) continue;
        const auto& model = render->models[size_t(instance.model)];
        for (int prim : model.prims) {
            const int material = render->prims[size_t(prim)].material;
            if (material < 0) continue;
            const auto* source = render->materials[size_t(material)].src;
            if (source) agl::SetMaterialColour(*render, source->nameHash, rgba);
        }
    }
}

// FUN_004a3210 resamples the flight into the arc mesh's authored bone chain.
void poseArc(world::World& w, world::Entity& arc, const auto& flight,
             float duration, Vec3 end, Vec3 side) {
    auto* render = w.Render();
    if (!render) return;
    const Vec3 origin = flight(0);
    arc.boundRadius = bphys::len(end - origin);
    w.SetTransform(arc, world::Translate({origin.x, origin.y, origin.z}));
    for (auto& part : arc.parts) {
        if (part.instance < 0) continue;
        const auto& instance = render->instances[size_t(part.instance)];
        if (instance.model < 0) continue;
        const auto geom = w.Scene().geoms.find(render->models[size_t(instance.model)].geomHash);
        if (geom == w.Scene().geoms.end() || geom->second.bones.size() < 2) continue;
        const auto& bones = geom->second.bones;
        const auto local = instance.world.inverse();
        std::vector<float> rows(bones.size() * 12);
        Vec3 previous = origin;
        for (size_t i = 0; i < bones.size(); ++i) {
            const hp::Bone& bone = bones[i];
            const size_t segment = std::max<size_t>(1, i);
            const float t = duration * float(segment) / float(bones.size() - 1);
            const Vec3 next = segment + 1 == bones.size() ? end : flight(t);
            const Vec3 delta = next - previous;
            const Vec3 forward = bphys::normalized(delta);
            const Vec3 up = bphys::cross(forward, side);
            const auto& a = bones[segment - 1].position;
            const auto& b = bones[segment].position;
            const float bindLength = std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
            const float scale = bphys::len(delta) / std::max(bindLength, 1e-6f);
            const auto at = oriented(i == 0 ? previous : next, side * scale, up * scale, forward * scale);
            const auto bind = world::FromTransform(hp::Transform::fromBasis(bone.xBasis, bone.zBasis, bone.position, {1, 1, 1}));
            const auto skin = local * at * bind.inverse();
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c)
                    rows[i * 12 + size_t(r * 4 + c)] = skin.at(r, c);
            if (i != 0) previous = next;
        }
        part.skinBones.clear();
        agl::SetBones(*render, part.instance, rows.data(), int(bones.size()));
    }
}

void playArms(world::World& w, world::Entity& e, const char* clip, bool loop = false) {
    w.PlayLayer(e, kArmsLayer, clip, 1.0f, 0.25f, loop ? world::EndState::Loop : world::EndState::Authored);
}

bool armsFinished(const world::World& w, const world::Entity& e) {
    const auto* layer = w.FindLayer(e, kArmsLayer);
    return !layer || !layer->player.clip || layer->player.done;
}

}  // namespace

// (rstate 4 -> 0 for the planted remote: the held bomb removed, arm 1 let go -- the wheelchair's arm state then plays
// ChargeFinish; the thrown one's clips stop)
void Actors::cancelBomb(int owner) {
    const auto it = m_bombHands.find(owner);
    if (it == m_bombHands.end()) return;
    const BombHand hand = it->second;
    m_bombHands.erase(it);
    world::World& w = *m_host.world;
    if (w.Get(hand.arc)) w.Remove(hand.arc);
    if (w.Get(hand.indicator)) w.Remove(hand.indicator);
    if (w.Get(hand.held)) w.Remove(hand.held);
    if (hand.armAsked && m_host.player && m_host.player->EntityId() == owner) {
        m_host.player->SetArmWeight(1, 0);
        m_host.player->ArmRequest(1, false);
    } else if (auto* e = w.Get(owner)) {
        w.StopLayer(*e, kArmsLayer, 0.25f);
    }
}

void Actors::BombInput(PlayerInput& in, float dt, bool control) {
    if (!m_host.player || !m_host.world || !m_host.tuning) return;
    Player& p = *m_host.player;
    world::World& w = *m_host.world;
    const Tuning& t = *m_host.tuning;
    const int owner = p.EntityId();
    world::Entity* e = w.Get(owner);
    const bool free = control && e && p.Character() == Player::Kind::Bentley &&
                      (p.State() == Player::Mode::Ground || p.State() == Player::Mode::Air) &&
                      !p.Rewinding() && !p.MoveActive();
    if (!free) {
        cancelBomb(owner);
        m_bombTriggers.erase(owner);
        return;
    }

    // FUN_002bcd90's remote trigger: tap for the oldest remote, hold for the list.
    if (p.HasAbility("CombatUp2")) {
        const bool single = int(t.Float("EntityComp.Wheelchair.Remote.Mode", 1.0f)) == 1;
        float& elapsed = m_bombTriggers[owner];
        bool all = !single && in.r2;
        if (single && in.r2Held) {
            elapsed += dt;
            if (elapsed >= t.Float("EntityComp.Wheelchair.Remote.TrigTimeMin", 0.35f)) all = true;
        }
        if (all || (!in.r2Held && elapsed > 0)) {
            for (Bomb& bomb : m_bombs) {
                if (bomb.owner != owner || bomb.triggerTime >= 0 || bomb.body == bphys::kNoBody) continue;
                triggerBomb(bomb);
                if (!all) break;
            }
            elapsed = 0;
        }
    }

    auto it = m_bombHands.find(owner);
    if (it == m_bombHands.end()) {
        const bool aim = in.l1 && p.Grounded() && p.HasAbility("BombThrow");
        const bool plant = in.triangle && !in.l1Held && p.HasAbility("BombPlant");
        if (!aim && !plant) return;

        // FUN_00254040 selects the definition from the wheelchair's remote table.
        unsigned type = 0;
        for (unsigned i = 1; i < std::size(kBombDef); ++i)
            if (p.HasAbility(0x62 + int(i))) type = i;
        const auto* def = w.Def(kBombDef[type]);
        if (!def) return;
        const int active = int(std::count_if(m_bombs.begin(), m_bombs.end(), [owner](const Bomb& b) {
            return b.owner == owner && b.body != bphys::kNoBody && b.triggerTime < 0;
        }));
        const int maximum = p.HasAbility("CombatUp3") ? int(attribute(w, def, 0xbf93119a, 1)) : 1;
        if (maximum >= 0 && active >= maximum) return;

        BombHand hand;
        hand.type = type;
        hand.yaw = p.Yaw();
        if (aim) {
            const Vec3 angles = tunedVector(t, "Entity.Character.Move.Ground.Throw.AngleRangeY", {0, 75, 35});
            const Vec3 speeds = tunedVector(t, "Entity.Character.Move.Ground.Throw.SpeedRange", {5, 20, 0});
            hand.pitch = angles.z * kRadians;
            const auto previous = m_bombAimSpeeds.find(owner);
            hand.speed = hand.targetSpeed = previous == m_bombAimSpeeds.end()
                ? (speeds.x + speeds.y) * 0.5f : std::clamp(previous->second, speeds.x, speeds.y);
            hand.stage = BombHand::RaiseAim;
        }
        // (the plant, rstate 1: FUN_00254168 asks for arm 1; the wheelchair's arm state plays ChargeUp, then ChargeLoop)
        if (aim) playArms(w, *e, "Attack_BombThrow_Start");
        else p.ArmRequest(1, true), hand.armAsked = true;
        it = m_bombHands.emplace(owner, hand).first;
        if (m_host.trace) m_host.trace(aim ? "bomb aim raised" : "bomb plant prepared");
    }

    BombHand& hand = it->second;
    const bool aiming = hand.stage == BombHand::RaiseAim || hand.stage == BombHand::Aim || hand.stage == BombHand::Throw;
    if ((aiming && (!p.Grounded() || !p.HasAbility("BombThrow"))) ||
        (!aiming && hand.stage != BombHand::Recover && !p.HasAbility("BombPlant"))) {
        cancelBomb(owner);
        return;
    }
    if (aiming) {
        updateBombAim(p, hand, in, dt);
        // Triangle confirms the retail throw. The port also confirms on L1 release.
        hand.release |= in.triangle || !in.l1Held;
        in = PlayerInput{};
    } else {
        hand.release |= !in.triangleHeld;
        in.triangle = in.triangleHeld = false;
        in.square = in.squareHeld = false;
        if (!p.HasAbility("CombatUp6")) {
            in.jump = in.jumpHeld = false;
            in.sprint = in.sprintPressed = false;
        }
    }

    switch (hand.stage) {
    case BombHand::RaisePlant:
    case BombHand::RaiseAim:
        // (rstate 1: the held bomb once arm 1 is ready, FUN_002bca64). FUN_002bcd90 creates the remote itself there
        // (the remote definition +0x170's vf 0x1c, named "%s_WCR%02d", kept at +0x174) and the claw holds it; rstate 3
        // detaches that same entity and launches it (FUN_000d72c0, FUN_00206ff0), rstate 4 removes it. So the bomb's
        // ScriptLifetime runs from the hold: its "spawn" state's STATICParticle_BBombLightBlue (rate 12) and the blue
        // light flicker in the claw (RPCS3 build/ref/bomb3 f1374: the green glow in the claw). Ours held a bare
        // STATIC_BentleyBombA geometry (dark) and spawned a new bomb at the release.
        if (aiming ? !armsFinished(w, *e) : !p.ArmReady(1)) break;
        if (const auto* def = w.Def(kBombDef[hand.type]))
            if (auto* held = w.Spawn(def->name, e->world)) {
                held->lifeRemaining = -1;   // (the fuse is the Bomb's, from the release)
                hand.held = held->id;
                w.Attach(*held, *e, "GearA", "", world::Mat4{});
            }
        hand.stage = aiming ? BombHand::Aim : BombHand::HoldPlant;
        if (aiming) playArms(w, *e, "Attack_BombThrow_Loop");
        [[fallthrough]];
    case BombHand::HoldPlant:
    case BombHand::Aim:
        if (hand.stage == BombHand::HoldPlant && pocketBomb(p, hand)) {
            // (rstate 3 with +0x180 bit 5, stuck: no toss clips; then ChargeLoop and rstate 0)
            playArms(w, *e, "Attack_BombDrop_ChargeLoop", true);
            cancelBomb(owner);
            return;
        }
        if (!hand.release) break;
        if (w.Get(hand.arc)) w.Remove(hand.arc);
        if (w.Get(hand.indicator)) w.Remove(hand.indicator);
        hand.arc = hand.indicator = -1;
        hand.stage = aiming ? BombHand::Throw : BombHand::Plant;
        playArms(w, *e, aiming ? "Attack_BombThrow_Activate" : "Attack_BombToss_Start");
        if (!aiming) p.ForceArmState(1, 2);   // (rstate 3 substate 0: +0xeb = 2)
        break;
    case BombHand::Plant:
    case BombHand::Throw:
        if (!armsFinished(w, *e)) break;
        releaseBomb(p, hand, aiming);
        hand.stage = BombHand::Recover;
        playArms(w, *e, aiming ? "Attack_BombThrow_Followthrough" : "Attack_BombToss");
        break;
    case BombHand::Recover:
        if (!armsFinished(w, *e)) break;
        // (rstate 3 substate 2: ChargeLoop looped, rstate 0 -- the arm state's ChargeFinish follows)
        if (!aiming) playArms(w, *e, "Attack_BombDrop_ChargeLoop", true);
        cancelBomb(owner);
        break;
    }
}

void Actors::updateBombAim(Player& p, BombHand& hand, const PlayerInput& in, float dt) {
    const Tuning& t = *m_host.tuning;
    world::World& w = *m_host.world;
    if (hand.stage != BombHand::Throw) {
        // FUN_001440c0: the left stick integrates heading and launch speed.
        const int mode = int(t.Float("Entity.Character.Move.Ground.Throw.Mode", 0.0f));
        const Vec3 angles = tunedVector(t, "Entity.Character.Move.Ground.Throw.AngleRangeY", {0, 75, 35});
        const Vec3 limits = tunedVector(t, "Entity.Character.Move.Ground.Throw.AngleVelMax", {270, 180, 0});
        const Vec3 accel = tunedVector(t, "Entity.Character.Move.Ground.Throw.AngleAccel", {750, 600, 0});
        const Vec3 damp = tunedVector(t, "Entity.Character.Move.Ground.Throw.AngleDamping", {0.15f, 0.15f, 0});
        const Vec3 speeds = tunedVector(t, "Entity.Character.Move.Ground.Throw.SpeedRange", {5, 20, 0});
        updateRate(hand.yawRate, -in.moveX, limits.x * kRadians, accel.x * kRadians, damp.x, dt);
        hand.yaw = std::remainder(hand.yaw + hand.yawRate * dt, 2 * std::numbers::pi_v<float>);
        updateRate(hand.pitchRate, mode & 1 ? in.moveY : 0.0f, limits.y * kRadians, accel.y * kRadians, damp.y, dt);
        const float pitch = hand.pitch + hand.pitchRate * dt;
        hand.pitch = std::clamp(pitch, angles.x * kRadians, angles.y * kRadians);
        if (pitch != hand.pitch) hand.pitchRate = 0;
        const float change = mode & 1 ? 0.0f : in.moveY * t.Float("Entity.Character.Move.Ground.Throw.SpeedAccel", 30.0f) * dt;
        hand.targetSpeed = std::clamp(hand.targetSpeed + change, speeds.x, speeds.y);
        const float retain = 1.0f - t.Float("Entity.Character.Move.Ground.Throw.SpeedInterp", 0.15f);
        hand.speed = std::lerp(hand.targetSpeed, hand.speed, std::pow(retain, dt * 60.0f));
        // FUN_001440c0 restores the last launch speed when the throw state is entered again.
        m_bombAimSpeeds[p.EntityId()] = hand.speed;
    }
    const auto yaw = bphys::axisAngle({0, 1, 0}, hand.yaw);
    const Vec3 offset = tunedVector(t, "Entity.Character.Move.Ground.Throw.ProjOffset", {0, 0.45f, 0.7f});
    hand.origin = throwPivot(p) + rotate(yaw, offset);
    hand.velocity = rotate(yaw, {0, std::sin(hand.pitch) * hand.speed, std::cos(hand.pitch) * hand.speed});
    p.Face(hand.yaw);
    if (hand.stage != BombHand::Aim) return;

    // FUN_004a3210 uses a ray collector on each segment of the arc.
    const auto* def = w.Def(kBombDef[hand.type]);
    const float gravity = t.Float("Havok.Default.Gravity", -9.8f) *
                          attribute(w, def, ape::HashName("GravityScalar"), 1.0f);
    const float stop = t.Float("Entity.Character.Move.Ground.Throw.ProjTimeMax", 2.0f);
    const float step = t.Float("Entity.Character.Move.Ground.Throw.ProjTimeStep", 0.1f);
    const auto* physics = p.CollisionWorld();
    if (!physics || step <= 0) return;
    const auto flight = [&](float time) {
        return hand.origin + hand.velocity * time + Vec3{0, gravity * time * time * 0.5f, 0};
    };
    Vec3 end = hand.origin, normal{0, 1, 0};
    float duration = 0;
    hand.impact = false;
    while (duration < stop) {
        const float time = std::min(duration + step, stop);
        const Vec3 next = flight(time);
        bphys::RayHit impact;
        if (physics->castRay(end, next, impact, kBombRayFilter, p.ProxyBody())) {
            end += (next - end) * impact.fraction;
            duration = std::lerp(duration, time, impact.fraction);
            normal = impact.normal;
            hand.impact = true;
            break;
        }
        end = next;
        duration = time;
    }

    const auto* actor = w.Get(p.EntityId());
    if (!actor || !actor->def) return;
    const auto findPreview = [&](int& id, uint32_t attr) {
        auto* entity = w.Get(id);
        if (!entity)
            if (const char* name = actor->def->node.GetString(attr))
                if ((entity = w.SpawnGeom(name, world::Mat4{}))) id = entity->id;
        return entity;
    };
    const bool newArc = hand.arc < 0;
    if (auto* arc = findPreview(hand.arc, 0x0619f855)) {
        // FUN_0011fcc0 takes the curve's colour from FUN_004883e0.
        uint8_t rgba[4];
        if (newArc && m_host.characterColour && m_host.characterColour(actor->def->name, rgba))
            tintArc(w, *arc, rgba);
        poseArc(w, *arc, flight, duration, end, rotate(yaw, {1, 0, 0}));
    }

    // FUN_0011fcc0 clones the Character's separate landing endpoint.
    if (auto* marker = findPreview(hand.indicator, 0xee0f2dac)) {
        if (hand.impact) {
            const Vec3 facing = rotate(yaw, {0, 0, 1});
            const Vec3 cross = bphys::cross(normal, facing);
            const Vec3 side = bphys::normalized(bphys::dot(cross, cross) > 1e-6f ? cross
                                                   : bphys::cross(normal, rotate(yaw, {1, 0, 0})));
            w.SetTransform(*marker, oriented(end, side, normal, bphys::cross(side, normal)));
        }
        w.SetVisible(*marker, hand.impact, true);
    }
}

void Actors::ViewBombPreview(int player) {
    world::World& w = *m_host.world;
    for (const auto& [owner, hand] : m_bombHands) {
        const bool visible = hand.stage == BombHand::Aim && (player < 0 || player == owner);
        if (auto* arc = w.Get(hand.arc)) w.SetVisible(*arc, visible, true);
        if (auto* marker = w.Get(hand.indicator)) w.SetVisible(*marker, visible && hand.impact, true);
    }
}

void Actors::releaseBomb(Player& p, BombHand& hand, bool thrown) {
    world::World& w = *m_host.world;
    const Tuning& t = *m_host.tuning;
    bphys::World* physics = p.CollisionWorld();
    const auto* def = w.Def(kBombDef[hand.type]);
    if (!physics || !def) return;
    Vec3 at = hand.origin, velocity = hand.velocity;
    if (!thrown) {
        const auto* held = w.Get(hand.held);
        const auto pose = held ? held->world : w.Get(p.EntityId())->world;
        at = {pose.at(0, 3), pose.at(1, 3), pose.at(2, 3)};
        const Vec3 speed = tunedVector(t, "EntityComp.Wheelchair.Remote.Vel", {4.5f, 4.5f, 0});
        const Vec3 angleX = tunedVector(t, "EntityComp.Wheelchair.Remote.AngleX", {35, 35, 0});
        const Vec3 angleY = tunedVector(t, "EntityComp.Wheelchair.Remote.AngleY", {70, 70, 0});
        if (p.Grounded()) {
            const float elevation = random(angleY.x, angleY.y) * kRadians;
            const float heading = p.Yaw() + random(angleX.x, angleX.y) * kRadians;
            velocity = {std::sin(heading) * std::cos(elevation), std::sin(elevation), std::cos(heading) * std::cos(elevation)};
            velocity = velocity * random(speed.x, speed.y);
        }
    }
    // (the held remote itself, let go: FUN_000d72c0 detaches it, vf 0x88 places it, FUN_00206ff0 its velocity)
    world::Entity* entity = w.Get(std::exchange(hand.held, -1));
    if (entity) {
        entity->attachTo = entity->attachBone = entity->attachPart = -1;
        w.SetTransform(*entity, world::Translate({at.x, at.y, at.z}));
    } else if (!(entity = w.Spawn(def->name, world::Translate({at.x, at.y, at.z})))) {
        return;
    }
    entity->lifeRemaining = -1;
    if (entity->lifetime) entity->lifetime->ChangeState("arm");
    else entity->pendingLifetimeState = "arm";

    bphys::BodyCinfo ci;
    ci.name = entity->name;
    ci.position = at;
    const float radius = attribute(w, def, ape::HashName("ColRadius"), 0.1f);
    ci.shape = std::make_shared<bphys::SphereShape>(radius);
    ci.centerOfMassLocal = tunedVector(t, "Entity.BRemote.CenterOfMass", {0, -0.5f, 0}) * radius;
    // FUN_00203380 requests dynamic motion with spherical inertia and Bullet quality.
    ci.motion = bphys::MotionType::SphereInertia;
    ci.quality = bphys::Quality::Bullet;
    // The Cinfo defaults of 200 pack to hkUFloat8 127 in the motion state.
    ci.maxLinearVelocity = ci.maxAngularVelocity = 202.8125f;
    // Havok's FUN_0091e1a0 derives the default TOI depth from the smallest AABB span.
    ci.allowedPenetrationDepth = std::min(0.1f, 0.4f * radius);
    ci.mass = attribute(w, def, ape::HashName("Mass"), 5.0f);
    // FUN_00203380 supplies an identity inertia tensor with the offset centre of mass.
    ci.inertiaInvLocal = {1, 1, 1};
    ci.gravityFactor = attribute(w, def, ape::HashName("GravityScalar"), 1.0f);
    ci.linearDamping = attribute(w, def, ape::HashName("linearDamping"), 0.0f);
    ci.angularDamping = attribute(w, def, ape::HashName("AngularDamping"), 0.0f);
    ci.material.friction = attribute(w, def, ape::HashName("friction"), 0.4f);
    ci.material.restitution = attribute(w, def, ape::HashName("Restitution"), 0.9f);
    ci.linearVelocity = velocity;
    const Vec3 spinMin = thrown ? tunedVector(t, "Entity.Character.Move.Ground.Throw.AVelRange.Min", {45, -450, 90})
                                : tunedVector(t, "EntityComp.Wheelchair.Remote.AVel", {-360, 360, 0});
    const Vec3 spinMax = thrown ? tunedVector(t, "Entity.Character.Move.Ground.Throw.AVelRange.Max", {75, -180, 180})
                                : Vec3{spinMin.y, spinMin.y, spinMin.y};
    const Vec3 spinLow = thrown ? spinMin : Vec3{spinMin.x, spinMin.x, spinMin.x};
    ci.angularVelocity = Vec3{random(spinLow.x, spinMax.x), random(spinLow.y, spinMax.y), random(spinLow.z, spinMax.z)} * kRadians;
    ci.collisionFilterInfo = kBombLayer;
    Bomb bomb;
    bomb.entity = entity->id;
    bomb.owner = p.EntityId();
    bomb.body = physics->addBody(ci);
    bomb.radius = radius;
    // The remote upgrade sets BRemote's flag that bypasses the LifetimeMax check in FUN_00204dd0.
    if (!p.HasAbility("CombatUp2")) bomb.fuse = attribute(w, def, ape::HashName("LifetimeMax"), 0.0f);
    bomb.type = hand.type;
    bomb.super = p.HasAbility("CombatUp14");
    m_bombs.push_back(bomb);
    if (m_host.trace) {
        char line[160];
        std::snprintf(line, sizeof line, "bomb %s at %.3f %.3f %.3f velocity %.3f %.3f %.3f fuse %.3f",
                      thrown ? "thrown" : "planted", at.x, at.y, at.z, velocity.x, velocity.y, velocity.z, bomb.fuse);
        m_host.trace(line);
    }
}

// FUN_002bcd90, the held remote (rstate 2). First the touch: the held bomb's body sticks on the first body it makes
// contact with (FUN_00207290, the BRemote's contact callback: a character that is not knocked out (AI vf 0x80) and is
// unaware (vf 0x5c / 0x58 both 0, or vf 0x98), not the owner, its sticky flag armed); FUN_00206580 turns the pending
// attach (+0x190 bit 27) into attached (bit 28), and FUN_00761598 reads it back with the entity (+0x1c0). Then the
// remote records event 0x1d (FUN_00465ad0: the entity's definition name, id and parent) to the stats / goals listeners
// (FUN_00482d34 -> FUN_002e5180: no goal element of the shipped data takes it), counts a pocket for the PocketBomb award
// when the entity has an AI (+0xf4 vf 0x78: FUN_002bcadc, the profile byte +0x195 saturating at 255, award 34 at
// EntityComp.Wheelchair.Remote.BombPocket.AwardNumBombs 60) and goes to rstate 3 with +0x180 bit 5 (stuck). The touch is
// the held bomb's sphere (ColRadius) against the character's proxy (FUN_00261fe0's upright shape, Player::CharacterTouches)
// within the physics world's collision tolerance, as the contact manifold that calls FUN_00207290.
// Otherwise the arm reaches for the first of the player's visual targets (the Targeting component's list 0) that is a
// character not alert, at its pocket (FUN_002691a4) or its place, within EntityComp.Wheelchair.Remote.StickDistMax (3.0)
// of the targeting origin (FUN_00271080: CompTargeting_Bentley's OffsetPos 0.75 m up): FUN_002bca90 / FUN_00254108(1);
// none: weight 0.
bool Actors::pocketBomb(Player& p, BombHand& hand) {
    world::World& w = *m_host.world;
    const Tuning& t = *m_host.tuning;
    const world::Entity* held = w.Get(hand.held);
    if (!held) return false;
    // (developers, SLY4_POCKET_DEBUG traces the held bomb, the arm and the rats' proxies each frame)
    static const bool debug = std::getenv("SLY4_POCKET_DEBUG") != nullptr;
    if (debug && m_host.trace) {
        char line[320];
        const float* pt = p.ArmPoint(1);
        std::snprintf(line, sizeof line, "pocket: bomb %.3f %.3f %.3f arm st %d w %.3f pt %.3f %.3f %.3f", held->world.at(0, 3),
                      held->world.at(1, 3), held->world.at(2, 3), p.ArmState(1), p.ArmWeight(1), pt ? pt[0] : 0.f,
                      pt ? pt[1] : 0.f, pt ? pt[2] : 0.f);
        m_host.trace(line);
        for (const Guard& g : m_guards)
            for (size_t k = 0; k < g.pocketVisuals.size(); ++k)
                if (const world::Entity* v = w.Get(g.pocketVisuals[k].entity)) {
                    std::snprintf(line, sizeof line, "pocket: %s visual %zu vis %d at %.3f %.3f %.3f bone %d local %.3f %.3f %.3f",
                                  g.name.c_str(), k, int(v->visible), v->world.at(0, 3), v->world.at(1, 3), v->world.at(2, 3),
                                  v->attachBone, v->attachLocal.at(0, 3), v->attachLocal.at(1, 3), v->attachLocal.at(2, 3));
                    m_host.trace(line);
                }
    }
    // the touch
    if (const auto* def = w.Def(kBombDef[hand.type])) {
        const float radius = attribute(w, def, ape::HashName("ColRadius"), 0.1f);
        const bphys::SphereShape sphere(radius);
        const bphys::Transform at{{}, {held->world.at(0, 3), held->world.at(1, 3), held->world.at(2, 3)}};
        for (Guard& g : m_guards) {
            if (g.dead || g.alerted) continue;
            const world::Entity* ge = w.Get(g.entity);
            if (!ge || !p.CharacterTouches(ge->def, ge->world, sphere, at)) continue;
            const world::Mat4 pose = held->world;
            releaseBomb(p, hand, false);
            countPocketBomb();
            if (m_bombs.empty()) return true;
            Bomb& bomb = m_bombs.back();
            bomb.guard = g.entity;
            bomb.onGuard = ge->world.inverse() * pose;
            if (bphys::World* physics = p.CollisionWorld(); physics && physics->body(bomb.body)) {
                bomb.lastPose = physics->body(bomb.body)->xf;
                physics->suspendBody(bomb.body);
            }
            if (m_host.trace) m_host.trace("bomb in the pocket of " + g.name);
            return true;
        }
    }
    // the reach
    const float* feet = p.Position();
    const float yaw = p.Yaw();
    const float* o = p.TargetOffset();
    const Vec3 off = bphys::rotate(bphys::axisAngle({0, 1, 0}, yaw), {o[0], o[1], o[2]});
    const float origin[3]{feet[0] + off.x, feet[1] + off.y, feet[2] + off.z};
    const float stick = t.Float("EntityComp.Wheelchair.Remote.StickDistMax", 3.0f);
    const world::VisualTargeting* channel = p.TargetChannel(ape::HashName("Visual"));
    std::vector<world::VisualTarget> candidates;
    for (const Guard& g : m_guards)
        if (const world::Entity* ge = w.Get(g.entity); ge && ge->def && !g.dead)
            candidates.push_back({g.entity, ge->world.point(ge->def->characterTargetOffset)});
    const world::TargetFrame frame{{origin[0], origin[1], origin[2]}, {std::sin(yaw), 0, std::cos(yaw)}};
    for (const world::VisualTarget& v : channel ? world::RankVisualTargets(*channel, frame, candidates)
                                                : std::vector<world::VisualTarget>{}) {
        Guard* g = find(v.entityId);
        if (!g || g->dead || g->alerted) continue;
        float pocket[3];
        if (!pocketAt(*g, pocket)) continue;
        if (std::hypot(origin[0] - pocket[0], origin[1] - pocket[1], origin[2] - pocket[2]) > stick) break;
        p.ArmToward(pocket, 1);
        return false;
    }
    p.ArmToward(nullptr, 0);
    return false;
}

// FUN_002bcadc: the profile's pocket bomb count (+0x195, saturating at 255) and award 34 at AwardNumBombs
void Actors::countPocketBomb() {
    auto& values = progress::Current().values;
    int64_t& count = values["PocketBombs"];
    if (count < 255) ++count, progress::Changed();
    if (count >= int64_t(m_host.tuning->Float("EntityComp.Wheelchair.Remote.BombPocket.AwardNumBombs", 60.0f)))
        awards::Give("PocketBomb");
}

void Actors::triggerBomb(Bomb& bomb) {
    if (bomb.triggerTime >= 0) return;
    bomb.triggerTime = 0;
    if (auto* e = m_host.world->Get(bomb.entity); e && e->lifetime) e->lifetime->ChangeState("trigger");
}

void Actors::StepPhysics(float dt) {
    Player& player = *m_host.player;
    bphys::World* physics = player.CollisionWorld();
    const bool active = std::any_of(m_bombs.begin(), m_bombs.end(), [](const Bomb& bomb) {
        return bomb.body != bphys::kNoBody && bomb.surface == bphys::kNoBody;
    });
    // a thrown / slammed item's impacts (game/carry.cpp) come through the same contact listener
    const bool flying = !m_flying.empty();
    if ((!active && !flying) || !physics || !m_host.tuning) {
        player.StepColParts(*m_host.world, dt);
        return;
    }

    // FUN_00207290 latches the bomb to a steep fixed or keyframed body.
    const float slope = std::cos(m_host.tuning->Float("Entity.BRemote.StickySlopeMin", 60.0f) * kRadians);
    const auto attach = [&](const bphys::ContactEvent& contact, const bphys::Transform* targetPose) {
        if (contact.impulse <= 0 || std::abs(contact.normal.y) > slope) return;
        for (Bomb& bomb : m_bombs) {
            const bool first = bomb.body == contact.a;
            if ((!first && bomb.body != contact.b) || bomb.surface != bphys::kNoBody) continue;
            const auto* target = physics->body(first ? contact.b : contact.a);
            const auto* body = physics->body(bomb.body);
            if (!target || !body || (target->motion != bphys::MotionType::Fixed &&
                                    target->motion != bphys::MotionType::Keyframed)) continue;
            const Vec3 normal = first ? contact.normal : -contact.normal;
            const Vec3 forward = rotate(body->xf.r, {0, 0, 1});
            const Vec3 cross = bphys::cross(normal, forward);
            const Vec3 side = bphys::len2(cross) > 1e-6f ? bphys::normalized(cross) : bphys::perpendicular(normal);
            const Vec3 z = bphys::cross(side, normal);
            const bphys::Mat3 basis{{{side.x, normal.x, z.x}, {side.y, normal.y, z.y}, {side.z, normal.z, z.z}}};
            bomb.lastPose = {bphys::toQuat(basis), body->xf.t};
            bomb.attachment = (first && targetPose ? *targetPose : target->xf).inverse() * bomb.lastPose;
            bomb.surface = target->id;
        }
    };
    auto previous = std::move(physics->onContact);
    auto previousToi = std::move(physics->onToiContactPoint);
    physics->onContact = [&](const bphys::ContactEvent& contact) {
        if (previous) previous(contact);
        if (active) attach(contact, nullptr);
        if (flying) carryContacts(contact);
    };
    physics->onToiContactPoint = [&](const bphys::ContactEvent& contact, const bphys::Transform& targetPose) {
        if (previousToi) previousToi(contact, targetPose);
        if (active) attach(contact, &targetPose);
        if (flying) carryContacts(contact);
    };
    player.StepColParts(*m_host.world, dt, true);
    physics->onContact = std::move(previous);
    physics->onToiContactPoint = std::move(previousToi);
}

void Actors::updateBombs(float dt) {
    bphys::World* physics = m_host.player->CollisionWorld();
    if (!physics || !m_host.tuning) return;
    world::World& w = *m_host.world;
    const Tuning& t = *m_host.tuning;
    std::erase_if(m_bombs, [&](Bomb& bomb) {
        auto* entity = w.Get(bomb.entity);
        if (!entity) {
            if (bomb.body != bphys::kNoBody) physics->removeBody(bomb.body);
            return true;
        }
        if (bomb.body == bphys::kNoBody) {
            if (entity->lifetime && !entity->lifetime->Finished() && !entity->lifetime->ended) return false;
            w.Remove(bomb.entity);
            return true;
        }

        if (bomb.guard >= 0) {
            // (the pocket bomb: with the guard; he gone, it falls)
            if (const auto* ge = w.Get(bomb.guard)) {
                const world::Mat4 m = ge->world * bomb.onGuard;
                bomb.lastPose.t = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
                if (!bomb.onGuardTold && bomb.triggerTime < 0 && entity->lifetime) {
                    // (FUN_00206580: the bomb's "attach" and the entity it is on told "BombAttached", 0xf0ddde46)
                    entity->lifetime->ChangeState("attach"), bomb.onGuardTold = true;
                    Message(bomb.guard, "BombAttached");
                }
            } else {
                bomb.guard = -1;
                physics->restoreBody(bomb.body, bomb.lastPose);
                physics->setLinearVelocity(bomb.body, {});
                physics->setAngularVelocity(bomb.body, {});
            }
        } else if (bomb.surface != bphys::kNoBody) {
            if (physics->body(bomb.body)) {
                physics->suspendBody(bomb.body);
                if (bomb.triggerTime < 0 && entity->lifetime) entity->lifetime->ChangeState("attach");
                if (m_host.trace) m_host.trace("bomb attached on impact");
            }
            if (const auto* target = physics->body(bomb.surface)) {
                bomb.lastPose = target->xf * bomb.attachment;
            } else {
                bomb.surface = bphys::kNoBody;
                physics->restoreBody(bomb.body, bomb.lastPose);
                physics->setLinearVelocity(bomb.body, {});
                physics->setAngularVelocity(bomb.body, {});
            }
        } else if (const auto* body = physics->body(bomb.body)) {
            bomb.lastPose = body->xf;
        } else {
            w.Remove(bomb.entity);
            return true;
        }
        const auto pos = bomb.lastPose.t;
        auto frame = world::Translate({pos.x, pos.y, pos.z});
        const auto basis = bphys::fromQuat(bomb.lastPose.r);
        for (int col = 0; col < 3; ++col)
            for (int row = 0; row < 3; ++row)
                frame.at(row, col) = basis.m[row][col];
        w.SetTransform(*entity, frame);
        if (bomb.triggerTime < 0) {
            if (bomb.fuse > 0 && (bomb.fuse -= dt) <= 0) triggerBomb(bomb);
            return false;
        }
        if ((bomb.triggerTime += dt) < t.Float("Entity.BRemote.TriggerTimeMax", 0.1f)) return false;

        // FUN_00204dd0 sends the BRemote's radial hit on entry to state 3.
        const Vec3 radii = tunedVector(t, "Entity.BRemote.Bomb.Radius", {2.5f, 2.5f, 0});
        const Vec3 super = tunedVector(t, "Entity.BRemote.Bomb.SuperScalar", {2, 2, 0});
        const char* damageKeys[]{"Entity.BRemote.Bomb.Damage.Explosive", "Entity.BRemote.Bomb.Damage.Sleep",
                                "Entity.BRemote.Bomb.Damage.Electric", "Entity.BRemote.Bomb.Damage.Confusion",
                                "Entity.BRemote.Bomb.Damage.Shrink"};
        constexpr float defaultDamage[]{50, 1, 50, 1, 1};
        const float damage = t.Float(damageKeys[bomb.type], defaultDamage[bomb.type]) * (bomb.super ? super.x : 1);
        const float at[]{pos.x, pos.y, pos.z};
        const float blast = radii.y * (bomb.super ? super.y : 1);
        // FUN_000e1c28 queries the objects reached by the radial hit.
        physics->restoreBody(bomb.body, bomb.lastPose);
        std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>> contacts;
        physics->getClosestPoints(bomb.body, std::max(0.0f, blast - bomb.radius), contacts);
        SoundAlert(at, 0);
        hit([&](const float p[3], float margin) {
                return std::hypot(p[0] - pos.x, p[1] - pos.y, p[2] - pos.z) <= blast + margin;
            }, at, damage, PropDamage::Blast, 0, true,
            [&](uint32_t key) { return m_host.player->PropTouched(key, contacts); });
        if (m_host.trace) {
            char line[100];
            std::snprintf(line, sizeof line, "bomb explodes at %.3f %.3f %.3f", pos.x, pos.y, pos.z);
            m_host.trace(line);
        }
        physics->removeBody(bomb.body);
        bomb.body = bphys::kNoBody;
        // (FUN_00204dd0 state 3, after the radial hit: vf 0x160 and the remote's vf 0x58 (0, 1, 1, 1), hidden with
        // everything attached to it -- the arm state's GlowMeshRed dome (rate 32, only despawn stops it), the red
        // flash / glow / scan particles; the destroy state then spawns and shows the blast effects. Ours kept the red
        // dome emitting through destroy's 3 s (the user's video: 7 s+ before an earlier change; RPCS3 build/ref/bomb3: gone at
        // the blast))
        w.SetVisible(*entity, false, true);
        if (entity->lifetime) {
            entity->lifetime->vars.ints[ape::HashName("Power")] = bomb.super;
            entity->lifetime->ChangeState("destroy");
        }
        return false;
    });
}

}  // namespace cane::sly4
