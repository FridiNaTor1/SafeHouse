// The stealth takedown: the ground state's sneak record (FUN_001978f0), the player's takedown state 4
// (FUN_0013d618) and its guard side (the AI's message handler FUN_00031008, vf 0x2c FUN_00030898), the guards' bodies
// (EntityComp.Physics, FUN_00261fe0) the players meet. RPCS3 build/ref/slam2 (notes/PROGRESS.md).
#include "actors.h"

#include "awards.h"
#include "progress.h"

#include "name_hash.h"
#include "world/world.h"
#include "hackpack-engine/game/collision_layers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

namespace cane::sly4 {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180.0f;

// the guard states the takedown reads (actors.cpp's enum)
constexpr int kAudioDetection = 7, kLostTrail = 10, kHitReactHeavy = 41, kSneakHitReact = 43, kSneakAttack = 44,
              kEndSneakHitReact = 45, kStunned = 49, kSleepRecover = 52, kDead = 58;

float wrapPi(float a) {
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}
// the yaw of the shortest turn from a to b, t of the way (FUN_0074c0c8's slerp of two turns about the vertical)
float turn(float a, float b, float t) { return wrapPi(a + wrapPi(b - a) * t); }
bool traceOn() {
    static const bool on = std::getenv("SLY4_TAKEDOWN_TRACE") != nullptr;
    return on;
}

}  // namespace

// ---------------------------------------------------------------- the sneak record
// FUN_001978f0 (the ground state, 600-800): with Sneak (13) or Pickpocket (46), not sprinting (the move state 3), the
// targeting's Visual channel's targets in turn (FUN_00271c08): an AI (FUN_00735080 3) unaware (vf 0x68: not alerted,
// not NoTarget, not in 0x29..0x3a) or asleep (vf 0x98: 0x31..0x34), |dy| <= Sneak.HeightDiffMax, within Sneak.RadiusMid,
// Sly at least Sneak.AngleMin off his facing (asleep: any side) and, with Sneak.RaycastMode, a clear line (layer 13,
// FUN_0074e460) from the character's point (FUN_0026a540) to his (vf 0x11c): the first such is the target, else none.
// The current target ([1]) stays while he is valid and unaware or asleep, within RadiusMax, and (another found) within
// RadiusMid, unless he is the one the line found blocked with no other found. The sticky target ([2]) follows [1]
// whenever there is one. The flags: [1] within RadiusMin and Sneak.PickPocket.DetectDist and Sly within
// PickPocket.Angle of his back (asleep: any side): bit 17 within TakedownDist, not searching (vf 0x5c: 7..10), not asleep
// (the takedown); bit 18 with Pickpocket and a pocket left (the pickpocket); bit 29 with Sneak and either (the sneak
// move); beyond RadiusMid bit 29 goes
void Actors::Sneak(PlayerInput& in) {
    in.sneak = in.sneakAttack = in.sneakFace = false;
    Player* p = m_host.player;
    world::World* w = m_host.world;
    if (!p || !w) return;
    SneakRecord& r = m_sneak[p];
    const Tuning* t = m_host.tuning;
    auto tf = [&](const char* key, float def) { return t ? t->Float(key, def) : def; };
    // (EBOOT defaults: FUN_0019fed0, not in Tuning.xmb)
    const float angleMin = tf("Entity.Character.Sneak.AngleMin", 90.0f), radiusMin = tf("Entity.Character.Sneak.RadiusMin", 6.0f),
                radiusMid = tf("Entity.Character.Sneak.RadiusMid", 7.5f), radiusMax = tf("Entity.Character.Sneak.RadiusMax", 9.0f),
                heightMax = tf("Entity.Character.Sneak.HeightDiffMax", 2.0f),
                detect = tf("Entity.Character.Sneak.PickPocket.DetectDist", 7.5f),
                pocketAngle = tf("Entity.Character.Sneak.PickPocket.Angle", 120.0f),
                reach = tf("Entity.Character.Sneak.TakedownDist", 4.0f);
    const bool raycast = tf("Entity.Character.Sneak.RaycastMode", 1.0f) != 0;
    // (only the ground state keeps the record: an attack, the air, the actions leave it as it is)
    if (p->State() != Player::Mode::Ground || p->Fight().Attacking() || TakingDown(p)) return;
    auto guardOf = [&](int entity) -> Guard* {
        Guard* g = entity >= 0 ? find(entity) : nullptr;
        return g && !g->dead && w->Get(g->entity) ? g : nullptr;
    };
    auto asleep = [](const Guard& g) { return g.state > 0x30 && g.state < 0x35; };
    auto unaware = [&](const Guard& g) {
        return !g.alerted && !g.s.noTarget && !(g.state > 0x28 && g.state < 0x3b && !asleep(g));
    };
    const float* feet = p->Position();
    const world::Entity* pe = w->Get(p->EntityId());
    auto pointOf = [](const world::Entity& e) {
        return e.def ? e.world.point(e.def->characterTargetOffset) : std::array<float, 3>{e.world.at(0, 3), e.world.at(1, 3) + 1, e.world.at(2, 3)};
    };
    // the candidates' scan
    Guard* found = nullptr;
    bool currentBlocked = false;
    const bool sprinting = in.sprint && (in.moveX != 0 || in.moveY != 0);
    if ((p->HasAbility(13) || p->HasAbility(46)) && !sprinting && pe) {
        if (const world::VisualTargeting* channel = p->TargetChannel(ape::HashName("Visual"))) {
            const float yaw = p->Yaw();
            const float* o = p->TargetOffset();
            const float c = std::cos(yaw), s = std::sin(yaw);
            const float origin[3]{feet[0] + c * o[0] + s * o[2], feet[1] + o[1], feet[2] - s * o[0] + c * o[2]};
            std::vector<world::VisualTarget> candidates;
            for (const Guard& g : m_guards)
                if (const world::Entity* ge = w->Get(g.entity); ge && !g.dead) candidates.push_back({g.entity, pointOf(*ge)});
            const world::TargetFrame frame{{origin[0], origin[1], origin[2]}, {s, 0, c}};
            const auto from = pointOf(*pe);
            for (const world::VisualTarget& v : world::RankVisualTargets(*channel, frame, candidates)) {
                Guard* g = guardOf(v.entityId);
                if (!g || !(unaware(*g) || asleep(*g))) continue;
                const float d[3]{feet[0] - g->pos[0], feet[1] - g->pos[1], feet[2] - g->pos[2]};
                const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                if (std::fabs(d[1]) > heightMax || d2 > radiusMid * radiusMid) continue;
                const float l = std::sqrt(d2);
                const float cosA = l > 1e-6f ? (d[0] * std::sin(g->yaw) + d[2] * std::cos(g->yaw)) / l : 1.0f;
                if (!asleep(*g) && std::acos(std::clamp(cosA, -1.0f, 1.0f)) < angleMin * kDeg) continue;
                if (raycast && p->Blocked(from.data(), v.position.data(), game::kCollisionLayers[13])) {
                    currentBlocked = currentBlocked || g->entity == r.target;
                    continue;
                }
                found = g;
                break;
            }
        }
    }
    // the current target's hysteresis
    Guard* cur = guardOf(r.target);
    float curD2 = 3.4e38f;
    if (cur) {
        const float d[3]{cur->pos[0] - feet[0], cur->pos[1] - feet[1], cur->pos[2] - feet[2]};
        curD2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    }
    if (!cur || !(unaware(*cur) || asleep(*cur)) || (found && found != cur && curD2 > radiusMid * radiusMid) ||
        curD2 > radiusMax * radiusMax || (!found && currentBlocked) || sprinting) {
        r.target = found ? found->entity : -1;
        cur = found;
    }
    if (r.sticky >= 0 && !guardOf(r.sticky)) r.sticky = -1;
    if (cur) r.sticky = cur->entity;
    r.takedown = r.pocket = false;
    if (!cur) {
        r.move = false;
    } else {
        const float d[3]{cur->pos[0] - feet[0], cur->pos[1] - feet[1], cur->pos[2] - feet[2]};
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (d2 < radiusMin * radiusMin) {
            if (d2 <= detect * detect) {
                const float l = std::sqrt(d2);
                const float cosA = l > 1e-6f ? (d[0] * std::sin(cur->yaw) + d[2] * std::cos(cur->yaw)) / l : 1.0f;
                if (std::acos(std::clamp(cosA, -1.0f, 1.0f)) <= pocketAngle * kDeg || asleep(*cur)) {
                    const bool searching = cur->state >= kAudioDetection && cur->state <= kLostTrail;
                    if (d2 <= reach * reach && !searching && !asleep(*cur)) r.takedown = true;
                    if (p->HasAbility(46) && !cur->picked && !cur->inventory.Spent()) r.pocket = true;
                }
            }
            if (p->HasAbility(13) && (r.takedown || r.pocket)) r.move = true;
        } else if (d2 > radiusMid * radiusMid) {
            r.move = false;
        }
    }
    in.sneak = r.move;
    in.sneakAttack = r.takedown;
    if (r.move && cur) {
        in.sneakFace = true;
        in.sneakFaceX = cur->pos[0] - feet[0], in.sneakFaceZ = cur->pos[2] - feet[2];
        in.sneakFace = in.sneakFaceX != 0 || in.sneakFaceZ != 0;
    }
    if (traceOn() && m_host.trace) {
        static std::map<const Player*, std::string> last;
        char line[160];
        const Guard* tg = r.target >= 0 ? find(r.target) : nullptr;
        std::snprintf(line, sizeof line, "sneak: target %s sticky %d takedown %d pocket %d move %d", tg ? tg->name.c_str() : "-", r.sticky,
                      int(r.takedown), int(r.pocket), int(r.move));
        if (last[p] != line) m_host.trace(line), last[p] = line;
    }
}

// ---------------------------------------------------------------- the takedown's start
// FUN_001978f0 223: the combat component, the Combat ability (15), the sticky target's AI in SneakHitReact (vf 0x6c:
// 0x2b) within TakedownDist: Square without CustomTakedown (73) -> state 4; Triangle with LoudTakedown (74) -> state 4
// with +0x6c bit 31 (the coin ripper). 777: the takedown flag (bit 17) with CustomTakedown: Triangle -> state 4 (its
// director, substate 5)
bool Actors::Takedown(PlayerInput& in, bool* square) {
    if (square) *square = false;
    Player* p = m_host.player;
    if (!p || !m_host.world) return false;
    // (substate 5: Square (the pad's 0x200) sets the custom takedown director's "input" to 1)
    for (TakedownRun& r : m_takedowns)
        if (r.player == p && r.sub == 5 && !r.director.empty() && (in.square || in.squareHeld)) {
            if (m_host.takedownInput) m_host.takedownInput(r.director, 1);
            in.square = in.squareHeld = false;
            return true;
        }
    if (!in.square && !in.triangle) return false;
    // (FUN_001978f0 checks these whatever the combat component is doing: the sneak attack's follow-through may run)
    if (p->State() != Player::Mode::Ground || TakingDown(p) || !p->Fight().HasData()) return false;
    const SneakRecord& r = m_sneak[p];
    const float reach = m_host.tuning ? m_host.tuning->Float("Entity.Character.Sneak.TakedownDist", 4.0f) : 4.0f;
    const bool custom = p->HasAbility(73), loud = p->HasAbility(74);
    if (Guard* g = r.sticky >= 0 ? find(r.sticky) : nullptr; g && !g->dead && p->HasAbility(15) && g->state == kSneakHitReact) {
        const float* f = p->Position();
        const float d2 = (g->pos[0] - f[0]) * (g->pos[0] - f[0]) + (g->pos[1] - f[1]) * (g->pos[1] - f[1]) + (g->pos[2] - f[2]) * (g->pos[2] - f[2]);
        if (d2 <= reach * reach) {
            if (in.square && !custom) {
                beginTakedown(*p, *g, false);
                in.square = false;
                if (square) *square = true;
                return true;
            }
            if (in.triangle && loud) {
                beginTakedown(*p, *g, true);
                in.triangle = false;
                return true;
            }
        }
    }
    if (in.triangle && r.takedown && custom) {
        if (Guard* g = r.target >= 0 ? find(r.target) : nullptr; g && !g->dead) {
            beginTakedown(*p, *g, false);
            in.triangle = false;
            return true;
        }
    }
    return false;
}

bool Actors::SneakTarget(const Player* p) const {
    const auto it = m_sneak.find(p);
    return p && it != m_sneak.end() && it->second.target >= 0 && p->HasAbility(13);
}

bool Actors::SneakMove(const Player* p) const {
    const auto it = m_sneak.find(p);
    return it != m_sneak.end() && it->second.move;
}

bool Actors::TakingDown(const Player* p) const {
    for (const TakedownRun& r : m_takedowns)
        if (r.player == p) return true;
    return false;
}

// substate 0's enter: the player's flag 0x20000, the guard held (FUN_0001ccf4 -> vf 0x2c (0): [0x1d0] bit 7, the
// sneak attack's follow-up), both frames kept, the meeting frame: the player's place, turned from him to the guard
// about the vertical; the custom takedown -> 5, else Sneak_Attack_Slam_Start (FUN_002775a8: speed 1, blend 0.25)
void Actors::beginTakedown(Player& p, Guard& g, bool loud) {
    TakedownRun r;
    r.player = &p;
    r.guard = g.entity;
    r.loud = loud;
    r.startYaw = p.Yaw();
    const float* f = p.Position();
    std::copy(f, f + 3, r.meet);
    std::copy(g.pos, g.pos + 3, r.guardStart);
    r.guardStartYaw = g.yaw;
    const float dx = g.pos[0] - f[0], dz = g.pos[2] - f[2];
    r.meetYaw = dx != 0 || dz != 0 ? std::atan2(dx, dz) : p.Yaw();
    g.sneakFollow = true;
    g.heldBy = p.EntityId();
    r.sub = p.HasAbility(73) && !loud ? 5 : 0;
    if (r.sub == 0 && !p.HoldAction("Sneak_Attack_Slam_Start", r.startYaw, 0.25f)) p.HoldAction("Idle", r.startYaw, 0.25f);
    m_takedowns.push_back(r);
    if (m_host.trace) m_host.trace("takedown: " + g.name + (r.sub == 5 ? " (custom)" : loud ? " (loud)" : ""));
}

// the state's exit: the target let go (vf 0x28 (0)), the flag 0x20000 cleared
void Actors::endTakedown(const Player* p) {
    for (auto it = m_takedowns.begin(); it != m_takedowns.end();) {
        if (it->player != p) {
            ++it;
            continue;
        }
        if (Guard* g = find(it->guard)) g->heldBy = -1;
        it = m_takedowns.erase(it);
    }
}

// FUN_000d15c0 with the record SneakAttackAttach builds (FUN_001289b4): the guard (child +0xc0) hangs on the player's
// "Crook" (parent part +0xa0) by 0x9714a378 (+0xa8: a locator of the child's geometry, else a bone; the RatTrooper's
// geometry has it: locator_StealthKill on Spine_2), no offset, flags 0x90000000. Each frame (the attachment's update):
// the guard's matrix such that that locator of his sits on the Crook
void Actors::attachToCrook(TakedownRun& r, Guard& g) {
    world::World& w = *m_host.world;
    world::Entity* pe = w.Get(r.player->EntityId());
    world::Entity* ge = w.Get(g.entity);
    if (!pe || !ge || !pe->skeleton) return;
    static const uint32_t kCrook = ape::HashName("Crook");
    static const std::string kChild = "locator_StealthKill";   // 0x9714a378
    int crook = -1;
    for (size_t i = 0; i < pe->skeleton->bones.size() && i < pe->model.size(); ++i)
        if (ape::HashName(pe->skeleton->bones[i]) == kCrook) crook = int(i);
    if (crook < 0) return;
    // the locator in the guard's own frame (its bone's pose times the locator; the entity's frame itself when the
    // geometry has none: World::ObjectPose falls back to it)
    world::Mat4 at = ge->world.inverse() * w.ObjectPose(*ge, "", kChild);
    if (traceOn() && !r.attached && m_host.trace) {
        char buf[96];
        std::snprintf(buf, sizeof buf, " (%.2f %.2f %.2f)", at.at(0, 3), at.at(1, 3), at.at(2, 3));
        m_host.trace("takedown: attach " + g.name + " by " + kChild + buf);
    }
    r.attached = true;
    const world::Mat4 crookWorld = pe->world * pe->model[size_t(crook)];
    // root * at' * S = crook (at' the locator's matrix with its place scaled by the guard's scale)
    const float k = g.s.scale;
    for (int i = 0; i < 3; ++i) at.at(i, 3) *= k;
    world::Mat4 root = crookWorld * at.inverse();
    for (int c = 0; c < 3; ++c)
        for (int i = 0; i < 3; ++i) root.at(i, c) *= k;
    w.SetTransform(*ge, root);
    g.pos[0] = root.at(0, 3), g.pos[1] = root.at(1, 3), g.pos[2] = root.at(2, 3);
}

// ---------------------------------------------------------------- the takedown's frames
void Actors::updateTakedowns(float dt) {
    world::World& w = *m_host.world;
    const Tuning* t = m_host.tuning;
    const float interp = t ? t->Float("Entity.Character.Move.Ground.Takedown.InterpTime", 0.35f) : 0.35f;
    V3 offset{0, 0, 2.75f};
    if (t && t->Has("Entity.Character.Move.Ground.Takedown.Offset")) offset = t->Vec3("Entity.Character.Move.Ground.Takedown.Offset");
    for (size_t i = 0; i < m_takedowns.size();) {
        TakedownRun& r = m_takedowns[i];
        Player& p = *r.player;
        Guard* g = find(r.guard);
        world::Entity* ge = g ? w.Get(g->entity) : nullptr;
        // (the player left the state: a hit, a fall, a cutscene's teleport)
        const bool left = p.State() != Player::Mode::Action || p.Dead();
        if (left || (!ge && r.sub < 2)) {
            if (g) g->heldBy = -1;
            if (!left) p.EndAction(p.Yaw());
            m_takedowns.erase(m_takedowns.begin() + long(i));
            continue;
        }
        const bool fresh = std::exchange(r.fresh, false);
        r.t += fresh ? 0.0f : dt;
        // the meeting frame x Takedown.Offset: the guard's place in front of the player
        const float mc = std::cos(r.meetYaw), ms = std::sin(r.meetYaw);
        const float target[3]{r.meet[0] + mc * offset[0] + ms * offset[2], r.meet[1] + offset[1], r.meet[2] - ms * offset[0] + mc * offset[2]};
        auto next = [&](int sub) {
            r.sub = sub, r.t = 0, r.fresh = true;
        };
        if (r.sub == 0) {
            // (the guard in SneakAttack (vf 0x70: 0x2c): the slam)
            if (g->state == kSneakAttack) {
                next(1);
                continue;   // (substate 1's enter on this frame)
            }
            // t over InterpTime, eased (1 - cos(pi t)) / 2: the player turned to the meeting frame, the guard turned
            // to it and moved to its offset
            const float u = std::min(r.t / std::max(1e-4f, interp), 1.0f);
            const float e = (1.0f - std::cos(kPi * u)) * 0.5f;
            p.SetActionYaw(turn(r.startYaw, r.meetYaw, e));
            for (int k = 0; k < 3; ++k) g->pos[k] = r.guardStart[k] + (target[k] - r.guardStart[k]) * e;
            g->yaw = turn(r.guardStartYaw, r.meetYaw, e);
            g->faceDir[0] = std::sin(g->yaw), g->faceDir[2] = std::cos(g->yaw);
            placeBody(*g);
            w.SetTransform(*ge, placement(*g));
            ++i;
            continue;
        }
        if (r.sub == 1) {
            if (fresh) {
                // the enter: both at the meeting frame; Sneak_Attack_Slam / CoinRipper (DAT_00acad64 by bit 31: speed 1,
                // blend 0.25); a heavy (vf 0x94) reacts now (FUN_0001cca8 -> vf 0x2c (1): SneakSyncReact) and his body
                // goes (FUN_00260c14); the pockets' "loud" bit (FUN_000d935c +0x34 bit 30) from bit 31
                p.SetActionYaw(r.meetYaw);
                std::copy(target, target + 3, g->pos);
                g->yaw = r.meetYaw;
                g->faceDir[0] = std::sin(g->yaw), g->faceDir[2] = std::cos(g->yaw);
                w.SetTransform(*ge, placement(*g));
                if (!p.HoldAction(r.loud ? "Sneak_Attack_CoinRipper" : "Sneak_Attack_Slam", r.meetYaw, 0.25f)) {
                    // (no such clip: the state ends at once, as FUN_0029879c on no clip)
                    next(2);
                    continue;
                }
                if (g->s.heavy) {
                    play(*g, "SneakSyncReact");
                    setBody(*g, false);
                }
                if (traceOn() && m_host.trace) m_host.trace("takedown: slam (" + g->name + " at " + std::to_string(r.t) + ")");
            } else if (r.attached && ge) {
                attachToCrook(r, *g);
            }
            if (p.ActionClipDone()) next(2);
            ++i;
            continue;
        }
        if (r.sub == 2 || r.sub == 6) {
            // the end: counted (FUN_0013d530), back to the ground state, the guard let go (FUN_000d72c0); the facing
            // the matrix's -z (the slam ends turned around: RPCS3 slam2 -76.6 -> 103.4 degrees at once)
            {
                // (the profile's counter, saturating below 255: the award StealthTakedown (0x93d26e8c) at
                // AwardNumTakedowns)
                auto& values = progress::Current().values;
                int64_t& count = values["Takedowns"];
                if (count < 255) ++count, progress::Changed();
                if (count >= int64_t(t ? t->Float("Entity.Character.Move.Ground.Takedown.AwardNumTakedowns", 15.0f) : 15.0f))
                    awards::Give("StealthTakedown");
            }
            if (g) g->heldBy = -1;
            p.EndAction(r.sub == 2 ? wrapPi(p.Yaw() + kPi) : p.Yaw());
            if (traceOn() && m_host.trace) m_host.trace("takedown: done");
            m_takedowns.erase(m_takedowns.begin() + long(i));
            continue;
        }
        if (r.sub == 5) {
            // the custom takedown: "%s_Stealth_Takedown" (the character's name), This the player, Enemy the guard;
            // Square (the pad's 0x200) sets its "input" to 1; its "finish" state moves the player by the clip's motion
            // (FUN_00298ac8 -> the body's velocity); the director ended / gone -> 6
            if (fresh) {
                const world::Entity* pe = w.Get(p.EntityId());
                std::string who = pe && pe->def ? pe->def->name : std::string("Sly");
                if (const size_t u = who.find('_'); u != std::string::npos) who.resize(u);
                r.director = who + "_Stealth_Takedown";
                if (!m_host.takedownScript || !m_host.takedownScript(r.director, p.EntityId(), g->entity)) r.director.clear();
            }
            if (r.director.empty() || (!fresh && m_host.takedownState && m_host.takedownState(r.director).empty())) {
                next(6);
                continue;
            }
            ++i;
            continue;
        }
        ++i;
    }
}

// ---------------------------------------------------------------- the guard's messages
// FUN_00031008: SneakAttackStart -> 0x2c (unless in it); SneakAttackFail -> 0x2d; SilentObliteration: the shrink's
// timer ([0x6a] = AI.ShrinkTime) and the lamp off; PlayerKill / Kill: knocked out (FUN_00030ad0; the entity's vf 0x60
// (1), +0xb0 bit 12); Slam: Death (0x38) with DeathImpact
bool Actors::Message(int entity, const std::string& event) {
    Guard* g = find(entity);
    if (!g) return false;
    const uint32_t h = ape::HashName(event);
    static const uint32_t kStart = ape::HashName("SneakAttackStart"), kFail = ape::HashName("SneakAttackFail"),
                          kSilent = ape::HashName("SilentObliteration"), kPlayerKill = ape::HashName("PlayerKill"),
                          kKill = ape::HashName("Kill"), kSlam = ape::HashName("Slam"),
                          kBombAttached = ape::HashName("BombAttached"), kPanic = ape::HashName("Panic");
    if (h == kStart) {
        if (g->state != kSneakAttack && !g->dead) setState(*g, kSneakAttack);
    } else if (h == kFail) {
        if (!g->dead) setState(*g, kEndSneakHitReact);
    } else if (h == kSilent) {
        if (!g->dead) {
            g->shrink = m_host.tuning ? m_host.tuning->Float("AI.ShrinkTime", 10.0f) : 10.0f;
            lamp(*g, false);
        }
    } else if (h == kPlayerKill || h == kKill) {
        if (h == kPlayerKill) g->hitByPlayer = true;
        kill(*g, h == kKill ? "takedown" : "player kill");
        setBody(*g, false);
        setState(*g, kDead);
    } else if (h == kBombAttached) {
        bombAttached(*g);
    } else if (h == kPanic) {
        // (0x04861257: [0x6b] = AI.ScareTime; the frame's panic then starts the run)
        g->panic = m_host.tuning ? m_host.tuning->Float("AI.ScareTime", 5.0f) : 5.0f;
    } else if (h == kSlam) {
        g->hitByPlayer = true;
        setState(*g, 56);
        if (hasClip(*g, "DeathImpact")) play(*g, "DeathImpact");
    } else {
        return false;
    }
    if (m_host.trace) m_host.trace("guard " + g->name + " message " + event);
    return true;
}

// ---------------------------------------------------------------- the guards' bodies
// FUN_00261fe0: the AI's EntityComp.Physics body, the definition's proxy (as the player's: Size / Offset, BottomRadius)
// on the enemy layer 9, which meets the player's layer 8 (game::kCollisionLayers); keyframed to the guard's matrix
void Actors::placeBody(Guard& g, const world::Mat4* at) {
    Player* owner = m_host.collision ? m_host.collision : m_host.player;
    world::Entity* e = m_host.world ? m_host.world->Get(g.entity) : nullptr;
    if (!owner || !e || !e->def) return;
    if (g.body == bphys::kNoBody) {
        if (!g.bodyOn || g.dead) return;
        g.body = owner->AddCharacterBody(e->def, at ? *at : placement(g));
        return;
    }
    owner->PlaceCharacterBody(g.body, e->def, at ? *at : placement(g));
}

void Actors::setBody(Guard& g, bool on) {
    if (g.bodyOn == on) return;
    g.bodyOn = on;
    Player* owner = m_host.collision ? m_host.collision : m_host.player;
    if (!owner || g.body == bphys::kNoBody) return;
    if (!on) owner->SuspendCharacterBody(g.body);
    else placeBody(g);
}

void Actors::removeBody(Guard& g) {
    Player* owner = m_host.collision ? m_host.collision : m_host.player;
    if (owner && g.body != bphys::kNoBody) owner->RemoveCharacterBody(g.body);
    g.body = bphys::kNoBody;
}

}  // namespace cane::sly4
