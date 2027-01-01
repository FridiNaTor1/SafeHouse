// The SentryLights: see sentrylight.h.
#include "sentrylight.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "agl/agl.h"
#include "agl/agl_internal.h"
#include "searchlight.h"
#include "xmbl.h"

namespace cane::sly4 {

namespace {

using V3 = std::array<float, 3>;
V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 col(const world::Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }
void setCol(world::Mat4& m, int c, const V3& v) {
    for (int r = 0; r < 3; ++r) m.at(r, c) = v[size_t(r)];
}
const char* str(const ape::XmbNode& n, const char* name) {
    const char* s = n.GetString(name);
    return s ? s : "";
}
float absf(const ape::XmbNode& n, uint32_t h, float def) {
    float v = def;
    n.GetFloat(h, &v, def);
    return std::fabs(v);
}
std::string numbered(const char* base, int i) { return std::string(base) + std::to_string(i); }

constexpr uint32_t kSentryLight = ape::HashName("SentryLight");
constexpr uint32_t kJoint = 0x5b85769du, kYaw = 0x503616d9u;   // (the <SentryLight> def's parts, FUN_001cff58)
constexpr uint32_t kLinear = ape::HashName("LINEAR");             // (MovementType's table 0xf64a28: PINGPONG, LINEAR)

}  // namespace

void SentryLights::trace(const char* fmt, ...) const {
    if (!m_host.trace) return;
    char b[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    m_host.trace(b);
}

void SentryLights::Clear() {
    // (the entities' post-pose callbacks point at the lights)
    if (m_host.world)
        for (const auto& l : m_lights)
            if (world::Entity* e = m_host.world->Get(l->entity)) e->postPose = nullptr;
    m_lights.clear();
    m_weapons.clear();
}

bool SentryLights::IsSentryDef(const world::EntityDef& def) const { return def.node && def.node.NameHash() == kSentryLight; }

// the def's Weapon component (FUN_00293998): <components><Weapon Name h_ba5f6fb1 (rate) / h_6807d0e1 / h_6807cff3 (min /
// max rate)><Part h_04849810 (offset) ProjDefName SpeedOverride h_69acf13b (gun part) h_e3d1d420 (muzzle director)>
const SentryLights::WeaponDef* SentryLights::weaponFor(const world::EntityDef& def) {
    if (const auto it = m_weapons.find(def.name); it != m_weapons.end()) return it->second.valid ? &it->second : nullptr;
    WeaponDef& w = m_weapons[def.name];
    std::vector<uint32_t> names;
    for (ape::XmbNode cs = def.node.FirstChild("components"); cs; cs = cs.NextSibling("components"))
        for (ape::XmbNode c = cs.FirstChild("component"); c; c = c.NextSibling("component"))
            if (const char* n = c.GetString("Name")) names.push_back(ape::HashName(n));
    ape::XmbNode found;
    std::function<void(ape::XmbNode)> walk = [&](ape::XmbNode n) {
        for (ape::XmbNode c = n.FirstChild(); c && !found; c = c.NextSibling()) {
            if (c.NameHash() == ape::HashName("Weapon"))
                if (const char* name = c.GetString("Name"); name && std::find(names.begin(), names.end(), ape::HashName(name)) != names.end()) {
                    found = c;
                    return;
                }
            walk(c);
        }
    };
    for (const ape::XmblDocument* doc : m_entityDocs)
        for (auto root = doc->Root(0); root && !found; root = root.NextSibling()) walk(root);
    if (!found) return nullptr;
    float rate = 0, lo = 0, hi = 0;
    found.GetFloat(0xba5f6fb1u, &rate, 0);
    if (rate > 0) w.minInterval = w.maxInterval = 1.0f / rate;
    if (found.GetFloat(0x6807d0e1u, &lo, 0) == 0 && lo > 0) w.minInterval = 1.0f / lo;
    if (found.GetFloat(0x6807cff3u, &hi, 0) == 0 && hi > 0) w.maxInterval = 1.0f / hi;
    if (const ape::XmbNode p = found.FirstChild("Part")) {
        const float zero[3]{0, 0, 0};
        p.GetVec3(0x04849810u, w.offset, zero);
        w.projectile = str(p, "ProjDefName");
        p.GetFloat(ape::HashName("SpeedOverride"), &w.speed, 0);
        if (const char* g = p.GetString(0x69acf13bu)) w.gunPart = g;
        if (const char* m = p.GetString(0xe3d1d420u)) w.muzzle = m;
    }
    w.valid = true;
    return &w;
}

// a part's world matrix: a skeleton bone (FUN_000da9d0), else a prefab part by name (FUN_000d1454)
world::Mat4 SentryLights::partWorld(const world::Entity& e, int bone, uint32_t part, bool* found) const {
    *found = false;
    if (bone >= 0 && size_t(bone) < e.model.size()) {
        *found = true;
        return e.world * e.model[size_t(bone)];
    }
    if (part && m_host.world)
        if (const agl::Level* L = m_host.world->Render())
            for (const world::Part& p : e.parts)
                if (p.instance >= 0 && p.emitter < 0 && p.light < 0 && L->instances[size_t(p.instance)].nameHash == part) {
                    *found = true;
                    return L->instances[size_t(p.instance)].world;
                }
    return e.world;
}

// FUN_001d1170: the joint / yaw parts, their rest matrices in the world, the gun
void SentryLights::setup(Light& l, const world::Entity& e) {
    auto boneOf = [&](uint32_t key, int* bone, uint32_t* part) {
        const char* name = e.def && e.def->node ? e.def->node.GetString(key) : nullptr;
        if (!name || !*name) return;
        const uint32_t h = ape::HashName(name);
        if (e.skeleton)
            for (size_t b = 0; b < e.skeleton->bones.size(); ++b)
                if (ape::HashName(world::UnqualifiedBoneName(e.skeleton->bones[b])) == h) {
                    *bone = int(b);
                    return;
                }
        *part = h;
    };
    if (static const bool dbg = std::getenv("SLY4_SENTRY_TRACE") != nullptr; dbg) {
        std::string b;
        if (e.skeleton)
            for (const std::string& n : e.skeleton->bones) b += " " + n;
        const char* j = e.def && e.def->node ? e.def->node.GetString(kJoint) : nullptr;
        trace("sentry %s: skeleton %s (%s), joint %s, model %zu, invBind %zu", l.name.c_str(), e.def ? e.def->skeleton.c_str() : "-", e.skeleton ? b.c_str() : "none",
              j ? j : "-", e.model.size(), e.invBind.size());
    }
    boneOf(kJoint, &l.jointBone, &l.jointPart);
    boneOf(kYaw, &l.yawBone, &l.yawPart);
    // the rest: the bone's reference pose in the world (the skeleton's bind pose: the model has not been posed yet)
    auto rest = [&](int bone, uint32_t part) {
        if (bone >= 0 && size_t(bone) < e.invBind.size()) return e.world * e.invBind[size_t(bone)].inverse();
        bool found = false;
        return partWorld(e, -1, part, &found);
    };
    l.rest = rest(l.jointBone, l.jointPart);
    l.yawRest = rest(l.yawBone, l.yawPart);
    l.aim = l.rest;
    if (e.def && IsSentryDef(*e.def)) l.weapon = weaponFor(*e.def);
    if (l.weapon) {
        // (FUN_0025de10: the interval drawn between min and max, the timer full)
        l.interval = l.weapon->minInterval + (l.weapon->maxInterval - l.weapon->minInterval) * (m_host.unit ? m_host.unit() : 0.0f);
        l.timer = l.interval;
    }
    trace("sentry %s: joint %s%d, yaw %d, spline %s, %zu aim points, gun %s", l.name.c_str(), l.jointBone >= 0 ? "bone " : "part ",
          l.jointBone >= 0 ? l.jointBone : int(l.jointPart != 0), l.yawBone >= 0 || l.yawPart != 0, l.hasSpline ? "yes" : "no",
          l.aims.size(), l.weapon ? l.weapon->projectile.c_str() : "none");
}

size_t SentryLights::Load(const std::vector<const ape::XmblDocument*>& gameplayDocs, const std::vector<const ape::XmblDocument*>& entityDocs,
                          const hp::Level& scene) {
    m_entityDocs = entityDocs;
    if (!m_host.world || !m_host.spawn) return 0;
    world::World& w = *m_host.world;
    static const uint32_t kType = ape::HashName("Sly_SentryLight");
    for (const ape::XmblDocument* doc : gameplayDocs) {
        const auto root = doc->FindRoot("GAMEPLAY");
        for (auto n = root ? root.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node")) {
            if (ape::HashName(str(n, "Type")) != kType) continue;
            for (auto a = n.FirstChild("association"); a; a = a.NextSibling("association")) {
                const std::string point = str(a, "Value");
                const auto pi = scene.instanceByName.find(ape::HashName(point));
                if (pi == scene.instanceByName.end()) {
                    trace("Cannot find the sentry light point instance (%s) to associate with Entity SentryLight Setting (%s)", point.c_str(),
                          str(n, "Name"));
                    continue;
                }
                const char* defName = n.GetString(0x186e928bu);   // SentryLightEntityDef
                const std::string def = defName && *defName ? defName : "SpotLightGunA";
                const world::EntityDef* ed = w.Def(def);
                if (!ed) {
                    trace("Cannot find entity def for the SentryLightSettingTag '%s'!", def.c_str());
                    continue;
                }
                if (!IsSentryDef(*ed)) {
                    trace("Entity def found for the SentryLightSettingTag '%s' is not of type SentryLight!", def.c_str());
                    continue;
                }
                const int index = pi->second;
                const int id = m_host.spawn(def, w.InstanceWorld(scene.instances[size_t(index)]), point);
                const world::Entity* e = w.Get(id);
                if (!e) continue;
                auto l = std::make_unique<Light>();
                l->entity = id, l->name = point;
                // the point's spline child (+0x110: a spline instance with points)
                for (const hp::Instance& in : scene.instances) {
                    if (in.parent != index) continue;
                    if (const auto sp = scene.splinePoints.find(in.defHash); sp == scene.splinePoints.end() || sp->second.size() < 2) continue;
                    l->spline = agl::LoadSceneSpline(scene, in.nameHash);
                    l->hasSpline = !l->spline.segments.empty() && l->spline.knots.size() >= 2;
                    if (l->hasSpline) break;
                }
                if (const char* t = n.GetString(0x53ffafc2u)) l->trigger = t;   // ActivationTrigger
                n.GetBool(0xe40cb4c1u, &l->invisibleWhenDisabled, false);         // SetInvisibleWhenDisabled
                float half = 20, length = 13;
                n.GetFloat(0xe16b81c9u, &half, 20);     // SentryLightHalfAngle
                n.GetFloat(0x98113e1du, &length, 13);   // SentryLightLength
                if (l->hasSpline) {
                    l->univFwdSpeed = absf(n, 0x6643721cu, 0), l->univRevSpeed = absf(n, 0x44c2829fu, 0);
                    l->univFwdWait = absf(n, 0x51f431dcu, 0), l->univRevWait = absf(n, 0x50df84f9u, 0);
                    uint32_t mt = 0;
                    n.GetU32(0x54c98869u, &mt, 0);
                    l->movement = mt == kLinear ? 1 : 0;
                    int start = 1;
                    n.GetInt(0x4ac7a5bfu, &start, 1);
                    l->startIdx = start - 1;
                    n.GetBool(0x0a56e17fu, &l->startReversed, false);
                    const int knots = int(l->spline.knots.size());
                    for (int i = 1; i <= 16; ++i) {
                        bool on = i == 1;
                        n.GetBool(ape::HashName(numbered("isEnabled", i)), &on, i == 1);
                        if (!on) continue;
                        int point = i;
                        n.GetInt(ape::HashName(numbered("splinePointIdx", i)), &point, i);
                        Aim aim;
                        aim.pointIdx = point - 1;
                        aim.param = l->spline.knots[size_t(std::clamp(aim.pointIdx, 0, knots - 1))];
                        aim.fwdSpeed = absf(n, ape::HashName(numbered("forwardMoveSpeed", i)), 0.5f);
                        aim.revSpeed = absf(n, ape::HashName(numbered("reverseMoveSpeed", i)), 0.5f);
                        aim.fwdWait = absf(n, ape::HashName(numbered("forwardWaitTime", i)), 0);
                        aim.revWait = absf(n, ape::HashName(numbered("reverseWaitTime", i)), 0);
                        l->aims.push_back(aim);
                    }
                    if (l->aims.empty()) l->hasSpline = false;
                    l->startIdx = std::clamp(l->startIdx, 0, std::max(0, int(l->aims.size()) - 1));
                }
                setup(*l, *e);
                if (m_host.lights) m_host.lights->SetShape(id, half, length);
                reset(*l);
                m_lights.push_back(std::move(l));
            }
        }
    }
    return m_lights.size();
}

void SentryLights::AddSpawned(int entity) {
    const world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
    if (!e) return;
    auto l = std::make_unique<Light>();
    l->entity = entity, l->name = e->name;
    setup(*l, *e);
    reset(*l);
    m_lights.push_back(std::move(l));
}

int SentryLights::Find(const std::string& name) const {
    const uint32_t h = ape::HashName(name);
    for (const auto& l : m_lights)
        if (ape::HashName(l->name) == h) return l->entity;
    return -1;
}

bool SentryLights::Sweep(const std::string& name, float* u, float* speed) const {
    const uint32_t h = ape::HashName(name);
    for (const auto& l : m_lights)
        if (ape::HashName(l->name) == h) {
            *u = l->u, *speed = l->speed;
            return true;
        }
    return false;
}

void SentryLights::weaponStop(Light& l) {
    // (the gun's +0x4f4 bit 30 cleared, FUN_00296758(gun, 0, 0): no target)
    l.fireRequest = false, l.hasTarget = false;
}

// FUN_001d0f68
void SentryLights::reset(Light& l) {
    l.aim = l.rest;
    l.wait = l.u = l.target = 0;
    l.idx = 0;
    l.splinePos = {0, 0, 0};
    l.dir = 1;
    l.reversed = l.startReversed;
    l.speed = 0;
    weaponStop(l);
    if (m_host.lights) m_host.lights->SetAlert(l.entity, false);
    l.origin = l.alertAim = l.targetPoint = {0, 0, 0};
    l.targetEntity = -1;
    l.state = 0;
    if (l.hasSpline) {
        l.u = l.aims[size_t(l.startIdx)].param;
        l.splinePos = l.spline.Sample(l.u);
        pose(l);
        advance(l, true);
    }
}

// FUN_001d0450: the aim point reached (initial: the reset's), on to the next; true: a LINEAR jump
bool SentryLights::advance(Light& l, bool initial) {
    const int old = l.idx;
    const Aim& at = l.aims[size_t(old)];
    l.target = at.param;
    l.wait = 0;
    if (!initial) {
        l.wait = l.reversed ? (l.univRevWait > 0 ? l.univRevWait : at.revWait) : (l.univFwdWait > 0 ? l.univFwdWait : at.fwdWait);
        if (l.wait > 0) l.u = at.param;
    }
    int next = old;
    bool jumped = false;
    const int count = int(l.aims.size());
    if (count > 1) {
        bool step = true;
        if ((!l.reversed && old >= count - 1) || (l.reversed && old == 0)) {
            if (l.movement == 0) l.reversed = !l.reversed;
            else {
                next = l.reversed ? count - 1 : 0;
                l.u = l.aims[size_t(next)].param;
                jumped = true, step = false;
            }
        }
        if (step) next = old + (l.reversed ? -1 : 1);
    }
    l.dir = 0;
    if (next != old) {
        const int a = l.aims[size_t(next)].pointIdx, b = at.pointIdx;
        l.dir = a > b ? 1.0f : a < b ? -1.0f : 0.0f;
    }
    l.idx = next;
    if (static const bool dbg = std::getenv("SLY4_SENTRY_TRACE") != nullptr; dbg)
        trace("sentry %s: aim %d -> %d (u %.4f, wait %.3f, %s, dir %+.0f)", l.name.c_str(), old, next, l.u, l.wait, l.reversed ? "reversed" : "forward", l.dir);
    return jumped;
}

// FUN_001d218c
void SentryLights::enable(Light& l, bool on) {
    world::Entity* e = m_host.world ? m_host.world->Get(l.entity) : nullptr;
    if (l.enabled != on) {
        l.enabled = on;
        if (!on) {
            l.state = 0;
            weaponStop(l);
            if (m_host.lights) m_host.lights->SetAlert(l.entity, false);
            l.origin = l.alertAim = l.targetPoint = {0, 0, 0};
            l.targetEntity = -1;
            if (m_host.lifetime) m_host.lifetime(l.entity, "onDisable");
        } else if (m_host.lifetime) {
            m_host.lifetime(l.entity, "onEnable");
        }
        trace("sentry %s %s", l.name.c_str(), on ? "enabled" : "disabled");
    }
    if (l.invisibleWhenDisabled) {
        if (e) m_host.world->SetVisible(*e, l.enabled, true);
    } else if (m_host.lights) {
        m_host.lights->Enable(l.entity, l.enabled);
    }
}

bool SentryLights::Enable(int entity, const bool* on, const bool* locked) {
    for (const auto& l : m_lights) {
        if (l->entity != entity) continue;
        if (on) enable(*l, *on);
        if (locked) l->locked = *locked;
        return true;
    }
    return false;
}

void SentryLights::Reset() {
    // (the original reloads the level after a death: the lights are made again, enabled, their lifetimes from "spawn")
    for (const auto& lp : m_lights) {
        Light& l = *lp;
        l.initDone = false, l.triggerState = false, l.locked = false;
        if (!l.enabled) {
            l.enabled = true;
            if (l.invisibleWhenDisabled) {
                if (world::Entity* e = m_host.world ? m_host.world->Get(l.entity) : nullptr) m_host.world->SetVisible(*e, true, true);
            } else if (m_host.lights) {
                m_host.lights->Enable(l.entity, true);
            }
        }
        if (l.weapon) {
            l.interval = l.weapon->minInterval + (l.weapon->maxInterval - l.weapon->minInterval) * (m_host.unit ? m_host.unit() : 0.0f);
            l.timer = l.interval;
        }
        reset(l);
    }
}

// FUN_001d0b40 (the look-at), FUN_001d09b8 (the yaw part), then the joint: a bone through the skeleton's post-pose
// callback (FUN_001d3520: the world matrix into the model), a prefab part directly (FUN_001d0640)
void SentryLights::pose(Light& l) {
    world::Entity* e = m_host.world ? m_host.world->Get(l.entity) : nullptr;
    if (!e) return;
    const V3 pos = col(l.aim, 3);
    const V3 want = l.state != 0 ? l.alertAim : l.splinePos;
    V3 z = sub(want, pos);
    const float d2 = dot(z, z);
    if (d2 >= 1e-5f) {
        const float inv = 1.0f / std::sqrt(d2);
        z = {z[0] * inv, z[1] * inv, z[2] * inv};
    } else {
        z = col(l.aim, 2);
    }
    V3 x = cross({0, 1, 0}, z);
    const float xl = std::sqrt(dot(x, x));
    if (xl > 0) x = {x[0] / xl, x[1] / xl, x[2] / xl};
    V3 y = cross(z, x);
    if (dot(x, col(l.aim, 0)) <= 0) x = {-x[0], -x[1], -x[2]}, y = {-y[0], -y[1], -y[2]};
    setCol(l.aim, 0, x), setCol(l.aim, 1, y), setCol(l.aim, 2, z);
    l.posed = true;
    if (l.jointBone >= 0 || l.yawBone >= 0) {
        if (!e->postPose) {
            Light* lp = &l;
            e->postPose = [this, lp](world::Entity& en) { postPose(*lp, en); };
        }
        return;
    }
    // (FUN_001d0640: the prefab parts' matrices)
    const world::Mat4 inv = e->world.inverseAffine();
    const agl::Level* L = m_host.world->Render();
    auto place = [&](uint32_t part, const world::Mat4& m) {
        if (!part || !L) return;
        for (world::Part& p : e->parts)
            if (p.instance >= 0 && p.emitter < 0 && p.light < 0 && L->instances[size_t(p.instance)].nameHash == part) p.local = inv * m;
    };
    place(l.jointPart, l.aim);
    if (l.yawPart) place(l.yawPart, yawMatrix(l));
}

world::Mat4 SentryLights::yawMatrix(const Light& l) const {
    // FUN_001d09b8: z the aim's z on the ground plane at the rest's height component, y the rest's, x = y x z
    world::Mat4 m;
    V3 z{l.aim.at(0, 2), l.yawRest.at(1, 2), l.aim.at(2, 2)};
    const float d2 = dot(z, z);
    if (d2 > 1e-5f) {
        const float inv = 1.0f / std::sqrt(d2);
        z = {z[0] * inv, z[1] * inv, z[2] * inv};
    } else {
        z = col(l.yawRest, 2);
    }
    const V3 y = col(l.yawRest, 1);
    V3 x = cross(y, z);
    const float xl = std::sqrt(dot(x, x));
    if (xl > 0) x = {x[0] / xl, x[1] / xl, x[2] / xl};
    setCol(m, 0, x), setCol(m, 1, y), setCol(m, 2, z), setCol(m, 3, col(l.yawRest, 3));
    return m;
}

// the skeleton's post-pose callback (FUN_001d3944 -> FUN_001d3810 -> FUN_001d3520): the joint's (and yaw's) model
// transform set from the world matrix; the bones under them follow with their own local transforms
void SentryLights::postPose(const Light& l, world::Entity& e) {
    if (!l.posed || !e.skeleton) return;
    const std::vector<world::Mat4> before = e.model;
    std::vector<char> moved(e.model.size(), 0);
    const world::Mat4 inv = e.world.inverseAffine();
    auto set = [&](int bone, const world::Mat4& m) {
        if (bone < 0 || size_t(bone) >= e.model.size()) return;
        e.model[size_t(bone)] = inv * m;
        moved[size_t(bone)] = 1;
    };
    set(l.jointBone, l.aim);
    if (l.yawBone >= 0) set(l.yawBone, yawMatrix(l));
    for (size_t i = 0; i < e.model.size(); ++i) {
        const int p = i < e.skeleton->parents.size() ? e.skeleton->parents[i] : -1;
        if (p < 0 || size_t(p) >= i || !moved[size_t(p)] || moved[i]) continue;
        e.model[i] = e.model[size_t(p)] * (before[size_t(p)].inverseAffine() * before[i]);
        moved[i] = 1;
    }
}

// the gun (FUN_00296328 / FUN_00295268)
void SentryLights::updateWeapon(Light& l, float dt, const Target& player) {
    if (!l.weapon) return;
    l.timer = std::clamp(l.timer + dt, 0.0f, l.interval);
    if (!l.fireRequest || l.interval <= 0 || l.timer < l.interval) return;
    l.timer = 0;
    l.fireRequest = false;
    l.interval = l.weapon->minInterval + (l.weapon->maxInterval - l.weapon->minInterval) * (m_host.unit ? m_host.unit() : 0.0f);
    const world::Entity* e = m_host.world ? m_host.world->Get(l.entity) : nullptr;
    if (!e) return;
    if (!l.weapon->muzzle.empty() && m_host.script) m_host.script(l.weapon->muzzle, l.entity);
    // from the gun part (+ its offset in the part's frame) towards the target's aim point (vf 0x11c), else along the
    // gun's z
    int gunBone = -1;
    const uint32_t gunHash = ape::HashName(l.weapon->gunPart);
    if (e->skeleton)
        for (size_t b = 0; b < e->skeleton->bones.size(); ++b)
            if (ape::HashName(world::UnqualifiedBoneName(e->skeleton->bones[b])) == gunHash) gunBone = int(b);
    bool found = false;
    const world::Mat4 gun = partWorld(*e, gunBone, gunHash, &found);
    const V3 from = gun.point({l.weapon->offset[0], l.weapon->offset[1], l.weapon->offset[2]});
    V3 dir = col(gun, 2);
    if (l.hasTarget && player.active && player.entity == l.targetEntity) dir = sub({player.aim[0], player.aim[1], player.aim[2]}, from);
    if (m_host.fire && !l.weapon->projectile.empty()) m_host.fire(l.weapon->projectile, from.data(), dir.data(), l.weapon->speed);
    trace("sentry %s fires %s (%.2f %.2f %.2f)", l.name.c_str(), l.weapon->projectile.c_str(), from[0], from[1], from[2]);
}

void SentryLights::Update(float dt, const Target& player, bool spot) {
    static const bool dbg = std::getenv("SLY4_SENTRY_TRACE") != nullptr;
    for (const auto& lp : m_lights) {
        Light& l = *lp;
        world::Entity* e = m_host.world ? m_host.world->Get(l.entity) : nullptr;
        if (!e) continue;
        // ---- FUN_001d2370
        if (l.locked) continue;
        if (!l.initDone) {
            l.initDone = true;
            if (!l.trigger.empty()) {
                l.triggerState = m_host.occupied && m_host.occupied(l.trigger);
                enable(l, l.triggerState);
            }
        }
        if (!l.trigger.empty()) {
            const bool was = l.triggerState;
            l.triggerState = m_host.occupied && m_host.occupied(l.trigger);
            if (!was && l.triggerState) enable(l, true), reset(l);
            else if (was && !l.triggerState) enable(l, false), reset(l);
        }
        bool doPose = l.jointBone >= 0 || l.yawBone >= 0;
        if (l.hasSpline && l.enabled) {
            const Aim& at = l.aims[size_t(l.idx)];
            float speed = 0;
            if (l.wait > 0) {
                l.wait -= dt;
                if (l.wait < 0) l.wait = 0;
            } else {
                speed = (l.reversed ? (l.univRevSpeed > 0 ? l.univRevSpeed : at.revSpeed) : (l.univFwdSpeed > 0 ? l.univFwdSpeed : at.fwdSpeed)) * l.dir;
            }
            if (l.speed == 0 && speed != 0) {
                if (m_host.lifetime) m_host.lifetime(l.entity, "onStartSentryLightMove");
            } else if (l.speed != 0 && speed == 0) {
                if (m_host.lifetime) m_host.lifetime(l.entity, "onStartSentryLightIdle");
            }
            l.speed = speed;
            if (speed != 0) {
                l.u = std::clamp(l.u + speed * dt, 0.0f, 1.0f);
                doPose = true;
            }
            if (l.wait <= 0) {
                const float p = l.aims[size_t(l.idx)].param;
                if ((l.u == p || (l.dir > 0 && p < l.u) || (l.dir < 0 && l.u < p)) && advance(l, false)) doPose = true;
            }
        }
        if (doPose && l.hasSpline) {
            l.splinePos = l.spline.Sample(l.u);
            pose(l);
        }
        if (dbg && l.hasSpline)
            trace("sentry %s t: st %d idx %d spd %+.2f wait %.3f u %.4f", l.name.c_str(), l.state, l.idx, l.speed, l.wait, l.u);
        // ---- FUN_001d2728
        if (l.enabled && !l.locked) {
            if (l.state == 0) {
                if (spot && player.active && m_host.lights && m_host.lights->Sees(l.entity, player.feet, player.radius, player.height)) {
                    l.state = 1;
                    l.targetEntity = player.entity;
                    l.origin = l.alertAim = l.splinePos;
                    l.targetPoint = {player.feet[0], l.origin[1], player.feet[2]};
                    if (l.weapon) l.hasTarget = true;
                    m_host.lights->SetAlert(l.entity, true);
                    if (m_host.lifetime) m_host.lifetime(l.entity, "onAlertStart");
                    trace("sentry %s spotted the player (%.2f %.2f %.2f)", l.name.c_str(), player.feet[0], player.feet[1], player.feet[2]);
                }
            } else if (l.state == 1) {
                const bool still = player.active && player.entity == l.targetEntity &&
                                   std::hypot(l.alertAim[0] - l.origin[0], l.alertAim[2] - l.origin[2]) <= m_host.followDistMax;
                if (still) {
                    l.targetPoint = {player.feet[0], l.origin[1], player.feet[2]};
                    V3 d = sub(l.targetPoint, l.alertAim);
                    float len = std::sqrt(dot(d, d));
                    if (len > 1e-5f) d = {d[0] / len, d[1] / len, d[2] / len};
                    const float step = std::min(len, m_host.onTargetSpeed * dt);
                    for (int k = 0; k < 3; ++k) l.alertAim[size_t(k)] += d[size_t(k)] * step;
                    if (l.weapon) l.fireRequest = true;
                } else {
                    l.state = 2;
                    weaponStop(l);
                    if (m_host.lights) m_host.lights->SetAlert(l.entity, false);
                    if (m_host.lifetime) m_host.lifetime(l.entity, "onAlertEnd");
                    trace("sentry %s lost the player", l.name.c_str());
                }
            } else if (l.state == 2) {
                l.targetPoint = l.splinePos;
                V3 d = sub(l.splinePos, l.alertAim);
                const float len = std::sqrt(dot(d, d));
                if (len > 1e-5f) d = {d[0] / len, d[1] / len, d[2] / len};
                const float step = m_host.cooldownSpeed * dt;
                if (step < len) {
                    for (int k = 0; k < 3; ++k) l.alertAim[size_t(k)] += d[size_t(k)] * step;
                } else {
                    weaponStop(l);
                    if (m_host.lights) m_host.lights->SetAlert(l.entity, false);
                    l.origin = l.alertAim = l.targetPoint = {0, 0, 0};
                    l.targetEntity = -1;
                    l.state = 0;
                }
            }
        }
        updateWeapon(l, dt, player);
    }
}

}  // namespace cane::sly4
