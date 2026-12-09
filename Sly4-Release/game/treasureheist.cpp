// The treasure heist: the original's Microgame_ReturnTreasure. See treasureheist.h.
#include "treasureheist.h"

#include "player.h"
#include "tuning.h"

#include "director.h"
#include "name_hash.h"
#include "world/hud.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cane::sly4 {

namespace {
constexpr float kPi = 3.14159265358979323846f;

// 0.5 - 0.5 cos(pi t), t clamped to [0, 1] (FUN_00425f18 / FUN_00426380: (cos(pi - pi t) + 1) / 2)
float ease(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return (std::cos(kPi - t * kPi) + 1.0f) * 0.5f;
}

// a rotation matrix's quaternion (x y z w), the columns normalised (the bone frames carry no scale here, but the item's
// own matrix may)
void quatOf(const world::Mat4& m, float q[4]) {
    float c[3][3];
    for (int col = 0; col < 3; ++col) {
        const float l = std::sqrt(m.at(0, col) * m.at(0, col) + m.at(1, col) * m.at(1, col) + m.at(2, col) * m.at(2, col));
        for (int r = 0; r < 3; ++r) c[r][col] = l > 1e-6f ? m.at(r, col) / l : 0.0f;
    }
    const float tr = c[0][0] + c[1][1] + c[2][2];
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2;
        q[3] = 0.25f * s, q[0] = (c[2][1] - c[1][2]) / s, q[1] = (c[0][2] - c[2][0]) / s, q[2] = (c[1][0] - c[0][1]) / s;
    } else if (c[0][0] > c[1][1] && c[0][0] > c[2][2]) {
        const float s = std::sqrt(1.0f + c[0][0] - c[1][1] - c[2][2]) * 2;
        q[3] = (c[2][1] - c[1][2]) / s, q[0] = 0.25f * s, q[1] = (c[0][1] + c[1][0]) / s, q[2] = (c[0][2] + c[2][0]) / s;
    } else if (c[1][1] > c[2][2]) {
        const float s = std::sqrt(1.0f + c[1][1] - c[0][0] - c[2][2]) * 2;
        q[3] = (c[0][2] - c[2][0]) / s, q[0] = (c[0][1] + c[1][0]) / s, q[1] = 0.25f * s, q[2] = (c[1][2] + c[2][1]) / s;
    } else {
        const float s = std::sqrt(1.0f + c[2][2] - c[0][0] - c[1][1]) * 2;
        q[3] = (c[1][0] - c[0][1]) / s, q[0] = (c[0][2] + c[2][0]) / s, q[1] = (c[1][2] + c[2][1]) / s, q[2] = 0.25f * s;
    }
}
}  // namespace

float TreasureHeist::tune(const char* key, float def) const { return m_host.tuning ? m_host.tuning->Float(key, def) : def; }

void TreasureHeist::Start(Host host) {
    m_host = std::move(host);
    m_active = m_paused = false;
    m_collector = nullptr;
    m_treasure = m_collectorEntity = -1;
    // FUN_00424d78: the director by its hash 0x9f90e54f, started (its "start" state) and kept for the level
    m_script = m_host.directors && m_host.directors->Def("MGReturnTreasure_Lifetime")
                   ? m_host.directors->Start("MGReturnTreasure_Lifetime", "start")
                   : nullptr;
}

void TreasureHeist::Stop() {
    if (m_active) end(false);
    // FUN_00424f24: "end" to the director, which then finishes as a one-shot (+0x88 |= 0x200)
    if (m_script && m_host.directors) {
        for (ape::Director* d : m_host.directors->All())
            if (d == m_script && !d->ended) d->ChangeState("end"), d->oneShot = true;
    }
    m_script = nullptr;
}

void TreasureHeist::message(const char* state) {
    if (!m_script || !m_host.directors) return;
    for (ape::Director* d : m_host.directors->All())
        if (d == m_script && !d->ended) {
            d->ChangeState(state);
            return;
        }
    m_script = nullptr;   // (the level dropped it)
}

bool TreasureHeist::Begin(Player& collector, int collectorEntity, int treasure, float lifetime, const Carry& carry) {
    if (m_active || !m_host.world) return false;   // (FUN_00424fb8: only when not running, +0xa4 bit 31 clear)
    world::World& w = *m_host.world;
    world::Entity* item = w.Get(treasure);
    world::Entity* who = w.Get(collectorEntity);
    if (!item || !who) return false;
    m_active = true;
    m_paused = false;
    m_collector = &collector;
    m_collectorEntity = collectorEntity;
    m_treasure = treasure;
    m_hurts = collector.Hurts();
    // the director's variables (FUN_004bb534: "treasure" 0x811b12af, "TreasureCollector" 0xcbc95e9e)
    if (m_script) {
        m_script->objects[ape::HashName("Treasure")] = treasure;
        m_script->objects[ape::HashName("TreasureCollector")] = collectorEntity;
    }
    // the carry place from the collector's character definition (FUN_002025b0, +0x5f0 / +0x600 / +0x610)
    m_bone = carry.bone;
    const float* rot = carry.rot;
    const float target[3]{carry.offset[0], carry.offset[1], carry.offset[2]};
    // FUN_002025b0's quaternion of the turn (radians, half angles; its sign as the original builds it)
    {
        const float hx = rot[0] * 0.5f, hy = rot[1] * 0.5f, hz = rot[2] * 0.5f;
        const float sx = std::sin(hx), sy = std::sin(hy), sz = std::sin(hz), cx = std::cos(hx), cy = std::cos(hy), cz = std::cos(hz);
        // (0x734560 is the cosine, 0x734670 the sine: RPCS3 h1 Bentley (0, 135, -0.5) degrees -> (-0.004, 0.924, -0.002, 0.383))
        m_q1[0] = cy * cz * sx + sy * sz * cx;
        m_q1[1] = cy * sz * sx + sy * cz * cx;
        m_q1[2] = cy * sz * cx - sy * cz * sx;
        m_q1[3] = cy * cz * cx - sy * sz * sx;
    }
    // the item's lifetime (vf 0x110 -> "treasureCollectStart"), its state 10, its Interact and body off (the host's
    // Collectibles keeps it out of the Interact list while it is carried)
    if (item->lifetime) item->lifetime->ChangeState("treasureCollectStart");
    // the item's place and turn in the bone's frame (FUN_00424fb8: the bone's world matrix inverted, FUN_005554f8)
    const world::Mat4 frame = w.ObjectPose(*who, m_bone, "");
    const world::Mat4 local = frame.inverseAffine() * item->world;
    const float lift = tune("Microgame.ReturnTreasure.PosMoveYOffset", 2.0f);
    for (int k = 0; k < 3; ++k) {
        m_p[0][k] = local.at(k, 3);
        m_p[1][k] = m_p[0][k];
        m_p[2][k] = target[k];
        m_p[3][k] = target[k];
    }
    m_p[1][1] += lift;
    m_p[2][1] += lift;
    quatOf(local, m_q0);
    // the scales: the item's own (its node +0x90) to the end scale (the static at 0x10549d0)
    for (int k = 0; k < 3; ++k) {
        // (in the bone's frame, as the node's scale is: RPCS3 h1 LuckyNeco on Bentley's SeatC (0.817, 1.146, 0.817))
        const float l = std::sqrt(local.at(0, k) * local.at(0, k) + local.at(1, k) * local.at(1, k) + local.at(2, k) * local.at(2, k));
        m_s0[k] = m_scale[k] = l > 1e-6f ? l : 1.0f;
        m_s1[k] = carry.scale[k];
    }
    w.Attach(*item, *who, m_bone, "", world::Mat4{});
    pose();
    if (m_host.trace) {
        char line[240];
        std::snprintf(line, sizeof line, "treasure heist: p0 %.3f %.3f %.3f p3 %.3f %.3f %.3f q0 %.3f %.3f %.3f %.3f q1 %.3f %.3f %.3f %.3f s0 %.3f %.3f %.3f",
                      m_p[0][0], m_p[0][1], m_p[0][2], m_p[3][0], m_p[3][1], m_p[3][2], m_q0[0], m_q0[1], m_q0[2], m_q0[3], m_q1[0],
                      m_q1[1], m_q1[2], m_q1[3], m_s0[0], m_s0[1], m_s0[2]);
        m_host.trace(line);
    }
    message("MoveToBackStart");
    m_lifetime = m_left = lifetime;
    m_time = 0;
    m_phase = 0;
    if (lifetime > 0) timerText(true, true);
    if (m_host.trace) {
        char line[200];
        std::snprintf(line, sizeof line, "treasure heist: %s took %s (%.2f s, bone %s)", who->name.c_str(), item->name.c_str(), lifetime,
                      m_bone.empty() ? "-" : m_bone.c_str());
        m_host.trace(line);
    }
    return true;
}

// FUN_00425f18 (with FUN_0042685c each frame): the Bezier place and the lerped turn while moving, the end place after
void TreasureHeist::pose() {
    world::Entity* item = m_host.world ? m_host.world->Get(m_treasure) : nullptr;
    if (!item) return;
    float pos[3], q[4];
    if (m_phase == 0) {
        const float t = tune("Microgame.ReturnTreasure.PosInterpTime", 1.5f) > 0
                            ? m_time / tune("Microgame.ReturnTreasure.PosInterpTime", 1.5f) : 1.0f;
        const float e = ease(t), u = 1 - e;
        const float b0 = u * u * u, b1 = 3 * u * u * e, b2 = 3 * u * e * e, b3 = e * e * e;
        for (int k = 0; k < 3; ++k) pos[k] = b0 * m_p[0][k] + b1 * m_p[1][k] + b2 * m_p[2][k] + b3 * m_p[3][k];
        // the turn: the shorter way; a near one lerped (dot > 0.99), else slerped
        float q1[4]{m_q1[0], m_q1[1], m_q1[2], m_q1[3]};
        float dot = m_q0[0] * q1[0] + m_q0[1] * q1[1] + m_q0[2] * q1[2] + m_q0[3] * q1[3];
        if (dot < 0) {
            dot = -dot;
            for (float& v : q1) v = -v;
        }
        if (dot > 0.99f) {
            for (int k = 0; k < 4; ++k) q[k] = m_q0[k] + (q1[k] - m_q0[k]) * e;
        } else {
            const float a = std::acos(std::min(1.0f, dot)), sa = std::sin(a);
            const float wa = std::sin((1 - e) * a) / sa, wb = std::sin(e * a) / sa;
            for (int k = 0; k < 4; ++k) q[k] = m_q0[k] * wa + q1[k] * wb;
        }
    } else {
        for (int k = 0; k < 3; ++k) pos[k] = m_p[3][k];
        for (int k = 0; k < 4; ++k) q[k] = m_q1[k];
    }
    const float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    hp::hk::Qs qs;
    for (int k = 0; k < 4; ++k) qs.r[size_t(k)] = l > 1e-6f ? q[k] / l : (k == 3 ? 1.0f : 0.0f);
    for (int k = 0; k < 3; ++k) qs.t[size_t(k)] = pos[k], qs.s[size_t(k)] = m_scale[k];
    item->attachLocal = world::FromQs(qs);
}

void TreasureHeist::timerText(bool show, bool trigger) {
    char text[32];
    std::snprintf(text, sizeof text, "%2.2f", m_left);
    const ape::Hud* hud = ape::Hud_Find("Timer");
    if (!hud) return;
    if (show || !hud->shown) {
        ape::Hud_Show("Timer", text, -1);
        if (trigger) ape::Hud_Retrigger("Timer");   // (FUN_00363890 on a shown HUD: its onUpdate)
    } else {
        ape::Hud_SetText("Timer", 0, text);   // (FUN_00367530)
    }
}

void TreasureHeist::Update(float dt) {
    if (!m_active || m_paused) return;
    world::World& w = *m_host.world;
    if (!w.Get(m_treasure) || !w.Get(m_collectorEntity)) {
        end(true);
        return;
    }
    if (m_collector && m_collector->Hurts() != m_hurts) {   // (FUN_001275b8 -> FUN_0047bc88 -> FUN_0042681c)
        end(true);
        return;
    }
    if (m_phase == 0) {
        m_time += dt;
        pose();
        if (m_time >= tune("Microgame.ReturnTreasure.PosInterpTime", 1.5f)) {
            message("MoveToBackEnd");
            m_time = 0;
            m_phase = 1;
        }
    } else if (m_phase == 1) {
        m_time += dt;
        const float span = tune("Microgame.ReturnTreasure.ScaleInterpTime", 1.5f);
        const float e = ease(span > 0 ? m_time / span : 1.0f);
        for (int k = 0; k < 3; ++k) m_scale[k] = m_s0[k] + (m_s1[k] - m_s0[k]) * e;
        pose();
        if (m_time >= span) m_time = 0, m_phase = 2;
    }
    if (m_lifetime <= 0) return;
    // the countdown: at or under CountDownStartTime each new whole second shows the Timer again (its onUpdate)
    const float before = std::floor(m_left);
    m_left = std::max(0.0f, m_left - dt);
    const bool tick = before <= tune("Microgame.ReturnTreasure.CountDownStartTime", 10.0f) && std::fabs(before - std::floor(m_left)) >= 1e-5f;
    timerText(tick, tick);
    if (m_left <= 0) end(true);
}

void TreasureHeist::Hurt(const Player& who) {
    if (m_active && &who == m_collector) end(true);
}

void TreasureHeist::Lose() {
    if (m_active) end(true);
}

bool TreasureHeist::Deliver() {
    if (!m_active) return false;
    message("OnTreasureSuccess");
    const int treasure = m_treasure;
    const Player* who = m_collector;
    // (FUN_002e66f4 + the pending collect: the host's; the item leaves the collector first, FUN_00425ba8(0))
    if (world::Entity* item = m_host.world->Get(treasure)) item->attachTo = -1;
    m_treasure = -1;
    end(false);
    if (m_host.deliver) m_host.deliver(treasure, who);
    return true;
}

void TreasureHeist::Pause(bool paused) {
    if (!m_active || paused == m_paused) return;
    m_paused = paused;
    if (paused) ape::Hud_Hide("Timer");
    else if (m_lifetime > 0) timerText(true, false);
    // (the item's vf 0x60: hidden while paused)
    if (world::Entity* item = m_host.world->Get(m_treasure)) m_host.world->SetVisible(*item, !paused, true);
}

void TreasureHeist::end(bool lost) {
    if (!m_active) return;
    m_active = false;
    m_paused = false;
    const int treasure = m_treasure;
    if (treasure >= 0) {
        if (lost) message("OnTreasureKill");
        if (world::Entity* item = m_host.world->Get(treasure)) item->attachTo = -1;   // (FUN_000d72c0)
        if (lost && m_host.destroy) m_host.destroy(treasure);   // (vf 0x160 with its HealthMax)
    }
    if (m_lifetime > 0) ape::Hud_Hide("Timer");
    if (lost) ape::Hud_Show("Tip", "$STR_TREASURE_LOST", 3.0f);   // (FUN_0036735c(3.0, "Tip", ...))
    if (const ape::Hud* ticker = ape::Hud_Find("Ticker"); ticker && ticker->shown) {
        ape::Hud_SetText("Ticker", 0, "");
        ape::Hud_Hide("Ticker");
    }
    if (m_host.trace) m_host.trace(std::string("treasure heist: ") + (lost ? "lost" : "delivered"));
    m_collector = nullptr;
    m_treasure = m_collectorEntity = -1;
    m_lifetime = m_left = m_time = 0;
    m_phase = 0;
    for (int k = 0; k < 3; ++k) m_scale[k] = 1;
}

}  // namespace cane::sly4
