// The objective compass (the radar component's compass): see compass.h.
#include "compass.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "../../ape-common/director.h"
#include "../../ape-common/world/hud3d.h"
#include "level.h"

namespace cane::sly4 {

namespace {

constexpr float kPi = 3.14159265358979f;

// SLY4_COMPASS_TRACE=1: the compass's events on stderr
template <typename... A> void ctrace(const char* fmt, A... a) {
    static const bool on = std::getenv("SLY4_COMPASS_TRACE") != nullptr;
    if (!on) return;
    std::fprintf(stderr, "compass: ");
    std::fprintf(stderr, fmt, a...);
    std::fprintf(stderr, "\n");
}

world::Vec3 sub(const world::Vec3& a, const world::Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
world::Vec3 cross(const world::Vec3& a, const world::Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float dot(const world::Vec3& a, const world::Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// the player definition's Radar component: <components><component Name="CompRadar_Sly"/> -> <Radar Name=...>
ape::XmbNode radarOf(LevelSession& level, const world::Entity& player) {
    if (!player.def || !player.def->node) return {};
    static const uint32_t kComponents = ape::HashName("components"), kComponent = ape::HashName("component"),
                          kRadar = ape::HashName("Radar"), kName = ape::HashName("Name");
    std::function<ape::XmbNode(ape::XmbNode, uint32_t)> find = [&](ape::XmbNode n, uint32_t name) -> ape::XmbNode {
        for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
            if (c.NameHash() == kRadar && c.GetString(kName) && ape::HashName(c.GetString(kName)) == name) return c;
            if (auto r = find(c, name)) return r;
        }
        return {};
    };
    for (auto list = player.def->node.FirstChild(); list; list = list.NextSibling()) {
        if (list.NameHash() != kComponents) continue;
        for (auto c = list.FirstChild(); c; c = c.NextSibling()) {
            const char* name = c.NameHash() == kComponent ? c.GetString(kName) : nullptr;
            if (!name) continue;
            for (const ape::XmblDocument* doc : level.EntityDocs())
                for (auto root = doc->Root(0); root; root = root.NextSibling())
                    if (ape::XmbNode r = find(root, ape::HashName(name))) return r;
        }
    }
    return {};
}

}  // namespace

void Compass::Setup(LevelSession& level, const world::Entity& player, const std::string& colourDef, float activeDuration,
                    float refreshDuration, float maxRotSpeed, const world::Vec3& markerOffset) {
    Clear();
    const ape::XmbNode radar = radarOf(level, player);
    if (!radar) return;
    m_level = &level;
    m_activeDuration = activeDuration, m_refreshDuration = refreshDuration, m_maxRot = maxRotSpeed;
    const char* onActivate = radar.GetString(0x5d6f9f1du);
    const char* init = radar.GetString(ape::HashName("InitScript"));
    const char* anchor = radar.GetString(0x7c4ebdf7u);
    m_onActivate = onActivate ? onActivate : "";
    static const uint32_t kPiece = ape::HashName("CompassPiece");
    for (ape::XmbNode p = radar.FirstChild(kPiece); p; p = p.NextSibling(kPiece)) {
        const char* d = p.GetString(ape::HashName("Def"));
        const char* i = p.GetString(ape::HashName("Indicator"));
        m_pieceDefs.emplace_back(d ? d : "", i ? i : "");
    }
    // FUN_00299a60: <MarkerType location=.. entity=.. binoPhoto=.. .../> (the keys at 0xf64bf0), the level's Marker
    // definitions for them
    if (const ape::XmbNode mt = radar.FirstChild(ape::HashName("MarkerType")))
        for (const char* key : {"location", "entity", "binoPhoto", "binoRecord", "hacking", "vehicle", "blueprint", "follow", "switch"})
            if (const char* v = mt.GetString(key); v && *v) m_markerTypes[key] = v;
    m_markers.Load(level, markerOffset);
    // (FUN_0029d58c: a waypoint without its own colour takes the character's, FUN_004883e0)
    if (!level.CharacterColour(colourDef, m_colour)) m_colour[0] = m_colour[1] = m_colour[2] = m_colour[3] = 255;
    world::World& w = level.World();
    if (anchor && *anchor)
        if (world::Entity* a = w.SpawnGeom(anchor, world::Translate(m_anchorPos), "Player_Compass")) m_anchor = a->id;
    // (the InitScript with Player_Compass: hidden until the first activation)
    if (init && *init && m_anchor >= 0) {
        const std::map<uint32_t, int> bind{{ape::HashName("Player_Compass"), m_anchor}};
        if (ape::Director* d = level.Directors().Start(init, {}, nullptr, &bind)) d->oneShot = true;
    }
    ctrace("%s anchor %s, %zu pieces, colour %02x%02x%02x", radar.GetString(ape::HashName("Name")),
               anchor ? anchor : "-", m_pieceDefs.size(), m_colour[0], m_colour[1], m_colour[2]);
}

void Compass::Reset() {
    m_markers.DropLabels();   // (the GUI outlives the level; the entities go with it)
    *this = Compass{};
}

void Compass::Clear() {
    if (m_level) {
        world::World& w = m_level->World();
        for (Waypoint& wp : m_waypoints) removePieces(wp);
        m_markers.Clear();
        if (m_anchor >= 0) w.Remove(m_anchor);
        if (ape::Director* d = director()) d->ended = true;
    }
    m_waypoints.clear();
    m_pieceDefs.clear();
    m_markerTypes.clear();
    m_anchor = -1;
    m_director = nullptr;
    m_level = nullptr;
    m_active = m_showRequest = m_hiding = false;
    m_timer = 0;
    m_scale = {1, 1, 1};
    m_lastState.clear();
}

ape::Director* Compass::director() const {
    if (!m_director || !m_level) return nullptr;
    for (ape::Director* d : m_level->Directors().All())
        if (d == m_director) return d->ended ? nullptr : d;
    return nullptr;
}

void Compass::removePieces(Waypoint& wp) {
    world::World& w = m_level->World();
    for (Piece& p : wp.pieces) {
        if (p.def >= 0) w.Remove(p.def);
        if (p.indicator >= 0) w.Remove(p.indicator);
    }
    wp.pieces.clear();
    wp.last = -1;
}

// FUN_0029d58c: a piece set for the waypoint, hidden, in its colour
void Compass::addPieces(Waypoint& wp) {
    world::World& w = m_level->World();
    for (const auto& [def, ind] : m_pieceDefs) {
        Piece p;
        for (int k = 0; k < 2; ++k) {
            const std::string& g = k ? ind : def;
            if (g.empty()) continue;
            if (world::Entity* e = w.SpawnGeom(g, world::Translate(m_anchorPos))) {
                e->tinted = true;
                for (int c = 0; c < 3; ++c) e->tint[c] = float(wp.colour[c]) / 255.0f;
                w.SetVisible(*e, false, true);
                (k ? p.indicator : p.def) = e->id;
            }
        }
        wp.pieces.push_back(p);
    }
}

// FUN_0029a420(1): onRefresh while onActive, else the OnActivate director (re)started
void Compass::show() {
    m_active = true, m_showRequest = false, m_hiding = false;
    ape::Director* d = director();
    if (d && d->state == "onActive") {
        d->ChangeState("onRefresh");
        return;
    }
    if (d) d->ended = true;
    m_director = nullptr;
    if (m_onActivate.empty() || m_anchor < 0) return;
    const std::map<uint32_t, int> bind{{ape::HashName("Player_Compass"), m_anchor}};
    m_director = m_level->Directors().Start(m_onActivate, {}, nullptr, &bind);
    m_lastState.clear();
}

// FUN_0029a420(0): onDeactive
void Compass::hide() {
    if (ape::Director* d = director()) d->ChangeState("onDeactive");
    m_showRequest = false, m_hiding = true;
}

void Compass::Update(float dt, bool playerActive, bool l3, const std::vector<Target>& targets, const world::Vec3& playerPos) {
    if (!m_level || m_anchor < 0) return;
    world::World& w = m_level->World();
    // (the player entity's +0xb8 bit 0 off -- a cinematic --: FUN_0029ecd4 and FUN_0029a978 skip the waypoints, L3 and
    // the requests; the countdown runs on)
    if (playerActive) {
    // (FUN_0029e684 / FUN_0029dfc0: the waypoints follow the goal's; a new one shows the compass when it is enabled and
    // not shown, FUN_0029d8b0)
    std::erase_if(m_waypoints, [&](Waypoint& wp) {
        const bool gone = std::none_of(targets.begin(), targets.end(), [&](const Target& t) { return t.name == wp.name; });
        if (gone) removePieces(wp), m_markers.Remove(wp.marker);
        return gone;
    });
    for (const Target& t : targets) {
        auto it = std::find_if(m_waypoints.begin(), m_waypoints.end(), [&](const Waypoint& wp) { return wp.name == t.name; });
        if (it != m_waypoints.end()) {
            it->pos = t.pos;
            m_markers.Move(it->marker, t.markerPos);
            m_markers.SetHidden(it->marker, t.hideMarker);
            // (FUN_0029dfc0 on a known waypoint: the pieces added when the record wants them, removed when not)
            if (t.pieces != it->wantPieces) {
                it->wantPieces = t.pieces;
                if (t.pieces) addPieces(*it);
                else removePieces(*it);
            }
            continue;
        }
        Waypoint wp;
        wp.name = t.name, wp.pos = t.pos, wp.wantPieces = t.pieces;
        for (int c = 0; c < 4; ++c) wp.colour[c] = t.ownColour ? t.colour[c] : m_colour[c];
        // (FUN_0029d8b0: the marker when the component's +0x920 bit 2 is on; FUN_00760108 spawns the definition)
        if (!t.markerDef.empty()) wp.marker = m_markers.Spawn(t.markerDef, t.markerPos);
        else if (const auto mt = m_markerTypes.find(t.markerKind); mt != m_markerTypes.end())
            wp.marker = m_markers.Spawn(mt->second, t.markerPos);
        m_markers.SetHidden(wp.marker, t.hideMarker);
        if (!t.label.empty()) m_markers.SetLabel(wp.marker, t.labelGui, t.label);
        if (wp.wantPieces) addPieces(wp);
        m_waypoints.push_back(std::move(wp));
        ctrace("waypoint %s (%.1f %.1f %.1f) marker %s %d", t.name.c_str(), t.pos[0], t.pos[1], t.pos[2],
               t.markerKind.c_str(), wp.marker);
        if (!m_active && m_enabled) m_showRequest = true, m_hiding = false;
    }
    }

    // (FUN_0029ef74: the anchor at the player's position)
    m_anchorPos = playerPos;
    world::Entity* anchor = w.Get(m_anchor);
    if (anchor) {
        world::Mat4 m = world::Translate(m_anchorPos);
        for (int c = 0; c < 3; ++c) m.at(c, c) = m_scale[size_t(c)];
        w.SetTransform(*anchor, m);
    }

    // the markers' frame (FUN_0020b060 / FUN_0020ad00)
    const world::Mat4& cam = w.Camera().world;
    m_markers.Update(dt, {cam.at(0, 3), cam.at(1, 3), cam.at(2, 3)});
    m_markers.PlaceLabels(cam, w.Camera().fov, world::Hud3D_Aspect(), m_labelsShown && playerActive);

    // (FUN_0029a978) L3, the requests, the director's end
    ape::Director* d = director();
    if (!playerActive) {
    } else if (m_active) {
        if (l3 && !m_hiding) hide();
        else if (!d) m_active = false;
        else if (d->state == "onDeactive" && d->Finished()) m_active = false;
        if (!m_active) {
            if (d) d->ended = true;
            m_director = nullptr;
        }
    } else if (l3 || m_showRequest) {
        ctrace("shown (%s)", l3 ? "L3" : "new waypoint");
        show();
    }
    // the director's state: onActive / onRefresh start the countdown to onDeactive
    d = director();
    const std::string state = d ? d->state : std::string();
    if (state != m_lastState) {
        if (state == "onActive") m_timer = m_activeDuration;
        if (state == "onRefresh") m_timer = m_refreshDuration;
        m_lastState = state;
    }
    if (m_timer > 0 && d) {
        m_timer -= dt;
        if (m_timer <= 0) m_timer = 0, hide();
    }

    // (FUN_0029d2a8) each waypoint's piece; the nearest one's shown
    const bool anchorShown = anchor && anchor->visible && anchor->alpha > 0;
    const float alpha = anchor ? anchor->alpha : 0.0f;
    int nearest = -1;
    float best = 3.4e38f;
    for (size_t i = 0; i < m_waypoints.size(); ++i) {
        if (m_waypoints[i].pieces.empty()) continue;
        const world::Vec3 v = sub(m_waypoints[i].pos, m_anchorPos);
        const float d2 = dot(v, v);
        if (d2 < best) best = d2, nearest = int(i);
    }
    for (size_t i = 0; i < m_waypoints.size(); ++i)
        orient(m_waypoints[i], dt, anchorShown && (int(i) == nearest || m_waypoints.size() < 2), alpha);
}

// FUN_0029c240: the piece for the target's elevation, at the anchor, turned toward the target at most MaxCompassArrowRotSpeed
void Compass::orient(Waypoint& wp, float dt, bool shown, float alpha) {
    world::World& w = m_level->World();
    const int n = int(wp.pieces.size());
    auto hideAll = [&]() {
        for (Piece& p : wp.pieces)
            for (int id : {p.def, p.indicator})
                if (world::Entity* e = w.Get(id)) w.SetVisible(*e, false, true);
    };
    if (!shown || n == 0) {
        hideAll();
        return;
    }
    const world::Vec3 to = sub(wp.pos, m_anchorPos);
    world::Vec3 flat{to[0], 0, to[2]};
    const float flatLen = std::sqrt(dot(flat, flat));
    if (flatLen > 1e-5f) flat = {flat[0] / flatLen, 0, flat[2] / flatLen};
    else flat = wp.forward;
    const float len = std::sqrt(dot(to, to));
    const world::Vec3 dir = len > 1e-5f ? world::Vec3{to[0] / len, to[1] / len, to[2] / len} : flat;
    // (the elevation: 0 = level, 90 = straight up / down; the pieces cover it in 90 / (n - 1) degree steps)
    const float elev = std::acos(std::clamp(dot(dir, flat), -1.0f, 1.0f)) * 180.0f / kPi;
    const int index = std::clamp(n > 1 ? int(elev / (90.0f / float(n - 1))) : 0, 0, n - 1);
    // the turn from the last heading, at most the rotation speed this frame
    world::Vec3 fwd = flat;
    if (wp.last >= 0) {
        const float c = std::clamp(dot(wp.forward, flat), -1.0f, 1.0f);
        const float side = cross(wp.forward, flat)[1];
        float ang = std::acos(c) * (side > 1e-5f ? 1.0f : side < -1e-5f ? -1.0f : 0.0f);
        const float maxStep = m_maxRot * kPi / 180.0f * dt;
        if (std::fabs(ang) > maxStep) {
            ang = std::clamp(ang, -maxStep, maxStep);
            // (rotate the last heading about the world up axis)
            const float s = std::sin(ang), co = std::cos(ang);
            fwd = {wp.forward[0] * co + wp.forward[2] * s, 0, -wp.forward[0] * s + wp.forward[2] * co};
        }
    }
    wp.forward = fwd, wp.last = index;
    // the frame: up (or down for a target below), right = forward x up, at the anchor with its scale
    const world::Vec3 up = to[1] < 0 ? world::Vec3{0, -1, 0} : world::Vec3{0, 1, 0};
    const world::Vec3 right = cross(fwd, up);
    world::Mat4 m = world::Translate(m_anchorPos);
    for (int r = 0; r < 3; ++r) {
        m.at(r, 0) = right[size_t(r)] * m_scale[0];
        m.at(r, 1) = up[size_t(r)] * m_scale[1];
        m.at(r, 2) = fwd[size_t(r)] * m_scale[2];
    }
    for (int i = 0; i < n; ++i) {
        const bool on = i == index;
        for (int id : {wp.pieces[size_t(i)].def, wp.pieces[size_t(i)].indicator}) {
            world::Entity* e = w.Get(id);
            if (!e) continue;
            if (on) w.SetTransform(*e, m), w.SetAlpha(*e, alpha);
            w.SetVisible(*e, on, true);
        }
    }
}

}  // namespace cane::sly4
