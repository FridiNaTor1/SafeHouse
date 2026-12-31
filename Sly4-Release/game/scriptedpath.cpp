// SPDX-License-Identifier: MIT
// the ScriptedPath AI component (FUN_000179c0's type 0x4908bdcf "ScriptedPath": vtable 0xb0e870, 0x150 bytes):
// the scripted walkers the directors drive with SetAistate (Photo Op's El Jefe, Tiger01: Start_ElJefe and
// PhotoOp_IGC_ElJefeExitsGeisha set FollowPath at SAIProxyPt_Tiger01_A, the Tiger path A .. N whose
// Tag_TigerPhotoAIproxyAnimation points play PhotoFidget). On the Enemy AI's base (the movement, the clips, the paths,
// the vision cone and line test) without any of the guards' combat. The methods name the original's slots:
//   setup FUN_0003c090 ([0x4d] the setting, [0x50] IdleAnimClip, [0x51] Walk 0x2889c9, [7] = 0, state 0)
//   frame FUN_0003c1bc (no base frame while the entity is held by a sequence: +0xac bits 5 / 6)
//   vf 30 FUN_0003c990 (messages), vf a0 FUN_0003d044 (done), vf a4 FUN_0003c650 (the director's states),
//   vf d4 FUN_0003d0d8 (a state finished), vf e0 FUN_0003d350 (enter), vf e4 FUN_0003d7c8 (Follow's frame),
//   vf e8 FUN_0003de48 (exit), vf 108 FUN_0003ded8 (a path point reached), vf 118 FUN_0003c208 (perception)
// The states: 0 idle (IdleAnimClip when the set has it), 1 FollowPath (Walk), 2 Follow (the idle clip, the frame walks
// after the entity), 3 a sound heard (AudioDetection), 4 alerted (VisualDetection, the game's alert message), 5 after it.

#include "actors.h"

#include "name_hash.h"
#include "player.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace cane::sly4 {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180.0f;

enum : int { kSpIdle = 0, kSpPath = 1, kSpFollow = 2, kSpHeard = 3, kSpAlert = 4, kSpAfter = 5 };

// the vf a4 names (FUN_0003c650)
constexpr uint32_t kFollow = 0x7bf02fb1u, kPlayAnimOnce = 0x2d1f6f46u, kIdle = 0x002237d4u, kPlayAnim = 0x9ea78345u,
                   kFollowPath = 0xa4244b56u, kReturn = 0x8fe13130u;

float dist2(const float a[3], const float b[3]) {
    return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}

}  // namespace

// the schema's properties (FUN_00067738's descriptors 0xf952c4 .. 0xf95488), through the setting's inherit chain
void ScriptedPathSetting::Read(const std::function<ape::XmbNode(uint32_t)>& find) {
    auto f = [&](const char* key, float* out) {
        if (const ape::XmbNode n = find(ape::HashName(key))) n.GetFloat(ape::HashName(key), out, *out);
    };
    auto b = [&](const char* key, bool* out) {
        if (const ape::XmbNode n = find(ape::HashName(key))) n.GetBool(ape::HashName(key), out, *out);
    };
    auto s = [&](const char* key, std::string* out) {
        const ape::XmbNode n = find(ape::HashName(key));
        if (!n) return;
        if (const char* v = n.GetString(ape::HashName(key))) {
            *out = v;
            return;
        }
        uint32_t h = 0;
        if (n.GetU32(ape::HashName(key), &h, 0) == 0 && h) {
            char t[16];
            std::snprintf(t, sizeof t, "#%08x", h);
            *out = t;
        }
    };
    s("IdleAnimClip", &idleAnim);
    if (const ape::XmbNode n = find(ape::HashName("FormationOffset")))
        if (const char* v = n.GetString(ape::HashName("FormationOffset")))
            std::sscanf(v, " (%f , %f , %f )", &formationOffset[0], &formationOffset[1], &formationOffset[2]);
    b("Awareness", &awareness), b("AudioAlertWhileALertFail", &audioWhileAlertFail), b("SneakAllowed", &sneakAllowed);
    f("AudioAlertRadius", &audioRadius), f("AudioAlertHeightMin", &audioHMin), f("AudioAlertHeightMax", &audioHMax);
    f("VisionDistance", &visionDist), f("VisionFOVAngle", &visionFov), f("VisionHeightMin", &visionHMin), f("VisionHeightMax", &visionHMax);
    s("VisionAttachBone", &visionBone);
    f("DetectionCylinderRadius", &cylinderRadius), f("Height", &cylinderHeight), f("YOffset", &cylinderYOffset);
}

Actors::Guard* Actors::findScripted(int entity) {
    for (Guard& g : m_scripted)
        if (g.entity == entity) return &g;
    return nullptr;
}

bool Actors::IsScriptedPath(int entity) const {
    return std::any_of(m_scripted.begin(), m_scripted.end(), [&](const Guard& g) { return g.entity == entity; });
}

// FUN_0003c090 over the base's FUN_00011d08
void Actors::AddScriptedPath(int entity, const std::string& name, const std::string& def, const ScriptedPathSetting& s) {
    world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
    if (!e || IsScriptedPath(entity)) return;
    Guard g;
    g.entity = entity, g.name = name, g.def = def, g.sp = s;
    g.s.name = s.name, g.s.visionBone = s.visionBone;   // (the base's eye: the VisionAttachBone)
    for (int i = 0; i < 3; ++i) g.pos[i] = g.home[i] = g.move[i] = g.goal[i] = e->world.at(i, 3);
    g.yaw = g.homeYaw = std::atan2(e->world.at(0, 2), e->world.at(2, 2));
    g.faceDir[0] = std::sin(g.yaw), g.faceDir[2] = std::cos(g.yaw);
    g.idleAnim = s.idleAnim;   // [0x50]
    g.moveAnim = "Walk";       // [0x51] 0x2889c9
    g.defaultState = kSpIdle;  // [7]
    g.spVision = true, g.spHeard = false, g.spDone = false;
    if (m_host.trace) {
        char line[256];
        std::snprintf(line, sizeof line, "scripted path AI %s (%s, %s) at %.2f %.2f %.2f, sees %.1f m %.0f deg", name.c_str(), def.c_str(),
                      s.name.c_str(), g.pos[0], g.pos[1], g.pos[2], s.visionDist, s.visionFov);
        m_host.trace(line);
    }
    m_scripted.push_back(std::move(g));
    spSetState(m_scripted.back(), kSpIdle);
}

void Actors::Placed(int entity, const world::Mat4& at) {
    Guard* g = findScripted(entity);
    if (!g) return;
    for (int i = 0; i < 3; ++i) g->pos[i] = at.at(i, 3);
    g->yaw = std::atan2(at.at(0, 2), at.at(2, 2));
    g->faceDir[0] = std::sin(g->yaw), g->faceDir[1] = 0, g->faceDir[2] = std::cos(g->yaw);
}

// vf dc: the exit (FUN_0003de48), the state, the enter (FUN_0003d350)
void Actors::spSetState(Guard& g, int s) {
    if (m_host.trace) {
        char line[96];
        std::snprintf(line, sizeof line, "state %d -> %d", g.state, s);
        trace(g, line);
    }
    // the exit: vision back on ([0x13e]), not done ([0x13c]); FollowPath / Follow stop walking ([0x4c] bits 2 / 4), the
    // heard state forgets ([0x13d]); (the alerted state's FUN_002e2e78 on the HUD is not ported)
    g.spVision = true, g.spDone = false;
    if (g.state == kSpPath || g.state == kSpFollow) g.moving = false, g.navigating = false;
    else if (g.state == kSpHeard) g.spHeard = false;
    g.state = s;
    g.stateTime = 0;       // [9]
    g.stateDone = false;   // [0x131] bit 2
    g.followScale = 1;
    // the enter
    switch (s) {
    case kSpAlert: {
        // the game's alert message (FUN_00464fa8 -> FUN_00482d34: the goals' "alert"), facing player 1 at 360 deg / s
        alertMessage(g);
        if (const Player* p = m_host.player) {
            const float* pp = p->Position();
            const float dx = pp[0] - g.pos[0], dz = pp[2] - g.pos[2];
            const float l = std::hypot(dx, dz);
            if (l > 1e-4f) g.faceDir[0] = dx / l, g.faceDir[1] = 0, g.faceDir[2] = dz / l;
            g.turnRate = 360;
        }
        play(g, "#054a0725");   // VisualDetection
        return;
    }
    case kSpHeard:
        play(g, "#a4e2036f");   // AudioDetection
        return;
    case kSpFollow:
        play(g, g.idleAnim);
        return;
    case kSpPath:
        startMove(g);   // FUN_00014da8 toward [0x18]
        play(g, g.moveAnim);
        return;
    case kSpIdle:
        if (hasClip(g, g.idleAnim)) play(g, g.idleAnim);   // FUN_00298b44
        return;
    default:
        return;
    }
}

// FUN_0001574c with this AI's vf 108 (FUN_0003ded8): the point's Anim (state 0, the clip), its Script (the effect
// director, FUN_00014004); then the next point
void Actors::spPathPoint(Guard& g) {
    if (g.pathNode < 0) return;
    const PathNode& at = m_paths[size_t(g.pathNode)];
    if (!at.anim.empty()) {
        spSetState(g, kSpIdle);
        play(g, at.anim);
    }
    if (!at.script.empty()) effect(g, at.script.c_str());
    advancePath(g);
}

// vf d4 (FUN_0003d0d8): a state finished (its clip ended, or FollowPath at its point)
void Actors::spStateDone(Guard& g) {
    switch (g.state) {
    case kSpPath: {
        // not at the point: the walk goes on (FUN_002988ec); at it: the point's vf 108, the next point
        if (!arrived(g)) {
            if (!g.clipLoops) play(g, g.anim);
            return;
        }
        spPathPoint(g);
        if (g.pathNode < 0) return;
        const PathNode& n = m_paths[size_t(g.pathNode)];
        std::copy(n.pos.begin(), n.pos.end(), g.goal);
        g.path.Reset();
        setGoal(g, g.goal);
        return;
    }
    case kSpAlert:
        return spSetState(g, kSpAfter);
    case kSpAfter:
        return;
    default:
        break;
    }
    // 0 / 2 / 3: the default state's clip again (done: [0x13c]), else back to the default state
    if (g.state == g.defaultState) {
        g.spDone = true;
        play(g, g.anim);
    } else {
        spSetState(g, g.defaultState);
    }
}

// vf e4 (FUN_0003d7c8): Follow's frame: the point at the FormationOffset in the followed entity's frame; within 1 m
// (or 2 m and not ahead of it) it slows (the root motion scaled by the distance) and, within 0.5 m of a followed entity
// that stands, it stops and faces the way the entity faces; farther it walks, faster up to twice the clip's speed
void Actors::spFollow(Guard& g) {
    const world::Entity* t = g.follow >= 0 && m_host.world ? m_host.world->Get(g.follow) : nullptr;
    if (!t) return;
    const float* o = g.sp.formationOffset;
    const world::Mat4& m = t->world;
    float at[3];
    for (int r = 0; r < 3; ++r) at[r] = m.at(r, 0) * o[0] + m.at(r, 1) * o[1] + m.at(r, 2) * o[2] + m.at(r, 3);
    // (the followed entity's AI walking: [0x130] bit 2 of its AI component)
    bool stands = true;
    for (const Guard& q : m_guards)
        if (q.entity == g.follow && q.moving) stands = false;
    for (const Guard& q : m_scripted)
        if (q.entity == g.follow && q.moving) stands = false;
    const float dx = at[0] - g.pos[0], dz = at[2] - g.pos[2];
    const float d = std::sqrt(dx * dx + dz * dz);
    const float fz[3]{m.at(0, 2), m.at(1, 2), m.at(2, 2)};
    std::copy(at, at + 3, g.goal);
    float scale = 1;
    if (d <= 1.0f || (d <= 2.0f && dx * fz[0] + dz * fz[2] <= 0)) {
        if (d < 0.5f && stands) {
            if (ape::HashName(g.anim) != ape::HashName(g.idleAnim)) {
                g.moving = false, g.navigating = false;
                play(g, g.idleAnim);
            }
            const float l = std::hypot(fz[0], fz[2]);
            if (l > 1e-4f) g.faceDir[0] = fz[0] / l, g.faceDir[1] = 0, g.faceDir[2] = fz[2] / l;
        } else {
            scale = std::min(d, 1.0f);
        }
    } else {
        if (d > 2.0f) scale = std::min(d * 0.5f, 2.0f);
        if (ape::HashName(g.anim) != ape::HashName(g.moveAnim)) {
            startMove(g);
            play(g, g.moveAnim);
        } else {
            setGoal(g, g.goal);
        }
    }
    g.followScale = scale;   // (entity +0xe0 .. +0xe8: the root motion's scale)
}

// vf 118 (FUN_0003c208): player 1 in the detection cylinder (across only: [0x131] bit 6 from the base's setup), else
// with vision on in the cone from the VisionAttachBone (FUN_000167f0) and a clear line (FUN_000138b0) -> alerted (4)
void Actors::spPerceive(Guard& g) {
    const Player* p = m_host.player;
    if (!p || p->Dead() || !g.sp.awareness) return;
    if (m_host.tuning && m_host.tuning->Bool("Cheat.Undetectable", false)) return;
    const float* pp = p->Position();
    bool seen = false;
    const float hy = pp[1] - (g.pos[1] + g.sp.cylinderYOffset);
    if (hy >= 0 && hy <= g.sp.cylinderHeight) {
        const float dx = pp[0] - g.pos[0], dz = pp[2] - g.pos[2];
        seen = dx * dx + dz * dz < g.sp.cylinderRadius * g.sp.cylinderRadius;
    }
    if (!seen && g.spVision) {
        // (the target point: the player's vf 50, his body's centre; the cone as the guards' FUN_000167f0)
        const float target[3]{pp[0], pp[1] + 0.85f, pp[2]};
        float e[3], ez[3]{std::sin(g.yaw), 0, std::cos(g.yaw)};
        eye(g, e);
        eyeAxis(g, ez);
        float dx = target[0] - e[0], dy = target[1] - e[1], dz = target[2] - e[2];
        const float l = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (l > 1e-5f) dx /= l, dy /= l, dz /= l;
        const float h = target[1] - dy - e[1];
        if (h >= g.sp.visionHMin && h <= g.sp.visionHMax) {
            const float fx = target[0] - dx - e[0], fz = target[2] - dz - e[2];
            if (fx * fx + fz * fz < g.sp.visionDist * g.sp.visionDist) {
                const float c = std::clamp(ez[0] * dx + ez[1] * dy + ez[2] * dz, -1.0f, 1.0f);
                if (std::acos(c) < g.sp.visionFov * kDeg * 0.5f) seen = lineClear(e, target);
            }
        }
    }
    // (the message 0x59c04b13 to the followed entity is not ported)
    if (seen && g.state != kSpAlert && g.state != kSpAfter) spSetState(g, kSpAlert);
}

// vf 30's audio messages (0x795bcf46 / 0xa5b8b3da; 0x39ee3e3a without the height test): within AudioAlertRadius and
// the heights -> where it came from ([0x3c]), the heard state (3); heard again while there with
// AudioAlertWhileALertFail and [0x13d] -> alerted
void Actors::spSoundAlert(Guard& g, const float at[3], bool always) {
    if (!g.sp.awareness || g.sp.audioRadius <= 0) return;
    if (m_host.tuning && m_host.tuning->Bool("Cheat.Undetectable", false)) return;
    if (g.state == kSpAlert || g.state == kSpAfter) return;
    const float dy = at[1] - g.pos[1];
    if (!always && !(g.sp.audioHMin < dy && dy < g.sp.audioHMax)) return;
    const float dx = at[0] - g.pos[0], dz = at[2] - g.pos[2];
    if (dx * dx + dz * dz >= g.sp.audioRadius * g.sp.audioRadius) return;
    std::copy(at, at + 3, g.noise);
    if (g.state == kSpHeard) {
        if (g.sp.audioWhileAlertFail && g.spHeard) spSetState(g, kSpAlert);
    } else {
        spSetState(g, kSpHeard);
    }
}

// vf a4 (FUN_0003c650): the director's state with its clip and target
bool Actors::spScriptState(Guard& g, uint32_t state, const std::string& clip, int target, const float* targetPos) {
    // (the AI reads its entity's place: a sequence may have moved it)
    if (const world::Entity* e = m_host.world ? m_host.world->Get(g.entity) : nullptr) Placed(g.entity, e->world);
    switch (state) {
    case kFollow:   // [0x51] the clip, [0x4e] the entity, the default state Follow
        if (target < 0) return false;
        if (!clip.empty()) g.moveAnim = clip;
        g.follow = target;
        g.defaultState = kSpFollow;
        spSetState(g, kSpFollow);
        return true;
    case kPlayAnimOnce:   // state 0, the clip once
        spSetState(g, kSpIdle);
        play(g, clip);
        return true;
    case kIdle:
    case kPlayAnim:   // [0x50] the clip, the default state idle
        if (!clip.empty()) g.idleAnim = clip;
        g.defaultState = kSpIdle;
        spSetState(g, kSpIdle);
        return true;
    case kFollowPath: {   // [0x51] the clip, [0x38] the proxy point named by the target, [0x18] its place, the default FollowPath
        int node = -1;
        if (target >= 0 && m_host.world)
            if (const world::Entity* t = m_host.world->Get(target))
                for (size_t i = 0; i < m_paths.size() && node < 0; ++i)
                    if (ape::HashName(m_paths[i].name) == ape::HashName(t->name)) node = int(i);
        if (node < 0 && targetPos)
            for (size_t i = 0; i < m_paths.size() && node < 0; ++i)
                if (dist2(m_paths[i].pos.data(), targetPos) < 1e-4f) node = int(i);
        if (node < 0) return false;
        if (!clip.empty()) g.moveAnim = clip;
        g.moving = false, g.navigating = false;
        g.pathNode = node;
        std::copy(m_paths[size_t(node)].pos.begin(), m_paths[size_t(node)].pos.end(), g.goal);
        g.defaultState = kSpPath;
        spSetState(g, kSpPath);
        return true;
    }
    case kReturn:   // the clip stopped, the state finished
        if (world::Entity* e = m_host.world ? m_host.world->Get(g.entity) : nullptr) m_host.world->StopAnim(*e);
        spStateDone(g);
        return true;
    default:
        return false;
    }
}

// the frame (FUN_0003c1bc -> the base's FUN_00012e70): a finished state, Follow's frame, the movement, the perception
void Actors::updateScripted(float dt, bool control) {
    world::World& w = *m_host.world;
    for (size_t i = 0; i < m_scripted.size();) {
        Guard& g = m_scripted[i];
        world::Entity* e = w.Get(g.entity);
        if (!e) {
            m_scripted.erase(m_scripted.begin() + long(i));
            continue;
        }
        if (m_host.inSequence && m_host.inSequence(g.entity)) {
            // (held by a sequence: no base frame; the AI keeps up with the entity the sequence places)
            Placed(g.entity, e->world);
            g.lastClipTime = e->player.time;
            ++i;
            continue;
        }
        if (e->player.done) g.clipDone = true;
        if (g.clipLoops && e->player.time + 1e-4f < g.lastClipTime) g.clipDone = true;   // (a loop's end)
        g.lastClipTime = e->player.time;
        g.stateTime += dt;
        if (g.stateDone || g.clipDone || (g.moving && arrived(g))) {
            g.clipDone = false;
            spStateDone(g);
        }
        if (g.state == kSpFollow) spFollow(g);
        // (the root motion's scale while following: the clip's speed times it)
        const float speed = g.speed;
        g.speed *= g.followScale;
        move(g, dt);
        g.speed = speed;
        if (control) spPerceive(g);
        ++i;
    }
}

}  // namespace cane::sly4
