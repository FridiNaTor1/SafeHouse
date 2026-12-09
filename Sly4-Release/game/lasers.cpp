// The lasers: see lasers.h.
#include "lasers.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <map>

#include "agl/agl.h"
#include "agl/agl_internal.h"
#include "director.h"
#include "name_hash.h"
#include "xmbl.h"

namespace cane::sly4 {

namespace {

using V3 = std::array<float, 3>;
V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 mul(const V3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float len(const V3& a) { return std::sqrt(dot(a, a)); }
V3 norm(const V3& a) {
    const float l = len(a);
    return l > 1e-6f ? mul(a, 1.0f / l) : V3{0, 0, 0};
}
V3 posOf(const world::Mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

std::string str(const ape::XmbNode& n, const char* name) {
    const char* s = n.GetString(name);
    return s ? s : "";
}
float num(const ape::XmbNode& n, const char* name, float def) {
    float v = def;
    n.GetFloat(ape::HashName(name), &v, def);
    return v;
}
bool flag(const ape::XmbNode& n, const char* name, bool def) {
    bool v = def;
    n.GetBool(ape::HashName(name), &v, def);
    return v;
}
// an enum field (a name, or its hash) as the index in the original's table, `def` when absent / unknown
int choice(const ape::XmbNode& n, const char* name, std::initializer_list<const char*> values, int def) {
    uint32_t h = 0;
    if (const char* s = n.GetString(name)) h = ape::HashName(s);
    else if (!n.GetU32(ape::HashName(name), &h, 0)) return def;
    int i = 0;
    for (const char* v : values) {
        if (ape::HashName(v) == h) return i;
        ++i;
    }
    return def;
}

// FUN_00399ab0: the beam's frame from a to b, its geometry's half length `half` scaled onto the length
world::Mat4 beamMatrix(const V3& a, const V3& b, float half) {
    const V3 d = sub(b, a);
    const float l = len(d);
    const V3 y = l > 1e-6f ? mul(d, 1.0f / l) : V3{0, 1, 0};
    // (up = UnitY; a vertical beam: UnitX)
    const V3 up = std::fabs(std::fabs(y[1]) - 1.0f) < 1e-5f ? V3{1, 0, 0} : V3{0, 1, 0};
    const V3 x = norm(cross(y, up));
    const V3 z = norm(cross(x, y));
    const float sy = half > 1e-6f ? l / (2.0f * half) : 1.0f;
    const V3 c = add(a, mul(y, l * 0.5f));
    world::Mat4 m;
    for (int r = 0; r < 3; ++r) {
        m.at(r, 0) = x[size_t(r)];
        m.at(r, 1) = y[size_t(r)] * sy;
        m.at(r, 2) = z[size_t(r)];
        m.at(r, 3) = c[size_t(r)];
    }
    return m;
}
world::Mat4 at(const V3& p) {
    world::Mat4 m;
    for (int r = 0; r < 3; ++r) m.at(r, 3) = p[size_t(r)];
    return m;
}

// the closest distance between segments p0-p1 and q0-q1
float segSeg(const V3& p0, const V3& p1, const V3& q0, const V3& q1) {
    const V3 d1 = sub(p1, p0), d2 = sub(q1, q0), r = sub(p0, q0);
    const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    float s = 0, t = 0;
    if (a <= 1e-9f && e <= 1e-9f) return len(r);
    if (a <= 1e-9f) {
        t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = dot(d1, r);
        if (e <= 1e-9f) {
            s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = dot(d1, d2), den = a * e - b * b;
            s = den > 1e-9f ? std::clamp((b * f - c * e) / den, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0) t = 0, s = std::clamp(-c / a, 0.0f, 1.0f);
            else if (t > 1) t = 1, s = std::clamp((b - c) / a, 0.0f, 1.0f);
        }
    }
    return len(sub(add(p0, mul(d1, s)), add(q0, mul(d2, t))));
}

// a spline's length (MeterPerSec / TimeFromAtoB)
float splineLength(const ape::Spline& s) {
    float l = 0;
    V3 last = s.Sample(0);
    for (int i = 1; i <= 64; ++i) {
        const V3 p = s.Sample(float(i) / 64.0f);
        l += len(sub(p, last));
        last = p;
    }
    return l;
}

// FUN_004a7250: the floor polygon (x / z) into triangles (ear clipping; the outline in either winding)
std::vector<V3> triangulate(const std::vector<V3>& poly) {
    std::vector<V3> out;
    std::vector<int> idx(poly.size());
    for (size_t i = 0; i < poly.size(); ++i) idx[i] = int(i);
    float area = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const V3& a = poly[i];
        const V3& b = poly[(i + 1) % poly.size()];
        area += a[0] * b[2] - b[0] * a[2];
    }
    const float sign = area >= 0 ? 1.0f : -1.0f;
    auto crossXZ = [](const V3& o, const V3& a, const V3& b) { return (a[0] - o[0]) * (b[2] - o[2]) - (a[2] - o[2]) * (b[0] - o[0]); };
    int guard = 0;
    while (idx.size() > 3 && guard++ < 1000) {
        bool clipped = false;
        for (size_t i = 0; i < idx.size(); ++i) {
            const V3& a = poly[size_t(idx[(i + idx.size() - 1) % idx.size()])];
            const V3& b = poly[size_t(idx[i])];
            const V3& c = poly[size_t(idx[(i + 1) % idx.size()])];
            if (crossXZ(a, b, c) * sign <= 0) continue;
            bool inside = false;
            for (int k : idx) {
                const V3& p = poly[size_t(k)];
                if (&p == &a || &p == &b || &p == &c) continue;
                if (crossXZ(a, b, p) * sign >= 0 && crossXZ(b, c, p) * sign >= 0 && crossXZ(c, a, p) * sign >= 0) {
                    inside = true;
                    break;
                }
            }
            if (inside) continue;
            out.push_back(a), out.push_back(b), out.push_back(c);
            idx.erase(idx.begin() + long(i));
            clipped = true;
            break;
        }
        if (!clipped) break;
    }
    if (idx.size() == 3)
        for (int k : idx) out.push_back(poly[size_t(k)]);
    return out;
}

}  // namespace

struct Lasers::Impl {
    Host host;

    struct End {
        bool hasSpline = false, named = false;
        ape::Spline spline;
        float length = 0;
        bool hasObj = false;     // (MoveableObj: a level instance's position)
        V3 pos{};
        float u = 0, speed = 0;
        int moveType = 0;        // 0 Fixed, 1 Loop, 2 PingPong
        bool reverse = false;
        std::string script;
        ape::Director* dir = nullptr;
        bool dirPlaced = false, dirShown = true;
    };
    struct Laser {
        std::string name;
        int group = -1;
        End end[2];
        std::string geom;
        int beam = -1;
        float half = 1;
        bool flicker = false, alwaysShow = false, startEnabled = true;
        bool enabled = false;       // +0x148 bit 27
        bool shown = false;         // bit 28 (the beam drawn / hurting)
        bool offAfter = false;      // bit 31 (the flicker settles off)
        float delay = 0, total = 0, toggle = 0;
        float damage = 10;
        bool electric = true;
        std::string sound;
        uint32_t soundHandle = 0;
        bool moved = true;
    };
    struct Group {
        std::string name, trigger;
        bool startEnabled = true, on = false;
        std::vector<size_t> lasers;
    };
    struct Field {
        std::string name, trigger;
        bool flicker = false, startEnabled = true;
        std::vector<V3> outline;        // the spline's control points (world)
        std::vector<V3> tris;           // the floor polygon's triangles
        float minX = 0, minZ = 0, sizeX = 1, sizeZ = 1;
        std::vector<int> beams;         // the outline beams
        std::vector<int> joints;        // the corner entities
        std::array<std::vector<std::string>, 3> materials;
        std::array<float, 3> uDist{}, vDist{};   // MaterialUDist1..3 / MaterialVDist1..3 (0: the polygon's box)
        uint8_t colour[4]{255, 255, 255, 255};
        float damage = 10, damagePerSec = 0;
        bool electric = true;
        bool enabled = false;           // +0x164 bit 30
        bool turnedOn = false;          // bit 28
        bool triggered = false;         // bit 29
        bool offAfter = false;          // bit 27 (the flicker settles off)
        bool shown = false;             // bit 31 (outline, surface, phantom)
        float delay = 0, total = 0, toggle = 0;
    };
    std::vector<Laser> lasers;
    std::vector<Group> groups;
    std::vector<Field> fields;
    float time = 0;

    void trace(const char* fmt, ...) {
        if (!host.trace) return;
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof buf, fmt, ap);
        va_end(ap);
        host.trace(buf);
    }
    float unit() { return host.unit ? host.unit() : 0.5f; }
    // (the original's draws: lo + (hi - lo) x [0, 1))
    float range(float lo, float hi) { return lo + (hi - lo) * unit(); }

    void setVisible(int id, bool v) {
        if (world::Entity* e = host.world->Get(id))
            if (e->visible != v) host.world->SetVisible(*e, v, true);
    }
    void endShown(End& e, bool v) {
        e.dirShown = v;
        if (!e.dir) return;
        const int obj = e.dir->Object("This");
        if (obj >= 0) setVisible(obj, v);
    }
    void sound(Laser& L, bool on) {
        if (L.soundHandle && host.stopSound) host.stopSound(L.soundHandle);
        L.soundHandle = 0;
        if (on && !L.sound.empty() && host.playSound) {
            const V3 mid = mul(add(L.end[0].pos, L.end[1].pos), 0.5f);
            L.soundHandle = host.playSound(L.sound, mid.data());
        }
    }
    void beamShown(Laser& L, bool v) { setVisible(L.beam, v); }

    // FUN_003992ac
    void enable(Laser& L, bool on, bool force) {
        if (!force && L.enabled == on) return;
        const bool was = L.enabled;
        L.enabled = on;
        L.shown = on;
        if (L.flicker) {
            beamShown(L, false);
            for (End& e : L.end) endShown(e, L.alwaysShow);
            sound(L, false);
            if (was != on || force) {
                L.delay = host.flickerDelay;
                L.total = host.flickerTime;
                // (the flicker starts on the other state and toggles into this one; an off settles off)
                L.shown = !on;
                beamShown(L, L.shown);
                for (End& e : L.end) endShown(e, L.alwaysShow || L.shown);
                L.offAfter = !on;
            }
        } else {
            beamShown(L, on);
            for (End& e : L.end) endShown(e, L.alwaysShow || on);
            sound(L, on);
        }
        L.moved = true;
    }
    // FUN_00399758
    void enable(Group& g, bool on, bool force) {
        if (!force && g.on == on) return;
        g.on = on;
        for (size_t i : g.lasers) enable(lasers[i], on && lasers[i].startEnabled, force);
    }

    // FUN_0039d1d4: the field's shown state
    void fieldShown(Field& f, bool on) {
        f.shown = on;
        for (int b : f.beams) setVisible(b, on);
    }
    void joints(Field& f, const char* state) {
        if (!host.lifetime) return;
        for (int j : f.joints) host.lifetime(j, state);
    }
    // FUN_0039d054
    void fieldTurnOn(Field& f) {
        f.turnedOn = true;
        if (!f.flicker) return;
        f.shown = false;
        for (int b : f.beams) setVisible(b, false);
        joints(f, "TurnOn");
        f.delay = host.flickerDelay;
        f.total = host.flickerTime;
        f.offAfter = false;
    }
    // FUN_0039d32c
    void enable(Field& f, bool on, bool force, bool instant) {
        if (!force && f.enabled == on) return;
        const bool was = f.enabled;
        f.enabled = on;
        f.turnedOn = f.triggered = f.offAfter = false;
        if (!on) {
            if (was == on) joints(f, "InstantTurnOff");
            else if (!f.flicker) joints(f, "TurnOff");
        }
        if (f.trigger.empty() || instant) {
            if (f.flicker) {
                fieldShown(f, false);
                if (!on && was != on) {
                    // (a flicker out: shown, toggling, settling off)
                    f.shown = true;
                    for (int b : f.beams) setVisible(b, true);
                    f.offAfter = true;
                    f.delay = host.flickerDelay;
                    f.total = host.flickerTime;
                }
            } else {
                fieldShown(f, on);
            }
            if (on) fieldTurnOn(f);
        } else {
            fieldShown(f, false);
        }
    }

    void placeEnd(End& e) {
        if (!e.dir) return;
        const int obj = e.dir->Object("This");
        world::Entity* ent = obj >= 0 ? host.world->Get(obj) : nullptr;
        if (!ent) return;
        host.world->SetTransform(*ent, at(e.pos));
        if (!e.dirPlaced) {
            e.dirPlaced = true;
            if (ent->visible != e.dirShown) host.world->SetVisible(*ent, e.dirShown, true);
        }
    }

    // FUN_0039c1c8
    void update(Laser& L, float dt) {
        if (L.flicker && L.total > 0) {
            L.delay -= dt;
            if (L.delay <= 0) {
                L.delay = 0;
                L.total -= dt;
                L.toggle -= dt;
                if (L.total <= 0) {
                    L.total = L.toggle = 0;
                    L.shown = !L.offAfter;
                    beamShown(L, L.shown);
                    for (End& e : L.end) endShown(e, L.alwaysShow || L.shown);
                    sound(L, L.shown);
                } else if (L.toggle <= 0) {
                    L.toggle = range(host.flickerMinToggle, host.flickerMaxToggle);
                    L.shown = !L.shown;
                    beamShown(L, L.shown);
                    for (End& e : L.end) endShown(e, L.alwaysShow || L.shown);
                }
            }
            L.moved = true;
        }
        // (the end points' directors spawn their "This" on their first update: placed once it is there)
        bool unplaced = false;
        for (End& e : L.end) unplaced = unplaced || (e.dir && !e.dirPlaced);
        if (!L.enabled && !L.moved && !unplaced) return;
        bool moved = L.moved || unplaced;
        for (End& e : L.end) {
            if (e.hasObj) continue;
            const bool moves = e.hasSpline && (e.named || e.moveType == 2 || (e.moveType == 1 && e.speed > 0));
            if (!moves) continue;
            float u = e.u + dt * e.speed * (e.reverse ? -1.0f : 1.0f);
            const float whole = std::trunc(u);
            if (e.moveType == 1) {
                if (u > 1) u -= whole;
                else if (u < 0) u = u - whole + 1.0f;
            } else if (u > 1) {
                u = 1.0f - (u - whole);
                e.reverse = true;
            } else if (u < 0) {
                u = whole - u;
                e.reverse = false;
            }
            e.u = u;
            e.pos = e.spline.Sample(u);
            moved = true;
        }
        if (moved) {
            if (world::Entity* b = host.world->Get(L.beam)) host.world->SetTransform(*b, beamMatrix(L.end[0].pos, L.end[1].pos, L.half));
            for (End& e : L.end) placeEnd(e);
        }
        L.moved = false;
    }
    // FUN_0039fbd8
    void update(Field& f, float dt) {
        if (!f.flicker || f.total <= 0) return;
        f.delay -= dt;
        if (f.delay > 0) return;
        f.delay = 0;
        f.total -= dt;
        f.toggle -= dt;
        if (f.total <= 0) {
            f.total = f.toggle = 0;
            fieldShown(f, !f.offAfter);
            if (f.offAfter) joints(f, "TurnOff");
        } else if (f.toggle <= 0) {
            f.toggle = range(host.flickerMinToggle, host.flickerMaxToggle);
            f.shown = !f.shown;
            for (int b : f.beams) setVisible(b, f.shown);
        }
    }

    int spawnBeam(const std::string& geom, const V3& a, const V3& b, float* half, const hp::Level& scene) {
        *half = 1;
        if (const auto g = scene.geoms.find(ape::HashName(geom)); g != scene.geoms.end() && g->second.bboxMax[1] > 1e-4f) *half = g->second.bboxMax[1];
        world::Entity* e = host.world->SpawnGeom(geom, beamMatrix(a, b, *half));
        return e ? e->id : -1;
    }
};

Lasers::Lasers() : m(std::make_unique<Impl>()) {}
Lasers::~Lasers() = default;
void Lasers::SetHost(Host h) { m->host = std::move(h); }

void Lasers::Clear() {
    Impl& I = *m;
    if (I.host.world) {
        for (Impl::Laser& L : I.lasers) {
            I.sound(L, false);
            if (I.host.world->Get(L.beam)) I.host.world->Remove(L.beam);
            for (Impl::End& e : L.end)
                if (e.dir && I.host.stop) I.host.stop(e.dir);
        }
        for (Impl::Field& f : I.fields) {
            for (int b : f.beams)
                if (I.host.world->Get(b)) I.host.world->Remove(b);
            for (int j : f.joints)
                if (I.host.world->Get(j)) I.host.world->Remove(j);
        }
    }
    I.lasers.clear();
    I.groups.clear();
    I.fields.clear();
}

size_t Lasers::Count() const { return m->lasers.size() + m->fields.size(); }

size_t Lasers::Load(const std::vector<const ape::XmblDocument*>& gameplayDocs, const hp::Level& scene) {
    Impl& I = *m;
    Clear();
    if (!I.host.world) return 0;
    world::World& w = *I.host.world;
    // the tags by their associated point
    std::map<uint32_t, std::pair<std::string, ape::XmbNode>> tags;
    for (const ape::XmblDocument* doc : gameplayDocs) {
        const auto root = doc->FindRoot("GAMEPLAY");
        for (auto n = root ? root.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node"))
            for (auto a = n.FirstChild("association"); a; a = a.NextSibling("association")) {
                const std::string name = str(a, "Value");
                tags.emplace(ape::HashName(name), std::make_pair(name, n));
            }
    }
    auto typeOf = [](const ape::XmbNode& n) { return ape::HashName(str(n, "Type")); };
    static const uint32_t kGroup = ape::HashName("Sly_LaserGroup"), kFixed = ape::HashName("Sly_LaserFixed"),
                          kSpline = ape::HashName("Sly_LaserSpline"), kAnchor = ape::HashName("Sly_LaserAnchor"),
                          kField = ape::HashName("Sly_LaserField");
    // a point's spline children (the instance's +0x110 list, type 0xd)
    auto splineChildren = [&](int index) {
        std::vector<int> out;
        for (size_t i = 0; i < scene.instances.size(); ++i) {
            const hp::Instance& in = scene.instances[i];
            if (in.parent != index) continue;
            if (const auto sp = scene.splinePoints.find(in.defHash); sp == scene.splinePoints.end() || sp->second.size() < 2) continue;
            out.push_back(int(i));
        }
        return out;
    };
    auto splineNamed = [&](const std::string& name, ape::Spline* out) {
        *out = agl::LoadSceneSpline(scene, ape::HashName(name));
        return !out->segments.empty() && out->knots.size() >= 2;
    };
    auto groupOf = [&](int pointIndex, const hp::Instance& in) -> int {
        if (in.parent < 0) return -1;
        const hp::Instance& parent = scene.instances[size_t(in.parent)];
        for (size_t g = 0; g < I.groups.size(); ++g)
            if (ape::HashName(I.groups[g].name) == parent.nameHash) return int(g);
        Impl::Group g;
        g.name = parent.name;
        if (const auto t = tags.find(parent.nameHash); t != tags.end() && typeOf(t->second.second) == kGroup) {
            g.trigger = str(t->second.second, "ActivationTrigger");
            g.startEnabled = flag(t->second.second, "StartEnabled", true);
        }
        (void)pointIndex;
        I.groups.push_back(std::move(g));
        return int(I.groups.size()) - 1;
    };
    const bool forceElectric = I.host.forceElectric;
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const hp::Instance& in = scene.instances[i];
        const auto tag = tags.find(in.nameHash);
        if (tag == tags.end()) continue;
        const auto& [name, node] = tag->second;
        const uint32_t type = typeOf(node);
        if (type == kField) {
            Impl::Field f;
            f.name = name;
            f.trigger = str(node, "ActivationTrigger");
            f.flicker = choice(node, "InitType", {"None", "Flicker"}, 0) == 1;
            f.startEnabled = flag(node, "StartEnabled", true);
            f.damage = num(node, "DamageAmount", 10);
            f.damagePerSec = num(node, "DamageAmountPerSec", 0);
            f.electric = forceElectric || choice(node, "LaserDamageType", {"Fire", "Electric"}, 0) == 1;
            const std::vector<int> kids = splineChildren(int(i));
            if (kids.empty()) {
                I.trace("Fail to find the associate spline of the LaserField (%s)!", name.c_str());
                continue;
            }
            const hp::Instance& sp = scene.instances[size_t(kids[0])];
            const world::Mat4 m = w.InstanceWorld(sp);
            for (const auto& p : scene.splinePoints.at(sp.defHash)) {
                const V3 q = m.point({p[0], p[1], p[2]});
                // (a closed outline's last point repeats its first)
                if (!f.outline.empty() && (len(sub(q, f.outline.back())) < 1e-3f || len(sub(q, f.outline.front())) < 1e-3f)) continue;
                f.outline.push_back(q);
            }
            if (f.outline.size() < 3) continue;
            f.tris = triangulate(f.outline);
            float minX = 1e30f, maxX = -1e30f, minZ = 1e30f, maxZ = -1e30f;
            for (const V3& p : f.outline) minX = std::min(minX, p[0]), maxX = std::max(maxX, p[0]), minZ = std::min(minZ, p[2]), maxZ = std::max(maxZ, p[2]);
            f.minX = minX, f.minZ = minZ, f.sizeX = std::max(1e-3f, maxX - minX), f.sizeZ = std::max(1e-3f, maxZ - minZ);
            // FUN_0039da30: the layers' materials, the colour, the outline beams and the corners' joints
            // (MaterialName1..3, else the tuning's DefaultMaterialN and its children; MaterialUDist / VDist: the texture's
            // size in metres, defaults 0 / 1 / 0)
            static const float kDist[3]{0, 1, 0};
            for (int l = 0; l < 3; ++l) {
                const std::string own = str(node, ("MaterialName" + std::to_string(l + 1)).c_str());
                if (!own.empty()) f.materials[size_t(l)].push_back(own);
                else
                    for (int c = 0; c < 16; ++c) {
                        const std::string& mat = I.host.fieldMaterials[size_t(l)][size_t(c)];
                        if (!mat.empty()) f.materials[size_t(l)].push_back(mat);
                        else if (c == 0) break;
                    }
                f.uDist[size_t(l)] = num(node, ("MaterialUDist" + std::to_string(l + 1)).c_str(), kDist[l]);
                f.vDist[size_t(l)] = num(node, ("MaterialVDist" + std::to_string(l + 1)).c_str(), kDist[l]);
            }
            uint8_t col[4]{0, 0, 0, 0};
            int32_t v = 0;
            const char* ch[4] = {"VertexColorR", "VertexColorG", "VertexColorB", "VertexColorA"};
            for (int k = 0; k < 4; ++k) node.GetInt(ape::HashName(ch[k]), &v, 0), col[k] = uint8_t(std::clamp(v, 0, 255));
            if (col[3] == 0) std::copy_n(I.host.fieldColour, 4, col);
            std::copy_n(col, 4, f.colour);
            std::string outline = str(node, "OutlineGeomDef");
            if (outline.empty()) outline = I.host.fieldOutline;
            std::string joint = str(node, "JointEntityDef");
            if (joint.empty()) joint = I.host.fieldJoint;
            float jointY = num(node, "JointYOffset", 0);
            if (jointY == 0) jointY = I.host.fieldJointY;
            for (size_t k = 0; k < f.outline.size(); ++k) {
                const V3& a = f.outline[k];
                const V3& b = f.outline[(k + 1) % f.outline.size()];
                if (len(sub(a, b)) < 1e-4f) continue;
                float half = 1;
                const int beam = I.spawnBeam(outline, a, b, &half, scene);
                if (beam >= 0) f.beams.push_back(beam);
                if (w.Def(joint)) {
                    world::Entity* e = w.Spawn(joint, at({a[0], a[1] + jointY, a[2]}), name + "_Joint" + std::to_string(k));
                    if (e) {
                        f.joints.push_back(e->id);
                        if (I.host.lifetime) I.host.lifetime(e->id, f.flicker ? "StartOff" : "StartOn");
                    }
                }
            }
            I.trace("laser field %s: %zu outline points (box %.2f %.2f, %.2f x %.2f, y %.2f), %zu triangles, %zu joints (%s), flicker %d, damage %.0f",
                    name.c_str(), f.outline.size(), f.minX, f.minZ, f.sizeX, f.sizeZ, f.outline[0][1], f.tris.size() / 3, f.joints.size(), joint.c_str(),
                    int(f.flicker), f.damage);
            I.fields.push_back(std::move(f));
            continue;
        }
        if (type != kFixed && type != kSpline && type != kAnchor) continue;
        Impl::Laser L;
        L.name = name;
        L.group = groupOf(int(i), in);
        if (L.group < 0) {
            I.trace("Fail to find the associate object (%s) from the scene, this Laser will be ignored!", name.c_str());
            continue;
        }
        L.flicker = choice(node, "InitType", {"None", "Flicker"}, 0) == 1;
        L.damage = num(node, "LaserDamageAmount", 10);
        L.electric = forceElectric || choice(node, "LaserDamageType", {"Fire", "Electric"}, 0) == 1;
        L.alwaysShow = flag(node, "AlwaysShowEndPoints", false);
        L.startEnabled = flag(node, "StartEnabled", true);
        L.sound = str(node, "LaserSound");
        L.geom = str(node, "LaserGeomDef");
        if (L.geom.empty()) L.geom = I.host.defaultGeom;
        const std::vector<int> kids = splineChildren(int(i));
        auto endOnSpline = [&](Impl::End& e, const std::string& named, size_t child, const char* sfx, float sharedStart, bool useShared,
                               float sharedSpeed, bool useSharedSpeed, float* drawnStart, float* drawnSpeed) {
            auto field = [&](const char* f) { return std::string(f) + sfx; };
            if (!named.empty() && splineNamed(named, &e.spline)) e.hasSpline = e.named = true;
            else if (child < kids.size()) {
                e.spline = agl::LoadSceneSpline(scene, scene.instances[size_t(kids[child])].nameHash);
                e.hasSpline = !e.spline.segments.empty() && e.spline.knots.size() >= 2;
            }
            if (!e.hasSpline) return false;
            e.length = splineLength(e.spline);
            const float var = num(node, field("SplineStartOffsetVariance").c_str(), 0);
            const float off = useShared ? sharedStart : I.range(-var, var);
            *drawnStart = off;
            e.u = std::clamp(num(node, field("SplineStartOffset").c_str(), 0) + off, 0.0f, 1.0f);
            e.moveType = choice(node, field("SplineMoveType").c_str(), {"Fixed", "Loop", "PingPong"}, 0);
            const float svar = num(node, field("SplineMoveSpeedVariance").c_str(), 0);
            const float soff = useSharedSpeed ? sharedSpeed : I.range(-svar, svar);
            *drawnSpeed = soff;
            const float speed = num(node, field("SplineMoveSpeed").c_str(), 1) + soff;
            e.reverse = speed < 0;
            float s = std::fabs(speed);
            const int units = choice(node, field("SplineSpeedType").c_str(), {"PercentPerSec", "MeterPerSec", "TimeFromAtoB"}, 0);
            if (s > 0 && e.length > 0) {
                if (units == 1) s /= e.length;
                else if (units == 2) s = (e.length / s) / e.length;
            }
            e.speed = s;
            e.pos = e.spline.Sample(e.u);
            return true;
        };
        bool ok = false;
        if (type == kFixed) {
            // FUN_0039b5a0
            ape::Spline s;
            const std::string named = str(node, "MoveableSpline");
            bool have = !named.empty() && splineNamed(named, &s);
            if (!have && !kids.empty()) {
                s = agl::LoadSceneSpline(scene, scene.instances[size_t(kids[0])].nameHash);
                have = !s.segments.empty() && s.knots.size() >= 2;
            }
            if (have) {
                L.end[0].pos = s.Sample(0), L.end[1].pos = s.Sample(1);
                ok = true;
            } else {
                const hp::Instance* a = w.Instance(str(node, "MoveableObj1"));
                const hp::Instance* b = w.Instance(str(node, "MoveableObj2"));
                if (a && b) {
                    L.end[0].pos = posOf(w.InstanceWorld(*a)), L.end[1].pos = posOf(w.InstanceWorld(*b));
                    L.end[0].hasObj = L.end[1].hasObj = true;
                    ok = true;
                }
            }
            L.end[0].script = str(node, "Point1DirScript");
            L.end[1].script = str(node, "Point2DirScript");
        } else if (type == kSpline) {
            // FUN_0039a2b8
            float start1 = 0, speed1 = 0, unused = 0;
            const bool a = endOnSpline(L.end[0], str(node, "MoveableSpline1"), 0, "1", 0, false, 0, false, &start1, &speed1);
            const bool b = endOnSpline(L.end[1], str(node, "MoveableSpline2"), 1, "2", start1, flag(node, "UseSplineStartOffsetVariance1", false), speed1,
                                       flag(node, "UseSplineMoveSpeedVariance1", false), &unused, &unused);
            ok = a && b;
            L.end[0].script = str(node, "PointSpline1DirScript");
            L.end[1].script = str(node, "PointSpline2DirScript");
        } else {
            // FUN_0039ad48: the anchor (MoveableAnchorObj, else the point) and one end on the spline
            const hp::Instance* anchor = w.Instance(str(node, "MoveableAnchorObj"));
            L.end[0].pos = posOf(w.InstanceWorld(anchor ? *anchor : in));
            L.end[0].hasObj = true;
            float s = 0, v = 0;
            ok = endOnSpline(L.end[1], str(node, "MoveableSpline"), 0, "", 0, false, 0, false, &s, &v);
            L.end[0].script = str(node, "PointAnchorDirScript");
            L.end[1].script = str(node, "PointSplineDirScript");
        }
        if (!ok) {
            I.trace("laser %s: no end points", name.c_str());
            continue;
        }
        if (L.end[0].script.empty()) L.end[0].script = I.host.defaultPoint1;
        if (L.end[1].script.empty()) L.end[1].script = I.host.defaultPoint2;
        L.beam = I.spawnBeam(L.geom, L.end[0].pos, L.end[1].pos, &L.half, scene);
        for (Impl::End& e : L.end)
            if (!e.script.empty() && I.host.start) e.dir = I.host.start(e.script);
        I.groups[size_t(L.group)].lasers.push_back(I.lasers.size());
        I.trace("laser %s (%s) group %s: %.2f %.2f %.2f -> %.2f %.2f %.2f, beam %s half %.3f, flicker %d", name.c_str(),
                type == kFixed ? "fixed" : type == kSpline ? "spline" : "anchor", I.groups[size_t(L.group)].name.c_str(), L.end[0].pos[0], L.end[0].pos[1],
                L.end[0].pos[2], L.end[1].pos[0], L.end[1].pos[1], L.end[1].pos[2], L.geom.c_str(), L.half, int(L.flicker));
        I.lasers.push_back(std::move(L));
    }
    // their start (FUN_00399758 / FUN_0039d32c forced): the groups by StartEnabled (a trigger's group by its trigger)
    for (Impl::Group& g : I.groups) I.enable(g, g.trigger.empty() && g.startEnabled, true);
    for (Impl::Field& f : I.fields) I.enable(f, f.startEnabled, true, false);
    return Count();
}

void Lasers::Update(float dt) {
    Impl& I = *m;
    if (!I.host.world) return;
    I.time += dt;
    // FUN_003a0470: the groups' triggers, the fields' triggers, the lasers
    for (Impl::Group& g : I.groups)
        if (!g.trigger.empty() && I.host.occupied) I.enable(g, I.host.occupied(g.trigger), false);
    for (Impl::Field& f : I.fields) {
        if (f.enabled && !f.trigger.empty() && I.host.occupied) {
            const bool in = I.host.occupied(f.trigger);
            if (!f.turnedOn && !f.triggered && in) I.fieldTurnOn(f);
            f.triggered = in;
            if (!f.flicker) I.fieldShown(f, in);
        }
        I.update(f, dt);
    }
    if (dt > 0)
        for (Impl::Laser& L : I.lasers) I.update(L, dt);
    // FUN_003a11a8 -> FUN_003a09c0: the players against the beams; the fields' damage phantoms
    if (!I.host.players) return;
    for (const Host::Body& b : I.host.players()) {
        const float r = b.radius * I.host.cylinderRadius;
        const V3 lo{b.feet[0], b.feet[1] + r, b.feet[2]};
        const V3 hi{b.feet[0], b.feet[1] + std::max(r, b.height * I.host.cylinderHeight - r), b.feet[2]};
        bool hit = false;
        for (Impl::Group& g : I.groups) {
            if (!g.on || hit) continue;
            for (size_t i : g.lasers) {
                Impl::Laser& L = I.lasers[i];
                if (!L.enabled || !L.shown) continue;
                if (segSeg(lo, hi, L.end[0].pos, L.end[1].pos) > r) continue;
                const V3 mid = mul(add(L.end[0].pos, L.end[1].pos), 0.5f);
                if (b.hurt) b.hurt(L.damage, L.electric, mid.data());
                I.trace("laser %s hits a player", L.name.c_str());
                hit = true;
                break;
            }
        }
        // (the field's phantom: its floor triangles; the body touching the floor polygon)
        for (Impl::Field& f : I.fields) {
            if (!f.shown || f.tris.empty()) continue;
            const float px = b.feet[0], pz = b.feet[2];
            bool inside = false;
            float floorY = 0;
            for (size_t t = 0; t + 2 < f.tris.size() && !inside; t += 3) {
                const V3 &a = f.tris[t], &c = f.tris[t + 1], &d = f.tris[t + 2];
                const float den = (c[2] - d[2]) * (a[0] - d[0]) + (d[0] - c[0]) * (a[2] - d[2]);
                if (std::fabs(den) < 1e-9f) continue;
                const float l1 = ((c[2] - d[2]) * (px - d[0]) + (d[0] - c[0]) * (pz - d[2])) / den;
                const float l2 = ((d[2] - a[2]) * (px - d[0]) + (a[0] - d[0]) * (pz - d[2])) / den;
                const float l3 = 1 - l1 - l2;
                if (l1 < 0 || l2 < 0 || l3 < 0) continue;
                inside = true;
                floorY = l1 * a[1] + l2 * c[1] + l3 * d[1];
            }
            if (!inside) continue;
            if (b.feet[1] > floorY + r || b.feet[1] + b.height < floorY) continue;
            if (b.hurt) b.hurt(f.damage + f.damagePerSec * dt, f.electric, b.feet);
        }
    }
}

bool Lasers::EnableGroup(const std::string& name, bool on, bool reset) {
    for (Impl::Group& g : m->groups)
        if (ape::HashName(g.name) == ape::HashName(name)) {
            m->enable(g, on, reset);
            m->trace("EnableLaser group %s %d", name.c_str(), int(on));
            return true;
        }
    return false;
}

bool Lasers::EnableLaser(const std::string& name, bool on, bool reset) {
    for (Impl::Laser& L : m->lasers)
        if (ape::HashName(L.name) == ape::HashName(name)) {
            m->enable(L, on, reset);
            m->trace("EnableLaser laser %s %d", name.c_str(), int(on));
            return true;
        }
    return false;
}

bool Lasers::EnableField(const std::string& name, bool on, bool instant) {
    for (Impl::Field& f : m->fields)
        if (ape::HashName(f.name) == ape::HashName(name)) {
            m->enable(f, on, true, instant);
            m->trace("EnableLaser field %s %d%s", name.c_str(), int(on), instant ? " (at once)" : "");
            return true;
        }
    return false;
}

void Lasers::Draw(const hp::Level& scene) {
    Impl& I = *m;
    agl::Level* L = I.host.world ? I.host.world->Render() : nullptr;
    if (!L) return;
    auto state = [&](uint32_t hash) -> agl::MaterialState* {
        for (agl::MaterialState& ms : L->materials)
            if (ms.src && ms.src->nameHash == hash) return &ms;
        return nullptr;
    };
    for (Impl::Field& f : I.fields) {
        if (!f.shown || f.tris.empty()) continue;
        // FUN_0039f840: each layer's triangles, UV = x / z over MaterialU/VDist (else the polygon's box); a layer of several
        // materials draws the one its base material's UV animation picks (its u translation x (count - 1)), a single one
        // with its base material's UV transform
        for (int l = 0; l < 3; ++l) {
            const auto& mats = f.materials[size_t(l)];
            if (mats.empty()) continue;
            agl::MaterialState* base = state(ape::HashName(mats[0]));
            if (!base) continue;
            float r0[4]{1, 0, 0, 0}, r1[4]{0, 1, 0, 0};
            const bool animated = agl::MaterialUvForm(*base, r0, r1);
            if (animated) base->animDrawn = true;   // (it steps on the next Advance, like a drawn material)
            const agl::MaterialState* use = base;
            bool transform = animated;
            if (animated && mats.size() > 1) {
                transform = false;
                const int idx = std::clamp(int(r0[2] * float(mats.size() - 1)), 0, int(mats.size()) - 1);
                if (const agl::MaterialState* c = state(ape::HashName(mats[size_t(idx)]))) use = c;
            }
            char tex[16];
            std::snprintf(tex, sizeof tex, "#%08x", use->src->diffuseHash);
            const float du = f.uDist[size_t(l)] > 0 ? f.uDist[size_t(l)] : f.sizeX, dv = f.vDist[size_t(l)] > 0 ? f.vDist[size_t(l)] : f.sizeZ;
            std::vector<agl::HudVertex> v;
            v.reserve(f.tris.size());
            for (const V3& p : f.tris) {
                float u = (p[0] - f.minX) / du, w = (p[2] - f.minZ) / dv;
                if (transform) {
                    const float tu = u * r0[0] + w * r1[0] + r0[2], tw = u * r0[1] + w * r1[1] + r0[3];
                    u = tu, w = tw;
                }
                v.push_back(agl::HudVertex{p[0], p[1], p[2], u, w, f.colour[0], f.colour[1], f.colour[2], f.colour[3]});
            }
            agl::WorldTriangles(*L, tex, v.data(), int(v.size()), use->src->additive());
        }
    }
}

std::string Lasers::Describe() const {
    std::string s;
    for (const Impl::Group& g : m->groups) s += g.name + (g.on ? "=on " : "=off ");
    for (const Impl::Field& f : m->fields) s += f.name + (f.shown ? "=shown " : "=hidden ");
    return s;
}

}  // namespace cane::sly4
