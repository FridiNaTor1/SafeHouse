// The springboards: see springboards.h.
#include "springboards.h"

#include "player.h"
#include "director.h"
#include "name_hash.h"

#include <cmath>
#include <cstdio>

namespace cane::sly4 {

namespace {
constexpr uint32_t kLaunchVel = 0x7ddb32eau, kLaunchRot = 0x7ddb2524u, kSettle = 0xe14281ccu;
constexpr uint32_t kNoControl = 0x7d0d427bu, kOrientToVel = 0xe019565du, kNoAirMoves = 0x846b9da2u;
constexpr float kDeg = 0.017453292f;   // (0x1be068)
}  // namespace

void Springboards::Load(Host host) {
    m_host = std::move(host);
    m_params.clear();
}

const Springboards::Params& Springboards::params(const world::Entity& e) {
    if (const auto it = m_params.find(e.name); it != m_params.end()) return it->second;
    Params p;
    // the definition (FUN_001bd668): LaunchVel, LaunchRot
    if (e.def && e.def->node) {
        e.def->node.GetFloat(kLaunchVel, &p.vel, 0.0f);
        e.def->node.GetVec3(kLaunchRot, p.rot, p.rot);
    }
    // its instance record (FUN_001bddc0): LaunchRot / LaunchVel default to the definition's; the rest is its own
    if (const ape::XmbNode r = m_host.instanceRecord ? m_host.instanceRecord(e.name) : ape::XmbNode(); r && r.NameHash() == kClass) {
        r.GetFloat(kLaunchVel, &p.vel, p.vel);
        float rot[3]{p.rot[0], p.rot[1], p.rot[2]};
        r.GetVec3(kLaunchRot, rot, rot);
        // (vf 0x1c: the entity keeps the definition's turn while its own is the zero vector)
        if (rot[0] != 0 || rot[1] != 0 || rot[2] != 0) p.rot[0] = rot[0], p.rot[1] = rot[1], p.rot[2] = rot[2];
        r.GetFloat(kSettle, &p.settle, -1.0f);
        r.GetBool(kNoControl, &p.noControl, false);
        r.GetBool(kOrientToVel, &p.orientToVel, false);
        r.GetBool(kNoAirMoves, &p.noAirMoves, false);
    }
    if (m_host.trace) {
        char line[256];
        std::snprintf(line, sizeof line, "springboard %s: LaunchVel %.2f LaunchRot (%.1f %.1f %.1f)%s%s%s", e.name.c_str(), p.vel,
                      p.rot[0], p.rot[1], p.rot[2], p.noControl ? " noControl" : "", p.orientToVel ? " orientToVel" : "",
                      p.noAirMoves ? " noAirMoves" : "");
        m_host.trace(line);
    }
    return m_params.emplace(e.name, p).first->second;
}

void Springboards::Update(Player& collision, const std::vector<User>& users) {
    world::World* w = m_host.world;
    if (!w || users.empty()) return;
    bool anyone = false;
    for (const User& u : users) anyone |= u.player && u.player->SupportBody() != bphys::kNoBody;
    if (!anyone) return;
    for (const auto& ptr : w->Entities()) {
        world::Entity* e = ptr.get();
        if (!e || !e->def || !e->def->node || e->def->node.NameHash() != kClass) continue;
        const bphys::BodyId body = collision.EntityBody(e->name);
        if (body == bphys::kNoBody) continue;
        for (const User& u : users) {
            if (!u.player || u.player->SupportBody() != body) continue;
            const Params& p = params(*e);
            // the LaunchRot quaternion from its half angles (0x734560 cos, 0x734670 sin), its matrix's y row
            // (FUN_00553b10), in the entity's frame (FUN_00554270 with the frame's copy: the frame's axes, unscaled)
            const float hx = p.rot[0] * kDeg * 0.5f, hy = p.rot[1] * kDeg * 0.5f, hz = p.rot[2] * kDeg * 0.5f;
            const float sx = std::sin(hx), cx = std::cos(hx), sy = std::sin(hy), cy = std::cos(hy), sz = std::sin(hz), cz = std::cos(hz);
            const float qx = sy * sz * cx + cy * cz * sx, qy = sy * cz * cx + cy * sz * sx;
            const float qz = cy * sz * cx - sy * cz * sx, qw = cy * cz * cx - sy * sz * sx;
            const float ly[3]{(qx * qy - qw * qz) * 2, 1 - (qx * qx + qz * qz) * 2, (qy * qz + qw * qx) * 2};
            Player::Launch launch;
            for (int r = 0; r < 3; ++r) {
                float d = 0;
                for (int c = 0; c < 3; ++c) {
                    const float len = std::sqrt(e->world.at(0, c) * e->world.at(0, c) + e->world.at(1, c) * e->world.at(1, c) +
                                                e->world.at(2, c) * e->world.at(2, c));
                    if (len > 0) d += e->world.at(r, c) / len * ly[c];
                }
                launch.vel[r] = d * p.vel;
            }
            launch.noControl = p.noControl, launch.orientToVel = p.orientToVel, launch.noAirMoves = p.noAirMoves;
            u.player->Springboard(launch);
            // its lifetime: "entity" = the player (FUN_004bb534 0x7a30d7e3, when the director has it), "activate"
            if (e->lifetime) {
                if (const auto o = e->lifetime->objects.find(ape::HashName("entity")); o != e->lifetime->objects.end()) o->second = u.entity;
                e->lifetime->ChangeState("activate");
            } else if (e->lifetimePending) {
                e->pendingLifetimeState = "activate";
            }
            if (m_host.trace) {
                char line[256];
                std::snprintf(line, sizeof line, "springboard %s launches entity %d: v (%.2f %.2f %.2f)", e->name.c_str(), u.entity,
                              launch.vel[0], launch.vel[1], launch.vel[2]);
                m_host.trace(line);
            }
        }
    }
}

}  // namespace cane::sly4
