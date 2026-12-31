// The entities' light projectors. See searchlight.h.
#include "searchlight.h"

#include "agl/agl.h"
#include "agl/agl_internal.h"
#include "name_hash.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace cane::sly4 {

namespace {
using V3 = std::array<float, 3>;
V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 mul(const V3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V3 norm(const V3& a) {
    const float l = std::sqrt(dot(a, a));
    return l > 1e-6f ? mul(a, 1 / l) : V3{0, -1, 0};
}
const char* str(const ape::XmbNode& n, const char* name) {
    const char* v = n.GetString(name);
    return v ? v : "";
}
}  // namespace

void Searchlights::Load(const std::vector<const ape::XmblDocument*>& entityDocs) {
    Clear();
    static const uint32_t kProjector = ape::HashName("Projector"), kPool = 0x328b6165u;
    for (const ape::XmblDocument* doc : entityDocs) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        for (ape::XmbNode comps = ents ? ents.FirstChild("components") : ape::XmbNode(); comps; comps = comps.NextSibling("components"))
            for (ape::XmbNode c = comps.FirstChild(kProjector); c; c = c.NextSibling(kProjector)) {
                Def d;
                d.part = str(c, "Part");
                d.texture = str(c, "TextureName");
                const float zero[3]{0, 0, 0};
                c.GetVec3(ape::HashName("OffsetPos"), d.offset, zero);
                c.GetVec3(ape::HashName("OffsetAngles"), d.angles, zero);
                c.GetBool(ape::HashName("CheckAlert"), &d.checkAlert, false);
                c.GetFloat(ape::HashName("Scale"), &d.scale, 1);
                c.GetColour(ape::HashName("NormColor"), d.norm, d.norm);
                c.GetColour(ape::HashName("AlertColor"), d.alertColour, d.alertColour);
                // the camera fade (FUN_00288e7c: CullDist / CullRange, defaults 70 / 30; FUN_005ac8c0)
                c.GetFloat(ape::HashName("CullDist"), &d.cullDist, d.cullDist);
                c.GetFloat(ape::HashName("CullRange"), &d.cullRange, d.cullRange);
                if (const ape::XmbNode p = c.FirstChild("PerspectiveParams")) {
                    p.GetFloat(ape::HashName("fov"), &d.fov, d.fov);
                    p.GetFloat(ape::HashName("nearz"), &d.nearZ, d.nearZ);
                    p.GetFloat(ape::HashName("farz"), &d.farZ, d.farZ);
                    p.GetFloat(ape::HashName("AspectRatio"), &d.aspect, d.aspect);
                    p.GetFloat(ape::HashName("NearFadeRange"), &d.nearFadeRange, 0);
                    p.GetFloat(ape::HashName("FarFadeRange"), &d.farFadeRange, 0);
                }
                if (const ape::XmbNode p = c.FirstChild(0xf5a8c1b6u)) {
                    // the orthographic parameters (CompProjector_BoarGuard / BaboonGuard / MechWolf: farz 7,
                    // nearz 0.1, width / height 10)
                    d.ortho = true;
                    p.GetFloat(ape::HashName("nearz"), &d.nearZ, d.nearZ);
                    p.GetFloat(ape::HashName("farz"), &d.farZ, d.farZ);
                    p.GetFloat(ape::HashName("width"), &d.width, 0);
                    p.GetFloat(ape::HashName("height"), &d.height, d.width);
                    // (the guards' lamps: NearFadeRange 3, FarFadeRange 1.5 -> the fading ProjTxr_Deferred)
                    p.GetFloat(ape::HashName("NearFadeRange"), &d.nearFadeRange, 0);
                    p.GetFloat(ape::HashName("FarFadeRange"), &d.farFadeRange, 0);
                }
                // the flicker (FUN_00288e7c: FlickerEnable, the low 0xce0ba767, the high 0xcd9f7715, FlickerPeriod)
                c.GetBool(ape::HashName("FlickerEnable"), &d.flicker, false);
                c.GetFloat(0xce0ba767u, &d.flickerLow, d.flickerLow);
                c.GetFloat(0xcd9f7715u, &d.flickerHigh, d.flickerHigh);
                c.GetFloat(ape::HashName("FlickerPeriod"), &d.flickerPeriod, d.flickerPeriod);
                if (const ape::XmbNode p = c.FirstChild(0x671ed2bau)) {
                    // FUN_00288c3c: the kind 0 pool (the BoarGuard's: Part Light, OffsetPos 0 -0.6 0, TargetPart
                    // Projection, fadeDist 3, fadeRange 2.5, RingDiv 16, radius 5, NormColor #ffd40010)
                    d.pool = true;
                    d.poolKind = 0;
                    d.poolPart = str(p, "TargetPart");
                    d.lightPart = str(p, "Part");
                    p.GetVec3(ape::HashName("OffsetPos"), d.lightOffset, zero);
                    p.GetFloat(ape::HashName("radius"), &d.radius, 0);
                    p.GetFloat(ape::HashName("fadeDist"), &d.fadeDist, d.fadeDist);
                    p.GetFloat(ape::HashName("fadeRange"), &d.fadeRange, d.fadeRange);
                    int32_t ring = 32;
                    p.GetInt(ape::HashName("RingDiv"), &ring, 32);
                    d.ringDiv = std::clamp(int(ring), 3, 32);
                    p.GetColour(ape::HashName("NormColor"), d.poolNorm, d.poolNorm);
                    p.GetColour(ape::HashName("AlertColor"), d.poolAlert, d.poolAlert);
                } else if (const ape::XmbNode p = c.FirstChild(kPool)) {
                    d.pool = true;
                    d.poolPart = str(p, "TargetPart");
                    p.GetFloat(ape::HashName("scale"), &d.poolScale, 1);
                    p.GetFloat(ape::HashName("fadeDist"), &d.fadeDist, d.fadeDist);
                    p.GetFloat(ape::HashName("fadeRange"), &d.fadeRange, d.fadeRange);
                    int32_t ring = 32;
                    p.GetInt(ape::HashName("RingDiv"), &ring, 32);
                    d.ringDiv = std::clamp(int(ring), 12, 32);
                    p.GetColour(ape::HashName("NormColor"), d.poolNorm, d.poolNorm);
                    p.GetColour(ape::HashName("AlertColor"), d.poolAlert, d.poolAlert);
                }
                m_defs[ape::HashName(str(c, "Name"))] = d;
            }
    }
}

void Searchlights::Clear() {
    m_defs.clear();
    m_byEntityDef.clear();
    m_lights.clear();
    m_enable.clear();
    m_shape.clear();
    m_alert.clear();
}

void Searchlights::Enable(int entity, bool on) {
    if (const auto it = m_lights.find(entity); it != m_lights.end()) it->second.enabled = on;
    else m_enable[entity] = on;
}

// FUN_0028aae0: the flicker moves toward its target at its rate; every FlickerPeriod a new target, low + (high - low) x
// the game's generator, and the rate that reaches it in one period
void Searchlights::Tick(float dt) {
    for (auto& [id, l] : m_lights) {
        if (!l.def || !l.def->flicker || !l.enabled || !l.placed) continue;
        const Def& d = *l.def;
        if (std::fabs(l.flicker - l.flickerTarget) >= 1e-5f) {
            l.flicker += l.flickerRate * dt;
            if (l.flickerRate * (l.flickerTarget - l.flicker) < 0) l.flicker = l.flickerTarget;
        }
        l.flickerTime += dt;
        if (d.flickerPeriod < l.flickerTime) {
            l.flickerTime = 0;
            const float u = m_host.unit ? m_host.unit() : 0.5f;
            l.flickerTarget = (d.flickerHigh - d.flickerLow) * u + d.flickerLow;
            l.flickerRate = d.flickerPeriod > 0 ? (l.flickerTarget - l.flicker) / d.flickerPeriod : 0;
        }
    }
}

void Searchlights::Reset() {
    for (auto& [id, l] : m_lights) l.alerted = false;
}

const Searchlights::Def* Searchlights::defFor(const world::Entity& e) {
    if (!e.def) return nullptr;
    const uint32_t h = ape::HashName(e.def->name);
    if (const auto it = m_byEntityDef.find(h); it != m_byEntityDef.end()) return it->second;
    const Def* found = nullptr;
    if (e.def->node)
        for (ape::XmbNode cs = e.def->node.FirstChild("components"); cs && !found; cs = cs.NextSibling("components"))
            for (ape::XmbNode c = cs.FirstChild("component"); c && !found; c = c.NextSibling("component"))
                if (const auto it = m_defs.find(ape::HashName(str(c, "Name"))); it != m_defs.end()) found = &it->second;
    m_byEntityDef[h] = found;
    return found;
}

void Searchlights::Update(world::World& w, const float feet[3], float radius, float height, bool test) {
    agl::Level* L = w.Render();
    if (!L || m_defs.empty()) return;
    // (the entities come and go: a light per entity that has a projector, dropped with it)
    for (auto it = m_lights.begin(); it != m_lights.end();) it = w.Get(it->first) ? std::next(it) : m_lights.erase(it);
    for (const auto& ep : w.Entities()) {
        const world::Entity& e = *ep;
        const Def* d = defFor(e);
        if (!d) continue;
        const bool fresh = !m_lights.count(e.id);
        Light& l = m_lights[e.id];
        l.entity = e.id, l.def = d;
        if (fresh) {
            if (const auto it = m_enable.find(e.id); it != m_enable.end()) l.enabled = it->second, m_enable.erase(it);
            if (const auto it = m_shape.find(e.id); it != m_shape.end()) l.fov = it->second.fov, l.length = it->second.length;
            if (const auto it = m_alert.find(e.id); it != m_alert.end()) l.alerted = it->second, m_alert.erase(it);
        }
        // the part's world transform (the prefab's node, animated with the entity)
        const uint32_t ph = ape::HashName(d->part), poolH = ape::HashName(d->poolPart), lightH = ape::HashName(d->lightPart);
        const agl::Mat4* part = nullptr;
        l.hasPool = l.hasLight = false;
        auto lightFrom = [&](const agl::Mat4& m) {
            // (the kind 0 pool's start: its Part's place + OffsetPos in the part's frame)
            const float* o = d->lightOffset;
            l.lightAt = {m.at(0, 3) + m.at(0, 0) * o[0] + m.at(0, 1) * o[1] + m.at(0, 2) * o[2],
                         m.at(1, 3) + m.at(1, 0) * o[0] + m.at(1, 1) * o[1] + m.at(1, 2) * o[2],
                         m.at(2, 3) + m.at(2, 0) * o[0] + m.at(2, 1) * o[1] + m.at(2, 2) * o[2]};
            l.hasLight = true;
        };
        for (const world::Part& p : e.parts) {
            if (p.instance < 0 || p.emitter >= 0 || p.light >= 0) continue;
            const agl::InstanceState& in = L->instances[size_t(p.instance)];
            if (in.nameHash == ph) part = &in.world;
            if (d->pool && in.nameHash == poolH) l.pool = {in.world.at(0, 3), in.world.at(1, 3), in.world.at(2, 3)}, l.hasPool = true;
            if (d->pool && d->poolKind == 0 && in.nameHash == lightH) lightFrom(in.world);
        }
        // (a Part that is a skeleton's bone, FUN_000d9104's node lookup: the guards' Projection / Light bones)
        if (e.skeleton && (!part || (d->pool && !l.hasPool) || (d->pool && d->poolKind == 0 && !l.hasLight))) {
            l.boneWorld.clear();
            l.boneWorld.reserve(1);
            for (size_t b = 0; b < e.skeleton->bones.size() && b < e.model.size(); ++b) {
                const uint32_t bh = ape::HashName(world::UnqualifiedBoneName(e.skeleton->bones[b]));
                if (bh != ph && bh != poolH && bh != lightH) continue;
                const agl::Mat4 m = e.world * e.model[b];
                if (bh == ph && !part) l.boneWorld.push_back(m), part = &l.boneWorld.back();
                if (bh == poolH && d->pool && !l.hasPool) l.pool = {m.at(0, 3), m.at(1, 3), m.at(2, 3)}, l.hasPool = true;
                if (bh == lightH && d->pool && d->poolKind == 0 && !l.hasLight) lightFrom(m);
            }
        }
        // (FUN_0028ac68: nothing for a projector switched off, its light record's bit 0 cleared)
        l.placed = part && e.visible && l.enabled;
        if (static const bool dbg = std::getenv("SLY4_LIGHT_DEBUG") != nullptr; dbg && !l.placed && m_host.trace && fresh)
        {
            std::string hs;
            for (const world::Part& p : e.parts) {
                char b[48];
                std::snprintf(b, sizeof b, " %d/%d/%d:%08x", p.instance, p.emitter, p.light, p.instance >= 0 ? L->instances[size_t(p.instance)].nameHash : 0u);
                hs += b;
            }
            char b[32];
            std::snprintf(b, sizeof b, " want %08x", ph);
            m_host.trace("light " + e.name + " not placed: part " + d->part + (part ? " found" : " missing") + (e.visible ? "" : ", hidden") +
                         (l.enabled ? "" : ", off") + b + hs);
        }
        if (!l.placed) continue;
        const agl::Mat4& m = *part;
        l.apex = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        l.apex = add(l.apex, {m.at(0, 0) * d->offset[0] + m.at(0, 1) * d->offset[1] + m.at(0, 2) * d->offset[2],
                              m.at(1, 0) * d->offset[0] + m.at(1, 1) * d->offset[1] + m.at(1, 2) * d->offset[2],
                              m.at(2, 0) * d->offset[0] + m.at(2, 1) * d->offset[1] + m.at(2, 2) * d->offset[2]});
        // the projector looks down its part's +z, towards the pool (FUN_00289ec0: the view matrix's third row, negated;
        // RPCS3 heli1: axis 0.115 -0.933 -0.342 at apex 78.64 28.49 6.38, as here within 0.05 m), turned by its
        // OffsetAngles (degrees about the part's x, y, z: the guards' lamps 90 about x, straight down)
        {
            const float ax = d->angles[0] * 3.14159265f / 180.0f, ay = d->angles[1] * 3.14159265f / 180.0f, az = d->angles[2] * 3.14159265f / 180.0f;
            // z = (0, 0, 1) through Rz, Ry, Rx (local)
            float v[3]{0, 0, 1};
            float t[3]{v[0] * std::cos(az) - v[1] * std::sin(az), v[0] * std::sin(az) + v[1] * std::cos(az), v[2]};
            float u[3]{t[0] * std::cos(ay) + t[2] * std::sin(ay), t[1], -t[0] * std::sin(ay) + t[2] * std::cos(ay)};
            v[0] = u[0], v[1] = u[1] * std::cos(ax) - u[2] * std::sin(ax), v[2] = u[1] * std::sin(ax) + u[2] * std::cos(ax);
            l.axis = norm({m.at(0, 0) * v[0] + m.at(0, 1) * v[1] + m.at(0, 2) * v[2], m.at(1, 0) * v[0] + m.at(1, 1) * v[1] + m.at(1, 2) * v[2],
                           m.at(2, 0) * v[0] + m.at(2, 1) * v[1] + m.at(2, 2) * v[2]});
        }
        static const bool debug = std::getenv("SLY4_LIGHT_DEBUG") != nullptr;
        if (debug && m_host.trace) {
            char b[240];
            std::snprintf(b, sizeof b, "light %s apex %.2f %.2f %.2f axis %.2f %.2f %.2f pool %.2f %.2f %.2f scale %.2f %.2f %.2f", e.name.c_str(), l.apex[0], l.apex[1],
                          l.apex[2], l.axis[0], l.axis[1], l.axis[2], l.pool[0], l.pool[1], l.pool[2],
                          std::hypot(m.at(0, 0), m.at(1, 0), m.at(2, 0)), std::hypot(m.at(0, 1), m.at(1, 1), m.at(2, 1)), std::hypot(m.at(0, 2), m.at(1, 2), m.at(2, 2)));
            m_host.trace(b);
        }
        if (!test || l.alerted || !d->checkAlert) continue;
        const Cone c = cone(l);
        // FUN_0028a300: the capsule's top sphere, then its bottom one
        const V3 top{feet[0], feet[1] + height - radius, feet[2]}, bottom{feet[0], feet[1] + radius, feet[2]};
        if (inside(l, c, top, radius) || inside(l, c, bottom, radius)) {
            l.alerted = true;
            if (m_host.trace) {
                char b[200];
                std::snprintf(b, sizeof b, "searchlight %s spotted the player (light at %.2f %.2f %.2f)", e.name.c_str(), l.apex[0], l.apex[1], l.apex[2]);
                m_host.trace(b);
            }
            if (m_host.alert) m_host.alert(e.name, e.def ? e.def->name : std::string());
        }
    }
}

// FUN_00289ec0: the half angle from the perspective's near-plane half width (fov, aspect 1), the scale on it; the far
// plane: with a light pool at the pool part plus fadeRange (RPCS3 heli1: the projector record's far = |pool - gun| +
// 1.49 over the whole museum sweep, 26.0 .. 28.7 m; PerspectiveParams farz is not used then), a SentryLight's
// nearz + SentryLightLength (FUN_0028a590), else farz
Searchlights::Cone Searchlights::cone(const Light& l) const {
    const Def& d = *l.def;
    const float fov = l.fov > 0 ? l.fov : d.fov;
    const float halfW = std::tan(fov * 0.5f * 3.14159265f / 180.0f) * d.nearZ * (d.scale > 0 ? d.scale : 1);
    const float inv = 1.0f / std::sqrt(halfW * halfW + d.nearZ * d.nearZ);
    const float far = l.hasPool && d.pool ? std::sqrt(dot(sub(l.pool, l.apex), sub(l.pool, l.apex))) + d.fadeRange
                      : l.length > 0      ? d.nearZ + l.length
                                          : d.farZ;
    return {halfW * inv, d.nearZ * inv, far};
}

// FUN_0028a0e8: a sphere against the cone (apex moved back by r / sin), then the far plane at farz + r
bool Searchlights::inside(const Light& l, const Cone& c, const V3& centre, float r) {
    const float cos2 = c.cosA * c.cosA, sin2 = c.sinA * c.sinA, invSin = 1.0f / c.sinA;
    const V3 back = sub(centre, sub(l.apex, mul(l.axis, r * invSin)));
    const float along = dot(back, l.axis);
    if (along <= 0 || dot(back, back) * cos2 > along * along) return false;
    const V3 rel = sub(centre, l.apex);
    const float d2 = dot(rel, rel), a = -dot(rel, l.axis);
    bool in = true;
    if (a > 0 && d2 * sin2 <= a * a) in = d2 <= r * r;   // (behind the apex: only within r of it)
    if (in && dot(rel, l.axis) > c.far + r) in = false;
    return in;
}

bool Searchlights::Sees(int entity, const float feet[3], float radius, float height) const {
    const auto it = m_lights.find(entity);
    if (it == m_lights.end() || !it->second.placed || !it->second.def) return false;
    const Light& l = it->second;
    const Cone c = cone(l);
    const V3 top{feet[0], feet[1] + height - radius, feet[2]}, bottom{feet[0], feet[1] + radius, feet[2]};
    return inside(l, c, top, radius) || inside(l, c, bottom, radius);
}

void Searchlights::SetShape(int entity, float fovDeg, float length) {
    m_shape[entity] = {fovDeg, length};
    if (const auto it = m_lights.find(entity); it != m_lights.end()) it->second.fov = fovDeg, it->second.length = length;
}

void Searchlights::SetAlert(int entity, bool on) {
    if (const auto it = m_lights.find(entity); it != m_lights.end()) it->second.alerted = on;
    else m_alert[entity] = on;
}

void Searchlights::Draw(world::World& w) {
    agl::Level* L = w.Render();
    if (!L) return;
    for (const auto& [id, l] : m_lights) {
        if (!l.placed || !l.def) continue;
        const Def& d = *l.def;
        const float fov = l.fov > 0 ? l.fov : d.fov;
        const float tanA = std::tan(fov * 0.5f * 3.14159265f / 180.0f) * (d.scale > 0 ? d.scale : 1);
        // the beam's end: its pool part (animated onto the ground by the helicopters' clips), else farz
        const float poolDist = l.hasPool ? std::sqrt(dot(sub(l.pool, l.apex), sub(l.pool, l.apex))) : d.farZ;
        V3 side = cross(l.axis, std::fabs(l.axis[1]) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0});
        side = norm(side);
        const V3 up = norm(cross(side, l.axis));
        // FUN_0028bf58 draws the near-plane ring and two rings at the fade
        // boundaries. FUN_0028ac68 scales the fade distances with the pool.
        // PrimNoTxr (FUN_0050f170) blends with SRC_ALPHA / ONE_MINUS_SRC_ALPHA.
        // (a SentryLight's SentryLightLength: FUN_0028a590 scales the fade distances by length / (farz - nearz) the same
        // way)
        const float authoredLength = d.farZ - d.nearZ;
        const float beamLength = l.hasPool ? poolDist : l.length > 0 ? l.length : authoredLength;
        // (FUN_0028d7b0: the light's intensity x the flicker's, +0x210; the colours' alpha x the flicker, FUN_0028ac68)
        const float flick = d.flicker ? l.flicker : 1.0f;
        if (d.pool && d.poolKind == 0) {
            // FUN_0028bf58 for the kind 0 pool: rings from the Part's point toward TargetPart, evenly out to fadeDist
            // then one at fadeDist + fadeRange (both capped at its end), the radius 0.5 at the start widening to
            // `radius` at the end, alpha NormColor x the flicker x (1 - the fade)^2
            if (!l.hasLight || !l.hasPool) continue;
            const V3 dir = sub(l.pool, l.lightAt);
            const float len = std::sqrt(dot(dir, dir));
            if (len < 1e-3f) continue;
            const V3 ax = mul(dir, 1.0f / len);
            V3 sd = norm(cross(ax, std::fabs(ax[1]) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0}));
            const V3 upv = norm(cross(sd, ax));
            const uint8_t* colour = l.alerted ? d.poolAlert : d.poolNorm;
            const float fd = d.fadeDist / len, fr = d.fadeRange / len;
            // (the record's rings up to fadeDist only subdivide a linear radius at a constant alpha: the start, fadeDist
            // and the fade's end give the same picture)
            constexpr int kRings = 2;
            const float ts[kRings + 1]{0.0f, std::min(1.0f, fd), std::min(1.0f, fd + fr)};
            auto vert = [&](int k, float t) {
                const float angle = 6.2831853f * float(k) / float(d.ringDiv);
                const float rad = (1.0f - t) * 0.5f + d.radius * t;
                const float f = fr > 0 ? std::clamp((t - fd) / fr, 0.0f, 1.0f) : (t > fd ? 1.0f : 0.0f);
                const V3 p = add(add(l.lightAt, mul(ax, t * len)), add(mul(sd, std::cos(angle) * rad), mul(upv, std::sin(angle) * rad)));
                const uint8_t a = uint8_t(std::clamp(float(colour[3]) * flick * (1.0f - f) * (1.0f - f), 0.0f, 255.0f));
                return agl::HudVertex{p[0], p[1], p[2], 0, 0, colour[0], colour[1], colour[2], a};
            };
            std::vector<agl::HudVertex> v;
            v.reserve(size_t(d.ringDiv) * kRings * 6);
            for (int r = 0; r < kRings; ++r)
                for (int k = 0; k < d.ringDiv; ++k) {
                    const int next = (k + 1) % d.ringDiv;
                    const auto a0 = vert(k, ts[r]), a1 = vert(next, ts[r]), b0 = vert(k, ts[r + 1]), b1 = vert(next, ts[r + 1]);
                    v.insert(v.end(), {a0, b0, a1, a1, b0, b1});
                }
            agl::WorldTriangles(*L, {}, v.data(), int(v.size()), false);
        } else if (d.pool && beamLength > 0 && authoredLength > 0) {
            const uint8_t* colour = l.alerted ? d.poolAlert : d.poolNorm;
            const float distanceScale = beamLength / authoredLength;
            const float fadeDistance = d.fadeDist * distanceScale;
            const float fadeRange = d.fadeRange * distanceScale;
            const float inner = std::clamp(fadeDistance, 0.0f, beamLength);
            const float outer = std::clamp(fadeDistance + fadeRange, inner, beamLength);
            const float opacity = fadeRange > 0 ? 1.0f - std::clamp((outer - fadeDistance) / fadeRange, 0.0f, 1.0f) : 0.0f;
            const uint8_t outerAlpha = uint8_t(colour[3] * opacity * opacity);
            const float aspect = d.aspect > 0 ? d.aspect : 1.0f;
            auto ring = [&](int k, float distance, uint8_t alpha) {
                const float angle = 6.2831853f * float(k) / float(d.ringDiv);
                const V3 radial = add(mul(side, std::cos(angle) / aspect), mul(up, std::sin(angle)));
                const V3 direction = add(l.axis, mul(radial, tanA * d.poolScale));
                const V3 p = add(l.apex, mul(direction, d.nearZ + distance));
                return agl::HudVertex{p[0], p[1], p[2], 0, 0, colour[0], colour[1], colour[2], alpha};
            };
            std::vector<agl::HudVertex> v;
            v.reserve(size_t(d.ringDiv) * 12);
            for (int k = 0; k < d.ringDiv; ++k) {
                const int next = (k + 1) % d.ringDiv;
                const auto nearLeft = ring(k, 0, colour[3]), nearRight = ring(next, 0, colour[3]);
                const auto innerLeft = ring(k, inner, colour[3]), innerRight = ring(next, inner, colour[3]);
                const auto outerLeft = ring(k, outer, outerAlpha), outerRight = ring(next, outer, outerAlpha);
                v.insert(v.end(), {nearLeft, innerLeft, nearRight, nearRight, innerLeft, innerRight,
                                   innerLeft, outerLeft, innerRight, innerRight, outerLeft, outerRight});
            }
            agl::WorldTriangles(*L, {}, v.data(), int(v.size()), false);
        }
        // the projected light (FUN_00575560 / FUN_00573680, ProjTxr_Deferred): TextureName projected from the gun down
        // its axis with the perspective's angle onto the scene, x NormColor / AlertColor, out to the far plane (with a
        // pool: the pool part + fadeRange, as measured in RPCS3)
        if (!d.texture.empty()) {
            const uint8_t* c = l.alerted ? d.alertColour : d.norm;
            const float far = l.hasPool ? poolDist + d.fadeRange : l.length > 0 ? d.nearZ + l.length : d.farZ, nearZ = std::max(0.05f, d.nearZ);
            agl::Mat4 view, proj;   // (OpenGL: the light looks down -z)
            const V3 zb = mul(l.axis, -1.0f);
            const V3 xs = side, ys = up;
            for (int k = 0; k < 3; ++k) view.at(0, k) = xs[size_t(k)], view.at(1, k) = ys[size_t(k)], view.at(2, k) = zb[size_t(k)];
            view.at(0, 3) = -dot(xs, l.apex), view.at(1, 3) = -dot(ys, l.apex), view.at(2, 3) = -dot(zb, l.apex);
            proj.m.fill(0);
            const float colour[4]{c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f * flick};
            const bool ortho = d.ortho && d.width > 0;
            const float n = ortho ? std::max(0.0f, d.nearZ) : nearZ, f = ortho ? d.farZ : far;
            if (ortho) {
                proj.at(0, 0) = 2.0f / d.width, proj.at(1, 1) = 2.0f / std::max(1e-3f, d.height);
                proj.at(2, 2) = -2.0f / (f - n), proj.at(2, 3) = -(f + n) / (f - n), proj.at(3, 3) = 1.0f;
            } else {
                proj.at(0, 0) = proj.at(1, 1) = 1.0f / tanA;
                proj.at(2, 2) = -(f + n) / (f - n), proj.at(2, 3) = -2.0f * f * n / (f - n), proj.at(3, 2) = -1.0f;
            }
            agl::ProjectorFade fade;
            // FUN_00573680: with NearFadeRange or FarFadeRange (x Scale, FUN_0028ac68), the points that far down the
            // light's axis through its projection, their [0, 1] depth clamped to 0.001 .. 1 (gps_vParams)
            const float scale = d.scale > 0 ? d.scale : 1;
            const float nearRange = d.nearFadeRange * scale, farRange = d.farFadeRange * scale;
            if (std::fabs(nearRange) >= 1e-5f || std::fabs(farRange) >= 1e-5f) {
                auto depth01 = [&](float distance) {
                    const float z = proj.at(2, 2) * -distance + proj.at(2, 3), w = proj.at(3, 2) * -distance + proj.at(3, 3);
                    return std::clamp((w != 0 ? z / w : 0.0f) * 0.5f + 0.5f, 0.001f, 1.0f);
                };
                fade.depthFade[0] = depth01(nearRange), fade.depthFade[1] = depth01(farRange);
            }
            // FUN_005ac8c0: the camera fade at the frustum's middle, (near + far) / 2 down the axis
            const V3 centre = add(l.apex, mul(l.axis, (n + f) * 0.5f));
            for (int k = 0; k < 3; ++k) fade.centre[k] = centre[size_t(k)];
            fade.cullDist = d.cullDist, fade.cullRange = d.cullRange;
            agl::ProjectLight(*L, d.texture, proj * view, colour, fade);
        }
    }
}

bool Searchlights::Projector(int entity, float at[3], float* width) const {
    const auto it = m_lights.find(entity);
    if (it == m_lights.end() || !it->second.placed || !it->second.def) return false;
    for (int k = 0; k < 3; ++k) at[k] = it->second.apex[size_t(k)];
    const Def& d = *it->second.def;
    // (the record's +0x58: the width x the component's scale, +0xa8)
    const float scale = d.scale > 0 ? d.scale : 1;
    const float fov = it->second.fov > 0 ? it->second.fov : d.fov;
    *width = (d.ortho ? d.width : 2.0f * std::tan(fov * 0.5f * 3.14159265f / 180.0f) * d.farZ) * scale;
    return true;
}

}  // namespace cane::sly4
