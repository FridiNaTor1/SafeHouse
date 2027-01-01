// The radar HUD: see radar.h.
#include "radar.h"

#include <cmath>
#include <cstdio>

#include "../../ape-common/world/hud.h"
#include "../../ape-common/world/hud3d.h"

namespace cane::sly4 {

namespace {
constexpr const char* kHud = "Radar";
}

bool RadarHud::Load() {
    *this = RadarHud{};
    const ape::Hud* h = ape::Hud_Find(kHud);
    if (!h || !h->node) return false;
    auto str = [&](uint32_t hash) { const char* s = h->node.GetString(hash); return std::string(s ? s : ""); };
    m_disc = str(0x57fbaf97u), m_waypoint = str(0x4853b1e7u), m_edge = str(0x2d45a764u), m_enemy = str(0x1395597cu), m_player = str(0x5ccad404u);
    m_hideout = str(0x66ddb9c0u);
    h->node.GetFloat(0x81b883b4u, &m_displayRadius, 0.9f);
    h->node.GetFloat(ape::HashName("WorldRadius"), &m_worldRadius, 35.0f);
    const uint8_t red[4]{255, 0, 0, 255};
    uint8_t c[4];
    h->node.GetColour(ape::HashName("EnemyColor"), c, red);
    for (int i = 0; i < 4; ++i) m_enemyColour[i] = float(c[i]) / 255.0f;
    m_loaded = !m_disc.empty() && m_worldRadius > 0;
    m_wait = m_deactivate;
    return m_loaded;
}

void RadarHud::hideCopies(const char* prefix, int from, int to, const std::string& geom) {
    for (int i = from; i < to; ++i) {
        char key[32];
        std::snprintf(key, sizeof key, "%s_%02d", prefix, i + 1);
        world::Hud3D_SetCopy(kHud, key, geom, nullptr);
    }
}

void RadarHud::Update(float dt, const Frame& f) {
    if (!m_loaded) return;
    // (FUN_0029a978's end: hidden at once, shown RadarDeactivateTime after)
    if (!f.allowed) {
        if (m_shown) ape::Hud_Hide(kHud), m_shown = false;
        m_wait = m_deactivate;
        hideCopies("RadarWaypoint", 0, m_wpShown, m_waypoint), m_wpShown = 0;
        hideCopies("RadarEdge", 0, m_edgeShown, m_edge), m_edgeShown = 0;
        hideCopies("RadarEnemy", 0, m_foeShown, m_enemy), m_foeShown = 0;
        hideCopies("RadarPlayer", 0, 1, m_player);
        hideCopies("RadarHideout", 0, 1, m_hideout);
        return;
    }
    if (!m_shown) {
        m_wait -= dt;
        if (m_wait > 0) return;
        m_wait = 0;
        ape::Hud_Show(kHud);
        m_shown = true;
    }
    agl::Mat4 disc;
    if (!world::Hud3D_PartWorld(kHud, m_disc, &disc)) return;
    // the camera's heading on the ground: up on the disc
    world::Vec3 fwd{f.camForward[0], 0, f.camForward[2]};
    float n = std::hypot(fwd[0], fwd[2]);
    if (n < 1e-5f) fwd = {0, 0, 1}, n = 1;
    fwd = {fwd[0] / n, 0, fwd[2] / n};
    const world::Vec3 right{fwd[2], 0, -fwd[0]};
    // (a world point -> the disc: inside WorldRadius scaled into DisplayRadius, beyond it on the rim)
    auto place = [&](const world::Vec3& p, float* x, float* y, bool* edge) {
        const float rx = p[0] - f.player[0], ry = p[1] - f.player[1], rz = p[2] - f.player[2];
        float lx = rx * right[0] + rz * right[2], ly = rx * fwd[0] + rz * fwd[2];
        const float d = std::sqrt(rx * rx + ry * ry + rz * rz);
        *edge = d > m_worldRadius;
        if (*edge) {
            const float h = std::hypot(lx, ly);
            lx = h > 1e-5f ? lx / h : 0, ly = h > 1e-5f ? ly / h : 1;
        } else {
            lx /= m_worldRadius, ly /= m_worldRadius;
        }
        *x = -lx * m_displayRadius, *y = ly * m_displayRadius;
    };
    auto at = [&](float x, float y, float turn) {
        agl::Mat4 m = disc;
        for (int r = 0; r < 3; ++r) m.at(r, 3) = disc.at(r, 3) + disc.at(r, 0) * x + disc.at(r, 1) * y;
        if (turn != 0) {
            const float c = std::cos(turn), s = std::sin(turn);
            for (int r = 0; r < 3; ++r) {
                const float ax = disc.at(r, 0), ay = disc.at(r, 1);
                m.at(r, 0) = ax * c - ay * s, m.at(r, 1) = ax * s + ay * c;   // (clockwise on the disc for turn > 0)
            }
        }
        return m;
    };
    float colour[4];
    if (!m_player.empty()) {
        // (the player at the centre, its heading against the camera's)
        for (int i = 0; i < 4; ++i) colour[i] = float(f.playerColour[i]) / 255.0f;
        const float px = f.playerForward[0] * right[0] + f.playerForward[2] * right[2];
        const float py = f.playerForward[0] * fwd[0] + f.playerForward[2] * fwd[2];
        const agl::Mat4 m = at(0, 0, std::atan2(-px, py));
        world::Hud3D_SetCopy(kHud, "RadarPlayer_01", m_player, &m, colour);
    }
    for (int i = 0; i < 4; ++i) colour[i] = float(f.waypointColour[i]) / 255.0f;
    int wp = 0, edge = 0;
    for (const world::Vec3& p : f.waypoints) {
        float x, y;
        bool rim;
        place(p, &x, &y, &rim);
        char key[32];
        if (rim && edge < 12 && !m_edge.empty()) {
            std::snprintf(key, sizeof key, "RadarEdge_%02d", ++edge);
            const agl::Mat4 m = at(x, y, std::atan2(x, y));
            world::Hud3D_SetCopy(kHud, key, m_edge, &m, colour);
        } else if (!rim && wp < 12 && !m_waypoint.empty()) {
            std::snprintf(key, sizeof key, "RadarWaypoint_%02d", ++wp);
            const agl::Mat4 m = at(x, y, 0);
            world::Hud3D_SetCopy(kHud, key, m_waypoint, &m, colour);
        }
    }
    hideCopies("RadarWaypoint", wp, m_wpShown, m_waypoint), m_wpShown = wp;
    hideCopies("RadarEdge", edge, m_edgeShown, m_edge), m_edgeShown = edge;
    // (FUN_00382308, +0x188) the Safehouse blip
    if (!m_hideout.empty()) {
        if (f.hideout) {
            float x, y, c[4];
            bool rim;
            place(f.hideoutPos, &x, &y, &rim);
            for (int i = 0; i < 4; ++i) c[i] = float(f.hideoutColour[i]) / 255.0f;
            const agl::Mat4 m = at(x, y, 0);
            world::Hud3D_SetCopy(kHud, "RadarHideout_01", m_hideout, &m, c);
        } else {
            hideCopies("RadarHideout", 0, 1, m_hideout);
        }
    }
    int foes = 0;
    for (const auto& e : f.foes) {
        if (foes >= 12 || m_enemy.empty()) break;
        const world::Vec3 p{e[0], e[1], e[2]};
        float x, y;
        bool rim;
        place(p, &x, &y, &rim);
        if (rim) continue;
        char key[32];
        std::snprintf(key, sizeof key, "RadarEnemy_%02d", ++foes);
        const agl::Mat4 m = at(x, y, 0);
        world::Hud3D_SetCopy(kHud, key, m_enemy, &m, m_enemyColour);
    }
    hideCopies("RadarEnemy", foes, m_foeShown, m_enemy), m_foeShown = foes;
}

}  // namespace cane::sly4
