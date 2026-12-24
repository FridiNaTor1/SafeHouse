// The in-game world: the level, entity definitions, entities, the camera (world.h, notes/WORLD.md).
#include "world.h"
#include "hud3d.h"
#include "procanim.h"

#include <algorithm>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../agl/agl_internal.h"
#include "../ape/core.h"
#include "../ape/rng.h"
#include "../ape/tune.h"
#include "../game/alterego.h"
#include "../game/game.h"
#include "../middleware/sound.h"
#if BENTLEY_PHYSICS
#include "bphys.h"
#include "bphys_native.h"
#endif
#include "../ape/ape.h"

namespace world {

struct Entity::PrefabMotion {
    std::vector<agl::ProcAnim> parts;
};

Entity::Entity() = default;
Entity::~Entity() = default;

// ---------------------------------------------------------------- maths
Mat4 FromTransform(const hp::Transform& t) {
    Mat4 m;
    m.m = t.matrix();
    return m;
}
Mat4 FromQs(const Qs& q) {
    const float x = q.r[0], y = q.r[1], z = q.r[2], w = q.r[3];
    Mat4 m;
    m.m = {(1 - 2 * (y * y + z * z)) * q.s[0], (2 * (x * y + z * w)) * q.s[0], (2 * (x * z - y * w)) * q.s[0], 0,
           (2 * (x * y - z * w)) * q.s[1], (1 - 2 * (x * x + z * z)) * q.s[1], (2 * (y * z + x * w)) * q.s[1], 0,
           (2 * (x * z + y * w)) * q.s[2], (2 * (y * z - x * w)) * q.s[2], (1 - 2 * (x * x + y * y)) * q.s[2], 0,
           q.t[0], q.t[1], q.t[2], 1};
    return m;
}
Mat4 Translate(const Vec3& p) {
    Mat4 m;
    m.at(0, 3) = p[0], m.at(1, 3) = p[1], m.at(2, 3) = p[2];
    return m;
}
Mat4 RotateY(float a) {
    Mat4 m;
    const float c = std::cos(a), s = std::sin(a);
    m.at(0, 0) = c, m.at(0, 2) = s, m.at(2, 0) = -s, m.at(2, 2) = c;
    return m;
}
namespace {
// vectors (the ProcAnim setup)
Vec3 v3sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 v3add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 v3mul(const Vec3& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float v3dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float v3len(const Vec3& a) { return std::sqrt(v3dot(a, a)); }
} // namespace

namespace {
Vec3 col(const Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }
Vec3 mul(const Vec3& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 norm(const Vec3& a) {
    const float l = std::sqrt(dot(a, a));
    return l > 0 ? mul(a, 1 / l) : Vec3{0, 0, 0};
}
// rotation part as a quaternion (for the camera's ease)
std::array<float, 4> quatOf(const Mat4& m) {
    const float t = m.at(0, 0) + m.at(1, 1) + m.at(2, 2);
    std::array<float, 4> q;
    if (t > 0) {
        const float s = std::sqrt(t + 1) * 2;
        q = {(m.at(2, 1) - m.at(1, 2)) / s, (m.at(0, 2) - m.at(2, 0)) / s, (m.at(1, 0) - m.at(0, 1)) / s, s / 4};
    } else if (m.at(0, 0) > m.at(1, 1) && m.at(0, 0) > m.at(2, 2)) {
        const float s = std::sqrt(1 + m.at(0, 0) - m.at(1, 1) - m.at(2, 2)) * 2;
        q = {s / 4, (m.at(0, 1) + m.at(1, 0)) / s, (m.at(0, 2) + m.at(2, 0)) / s, (m.at(2, 1) - m.at(1, 2)) / s};
    } else if (m.at(1, 1) > m.at(2, 2)) {
        const float s = std::sqrt(1 + m.at(1, 1) - m.at(0, 0) - m.at(2, 2)) * 2;
        q = {(m.at(0, 1) + m.at(1, 0)) / s, s / 4, (m.at(1, 2) + m.at(2, 1)) / s, (m.at(0, 2) - m.at(2, 0)) / s};
    } else {
        const float s = std::sqrt(1 + m.at(2, 2) - m.at(0, 0) - m.at(1, 1)) * 2;
        q = {(m.at(0, 2) + m.at(2, 0)) / s, (m.at(1, 2) + m.at(2, 1)) / s, s / 4, (m.at(1, 0) - m.at(0, 1)) / s};
    }
    return q;
}
Mat4 blendCamera(const Mat4& a, const Mat4& b, float k) {
    Qs qa, qb;
    qa.r = quatOf(a), qb.r = quatOf(b);
    qa.t = col(a, 3), qb.t = col(b, 3);
    return FromQs(Lerp(qa, qb, k));
}
float smooth(float k) { return k * k * (3 - 2 * k); }
std::string attr(const ape::XmbNode& n, const char* a) {
    // "h_XXXXXXXX": an attribute whose name is not known, by its hash
    const char* s = std::strncmp(a, "h_", 2) == 0 && std::strlen(a) == 10 ? n.GetString(uint32_t(std::strtoul(a + 2, nullptr, 16))) : n.GetString(a);
    return s ? s : "";
}

// agl::SetBones (hp-render2: an instance's skinning palette) when the render layer has it: found by argument-dependent
// lookup on agl::Level at instantiation, so this compiles before and after it lands (until then: the bind pose)
template <class L>
auto setBonesImpl(L& level, int instance, const float* rows, int count, int) -> decltype(SetBones(level, instance, rows, count), bool()) {
    return SetBones(level, instance, rows, count);
}
template <class L>
bool setBonesImpl(L&, int, const float*, int, long) {
    return false;
}
} // namespace

// ---------------------------------------------------------------- the level's settings
namespace {
// Levels.xmb <Level Name>'s blocks (the LevelData.Level.* callbacks: 0x3b8840 Bloom, 0x3b8f60 Shadow, Camera ...)
// -> agl::LevelSettings (RENDER.md "Post", "Shadows")
agl::LevelSettings readLevelSettings(const ape::ApeLevelDef& def) {
    agl::LevelSettings out;
    ape::XmbDoc doc("Scripts/Levels/" + def.path + "/Levels.xml");
    if (!doc.Load()) return out;
    const uint32_t want = ape::HashName(def.name);
    auto f = [](const ape::XmbNode& n, const char* a, float d) {
        float v = d;
        n.GetFloat(ape::HashName(a), &v, d);
        return v;
    };
    auto colour = [](const ape::XmbNode& n, const char* a, float* rgb) {
        uint8_t c[4];
        const uint8_t d[4] = {uint8_t(rgb[0] * 255), uint8_t(rgb[1] * 255), uint8_t(rgb[2] * 255), 0};
        if (n.GetColour(ape::HashName(a), c, d) == 0)
            for (int k = 0; k < 3; ++k) rgb[k] = float(c[k]) / 255.0f;
    };
    {
        // LevelParams' h_b6bfa0be (FUN_0034fc3c: GameApp +0x128764 +0x541f8 bit 5, DAT_00ed585a): the additive mask
        ape::XmbDoc lp("Scripts/Levels/" + def.path + "/LevelParams.xml");
        if (lp.Load())
            for (uint32_t r = 0; r < lp.RootCount(); ++r) {
                bool on = false;
                lp.Root(r).GetBool(0xb6bfa0beu, &on, false);
                out.additiveMask = out.additiveMask || on;
            }
    }
    // the shadow-map light's cascades: the hub only (RSX captures: FrontEnd's every frame has them, the minigames' none;
    // RENDER.md "Shadows")
    out.shadow.map = want == ape::HashName("FrontEnd");
    for (uint32_t r = 0; r < doc.RootCount(); ++r)
        for (ape::XmbNode lv = doc.Root(r).FirstChild(); lv; lv = lv.NextSibling()) {
            const char* name = lv.GetString("Name");
            if (!name || ape::HashName(name) != want) continue;
            for (ape::XmbNode e = lv.FirstChild(); e; e = e.NextSibling()) {
                const uint32_t t = e.NameHash();
                const bool on = f(e, "Enable", 0) != 0;
                if (t == ape::HashName("Bloom")) {
                    out.bloom.enable = on, out.bloom.intensity = f(e, "intensity", 1);
                    colour(e, "threshold", out.bloom.threshold);
                } else if (t == ape::HashName("Dof")) {
                    out.dof.enable = on, out.dof.passes = int(f(e, "numberOfPasses", 4)), out.dof.start = f(e, "startingDistance", 30);
                    out.dof.range = f(e, "range", out.dof.range), out.dof.intensity = f(e, "intensity", out.dof.intensity);
                } else if (t == ape::HashName("Desaturation")) {
                    out.desaturation.enable = on, out.desaturation.intensity = f(e, "intensity", 0);
                    colour(e, "tint", out.desaturation.tint);
                } else if (t == ape::HashName("RadialBlur")) {
                    out.radialBlur.enable = on, out.radialBlur.times = int(f(e, "Times", 3));
                    out.radialBlur.alphaStart = f(e, "alphaStart", 0.9f), out.radialBlur.uvIncrement = f(e, "UVIncrement", 0.01f);
                } else if (t == ape::HashName("Blur")) {
                    out.blur.enable = on, out.blur.passes = int(f(e, "numberOfPasses", 4)), out.blur.intensity = f(e, "intensity", 1);
                } else if (t == ape::HashName("WarpScreen")) {
                    auto& w = out.warp;
                    w.enable = on, w.gridX = int(f(e, "gridDimX", 8)), w.gridY = int(f(e, "gridDimY", 8));
                    w.ampX = f(e, "amplitudeX", 0.03f), w.ampY = f(e, "amplitudeY", 0.03f), w.freqX = f(e, "frequencyX", 0.8f), w.freqY = f(e, "frequencyY", 0.8f);
                    colour(e, "tint", w.tint);
                } else if (t == ape::HashName("Shadow")) {
                    auto& sh = out.shadow;
                    // (the volume settings are kept for reference: the original draws no StencilShadow; RENDER.md "Shadows")
                    sh.enable = true, sh.farZCull = f(e, "farZCull", 10), sh.angleDeviation = f(e, "angle_deviation", 0);
                    const char* a = e.GetString("algorithm");
                    sh.algorithm = a && ape::HashName(a) == ape::HashName("ZPass") ? 0 : 1;
                    float v[3] = {0, -1, 0};
                    const float d[3] = {0, -1, 0};
                    e.GetVec3(ape::HashName("vector"), v, d);
                    for (int k = 0; k < 3; ++k) sh.vector[k] = v[k];
                } else if (t == ape::HashName("Camera")) {
                    out.hasCamera = true, out.fov = f(e, "fov", 55), out.nearZ = f(e, "nearz", 1), out.farZ = f(e, "farz", 1000);
                    colour(e, "color", out.clear);   // the frame's clear colour (RENDER.md "Scene layers": the RSX clears to it)
                } else if (t == ape::HashName("Texture")) {
                    out.textureGamma = f(e, "Gamma", 2.0f);
                }
            }
        }
    return out;
}
} // namespace

// ---------------------------------------------------------------- the world
World::World() = default;
World::~World() = default;

World& Current() {
    static World w;
    return w;
}

const hp::Level& World::Scene() const {
    static const hp::Level empty;
    return m_level ? m_level->draw.level : empty;
}

void World::Unload() {
    onEntityRemoved = nullptr;
    stopAmbient();
    m_ambient.clear();
    for (const HudMarker& marker : m_hudMarkers) game::Hud_RemoveClone(marker.name);
    m_hudMarkers.clear();
    for (auto& e : m_entities) {
        if (e->lifetime) game::Director_Stop(e->lifetime);
        StopEntitySounds(*e);
    }
    m_entities.clear();
    m_defs.clear();
    m_animSets.clear();
    m_instanceByHash.clear();
    m_spawnCount.clear();
    m_freeInstances.clear();
    m_freeEmitters.clear();
    m_freeLights.clear();
    m_placedTemplates.clear();
    m_cloneTemplate.clear();
    m_geomDefs.clear();
    m_templates.clear();
    m_anims.Clear();
    m_level.reset();
    m_camera = CameraRig{};
    m_name.clear();
}

bool World::LoadHudSource(const ape::ApeLevel& level) {
    Unload();
    agl::LoadOptions options;
    options.entityOwned = true;
    const auto rng = ape::GameRng();
    m_level = agl::LoadLevel(level, options, nullptr);
    ape::GameRng() = rng;
    if (!m_level) return false;
    m_anims.Index(m_level->cooked);
    for (size_t i = 0; i < m_level->instances.size(); ++i) {
        auto& instance = m_level->instances[i];
        instance.visible = false;
        m_instanceByHash.emplace(instance.nameHash, int(i));
    }
    return true;
}

bool World::Load(const ape::ApeLevel& level, const std::vector<game::LevelXmb>& xmbs, std::string* error) {
    Unload();
    agl::LoadOptions o;
    o.entityOwned = true;   // every instance, the entity-owned ones hidden below until an entity takes them
    m_level = agl::LoadLevel(level, o, error);
    // the materials' animation delays draw from the game's generator, as in the original (0x3cb7d8)
    agl::SetMaterialRandom([] { return ape::GameRng().Unit(); });
    if (!m_level) return false;
    m_name = level.def ? level.def->name : std::string();
    ape::TraceCall("World_Load", "%s", m_name.c_str());
    for (size_t i = 0; i < m_level->instances.size(); ++i) {
        agl::InstanceState& in = m_level->instances[i];
        m_instanceByHash.emplace(in.nameHash, int(i));
        // entity-owned (0x400) without 0x01 (placed): a prefab's template at its origin, hidden until an entity takes
        // it; 0x401 / 0x411 are the level's own named instances the game shows and hides (cabinets, prizes, packages)
        if ((in.flags & 0x400) && !(in.flags & 0x01)) in.visible = false;
    }
    // (a 0x401 / 0x411 instance under a parked template (an ancestor 0x400 without 0x01) is a part of that template, at
    // its parked place: Alter Ego's pickup templates STATIC_AlterEgoBomb / Health / MegaBit (0x410) parked at z 10 / 19
    // in front of the camera have their spinning parts 0x411, drawn huge near the start (an "oversized orange sprite"))
    {
        const hp::Level& S = Scene();
        int hidden = 0;
        for (agl::InstanceState& in : m_level->instances) {
            if (!in.visible || !(in.flags & 0x01) || in.sceneIndex < 0 || size_t(in.sceneIndex) >= S.instances.size()) continue;
            for (int p = S.instances[size_t(in.sceneIndex)].parent, guard = 0; p >= 0 && guard < 64; p = S.instances[size_t(p)].parent, ++guard) {
                const uint32_t f = S.instances[size_t(p)].flags;
                if ((f & 0x400) && !(f & 0x01)) {
                    in.visible = false, ++hidden;
                    if (std::getenv("BENTLEY_WORLD_TEMPLATE_DEBUG")) ape::Log("world: hidden %s under %s", in.name.c_str(), S.instances[size_t(p)].name.c_str());
                    break;
                }
            }
        }
        if (hidden) ape::Log("world: %s: %d parts of parked templates hidden", m_name.c_str(), hidden);
    }
    m_anims.Index(m_level->cooked);
    if (level.def) {
        const agl::LevelSettings ls = readLevelSettings(*level.def);
        ape::Log("world: %s: additive mask %d, post bloom %d (intensity %.2f threshold %.3f %.3f %.3f) dof %d (%.1f %.1f %.2f) desat %d (%.2f) blur %d radial %d warp %d",
                 m_name.c_str(), int(ls.additiveMask), int(ls.bloom.enable), ls.bloom.intensity, ls.bloom.threshold[0], ls.bloom.threshold[1], ls.bloom.threshold[2],
                 int(ls.dof.enable), ls.dof.start, ls.dof.range, ls.dof.intensity, int(ls.desaturation.enable), ls.desaturation.intensity,
                 int(ls.blur.enable), int(ls.radialBlur.enable), int(ls.warp.enable));
        agl::SetLevelSettings(*m_level, ls);
        if (ls.hasCamera) m_camera.fov = m_camera.animFov = ls.fov, m_camera.nearZ = ls.nearZ, m_camera.farZ = ls.farZ;
    }
    // a level with STATIC_EnvProps (the street, the arcade, ...): the level start (FUN_003ba858) then overrides the
    // Levels.xmb camera with fov 55, near 0.2, far 5000 (RPCS3: SetNear / SetFar at 0x3bb5f0 / 0x3bb600 after the
    // XMB's 1 / 180). Its projection maps depth to clip z 0..w, which the RSX clips at -w..w like GL: the same clip
    // space as a GL projection with near 0.1 (z = 1.00004 d - 0.2 both). The sky domes (~1500 m) and the far
    // skyline (the Eiffel tower ~200 m from the title camera) are inside it.
    if (m_level->env.found) m_camera.nearZ = 0.1f, m_camera.farZ = 5000.0f;

    // the definitions: Entities.xmb (<components> by name, <Defs>), AnimClip.xmb (<AnimSet>)
    static const uint32_t kDefs = ape::HashName("Defs"), kComponents = ape::HashName("components"), kAnim = ape::HashName("Anim"),
                          kComponent = ape::HashName("component"), kAnimClipData = ape::HashName("AnimClipData"),
                          kSimple = ape::HashName("AnimClipSimple"), kRandom = ape::HashName("AnimClipRandom");
    std::map<uint32_t, std::string> animComponents;   // component name -> its AnimSet
    std::map<uint32_t, ProcAnimDef> procComponents;   // component name -> its ProcAnim chain
    std::map<uint32_t, std::vector<EyeDef>> eyeComponents;   // component name -> its ProcEyes eyes
    std::map<uint32_t, HudMarkerDef> hudMarkerComponents;
    for (const game::LevelXmb& x : xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode c = ents ? ents.FirstChild(kComponents) : ape::XmbNode(); c; c = c.NextSibling(kComponents))
        {
            for (ape::XmbNode a = c.FirstChild(kAnim); a; a = a.NextSibling(kAnim))
                animComponents[ape::HashName(attr(a, "Name"))] = attr(a, "SET");
            // FUN_0022b260 reads OffscreenMarker's on-screen HUD and its initial enabled state.
            static const uint32_t kMarker = ape::HashName("OffscreenMarker");
            for (ape::XmbNode a = c.FirstChild(kMarker); a; a = a.NextSibling(kMarker)) {
                const char* hud = a.GetString(0x457d8076u);
                if (!hud || !*hud) continue;
                HudMarkerDef marker;
                marker.name = ape::HashName(attr(a, "Name"));
                marker.hud = hud;
                a.GetBool(ape::HashName("StartEnabled"), &marker.startEnabled, true);
                hudMarkerComponents[marker.name] = std::move(marker);
            }
            static const uint32_t kProcEyes = ape::HashName("ProcEyes"), kEye = ape::HashName("Eye");
            for (ape::XmbNode a = c.FirstChild(kProcEyes); a; a = a.NextSibling(kProcEyes)) {
                std::vector<EyeDef> eyes;
                bool sync = false;
                a.GetBool(0x2a9b2cb7u, &sync, false);
                for (ape::XmbNode e = a.FirstChild(kEye); e; e = e.NextSibling(kEye)) {
                    EyeDef d;
                    d.name = ape::HashName(attr(e, "Name"));
                    d.syncFirst = sync;
                    e.GetBool(ape::HashName("EnableBlink"), &d.blink, false);
                    if (d.blink) {
                        e.GetFloat(0xd9df2696u, &d.rateMin, 0), e.GetFloat(0xd9df25a8u, &d.rateMax, 0);
                        e.GetFloat(0xd211f8d0u, &d.duration, 0);
                    }
                    d.material = attr(e, "material"), d.bone = attr(e, "bone"), d.control = attr(e, "ControlBone");
                    d.lid = attr(e, "EyelidBone"), d.lidControl = attr(e, "EyelidControlBone");
                    e.GetFloat(0xc4e89aa8u, &d.pivots[0], 0.5f), e.GetFloat(0xc4e89aa9u, &d.pivots[1], 0.5f);
                    e.GetFloat(0x1b750329u, &d.pivots[2], 0.5f), e.GetFloat(0x1b75032au, &d.pivots[3], 0.5f);
                    if (!d.material.empty() && !d.bone.empty()) eyes.push_back(std::move(d));
                }
                if (!eyes.empty()) eyeComponents[ape::HashName(attr(a, "Name"))] = std::move(eyes);
            }
            static const uint32_t kProc = ape::HashName("ProcAnim"), kSegment = ape::HashName("segment");
            for (ape::XmbNode a = c.FirstChild(kProc); a; a = a.NextSibling(kProc)) {
                ProcAnimDef pd;   // (0x209678: the defaults are the constructor's)
                pd.name = attr(a, "Name");
                float v[3];
                const float tip[3] = {0, 0, 0}, grav[3] = {0, -9.81f, 0};
                a.GetVec3(0x34bf0b12u, v, tip), pd.tip = {v[0], v[1], v[2]};
                a.GetVec3(ape::HashName("gravity"), v, grav), pd.gravity = {v[0], v[1], v[2]};
                a.GetFloat(ape::HashName("Spring"), &pd.spring, 0.05f);
                a.GetFloat(ape::HashName("DampingWorld"), &pd.dampingWorld, 0.1f);
                a.GetFloat(ape::HashName("DampingLocal"), &pd.dampingLocal, 0.1f);
                a.GetFloat(ape::HashName("AngleMax"), &pd.angleMax, 30);
                float it = 2;
                a.GetFloat(ape::HashName("iterate"), &it, 2), pd.iterate = int(it) & 0xff;
                a.GetBool(ape::HashName("NegX"), &pd.negX, false);
                a.GetBool(0x724f4ddau, &pd.children, false);
                for (ape::XmbNode sg = a.FirstChild(kSegment); sg; sg = sg.NextSibling(kSegment)) pd.segments.push_back(attr(sg, "boneName"));
                if (!pd.segments.empty()) procComponents[ape::HashName(pd.name)] = std::move(pd);
            }
        }
    }
    for (const game::LevelXmb& x : xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode defs = ents ? ents.FirstChild(kDefs) : ape::XmbNode(); defs; defs = defs.NextSibling(kDefs))
            for (ape::XmbNode d = defs.FirstChild(); d; d = d.NextSibling()) {
                EntityDef def;
                def.name = attr(d, "Name");
                if (def.name.empty()) continue;
                char cls[16];
                const char* known[] = {"Character", "EntitySimple", "Trigger", "TriggerCamera", "TriggerDeath", "TriggerCrawl",
                                       "TriggerJob", "TriggerWeather", "Prop", "Vehicle", "Pickup"};
                def.cls.clear();
                for (const char* k : known)
                    if (d.NameHash() == ape::HashName(k)) def.cls = k;
                if (def.cls.empty()) std::snprintf(cls, sizeof cls, "h_%08x", d.NameHash()), def.cls = cls;
                def.objDefName = attr(d, "objDefName");
                def.objInstName = attr(d, "objInstName");
                def.skeleton = attr(d, "h_46f408db");
                def.animPrefix = attr(d, "animPrefix");
                def.lifetime = attr(d, "ScriptLifetime");
                d.GetBool(0x86fcd30du, &def.triggerOnce, false);
                def.node = d;
                for (ape::XmbNode c = d.FirstChild(kComponents); c; c = c.NextSibling(kComponents))
                    for (ape::XmbNode k = c.FirstChild(kComponent); k; k = k.NextSibling(kComponent))
                    {
                        const uint32_t component = ape::HashName(attr(k, "Name"));
                        if (auto it = animComponents.find(component); it != animComponents.end()) def.animSet = it->second;
                        if (auto it = procComponents.find(component); it != procComponents.end()) def.procAnims.push_back(it->second);
                        if (auto it = eyeComponents.find(component); it != eyeComponents.end()) def.eyes = it->second;
                        if (auto it = hudMarkerComponents.find(component); it != hudMarkerComponents.end()) def.hudMarkers.push_back(it->second);
                    }
                m_defs.emplace(ape::HashName(def.name), std::move(def));
            }
    }
    for (const game::LevelXmb& x : xmbs) {
        if (std::memcmp(x.kind, "ACLF", 4) != 0) continue;
        for (uint32_t r = 0; r < x.doc->RootCount(); ++r) {
            const ape::XmbNode root = x.doc->Root(r);
            if (!root || root.NameHash() != ape::HashName("AnimSet")) continue;
            AnimSet set;
            set.name = attr(root, "Name");
            for (ape::XmbNode data = root.FirstChild(kAnimClipData); data; data = data.NextSibling(kAnimClipData))
                for (ape::XmbNode c = data.FirstChild(); c; c = c.NextSibling()) {
                    if (c.NameHash() != kSimple && c.NameHash() != kRandom) continue;
                    AnimSetClip clip;
                    clip.name = attr(c, "Name");
                    clip.random = c.NameHash() == kRandom;
                    c.GetFloat(ape::HashName("BlendIn"), &clip.blendIn, 0);
                    c.GetBool(ape::HashName("Loop"), &clip.loop, false);
                    static const uint32_t kEvent = ape::HashName("AnimEvent"), kAnimChoice = ape::HashName("Anim"),
                                          kRandomChoice = ape::HashName("AnimRandom");
                    auto events = [&](ape::XmbNode parent, const std::string& anim) {
                        for (ape::XmbNode ev = parent.FirstChild(kEvent); ev; ev = ev.NextSibling(kEvent)) {
                            AnimSetClip::Event e;
                            ev.GetFloat(ape::HashName("percentage"), &e.percent, 0);
                            // FUN_0021f7d8 compares the event's AnimName to the active animation.
                            const std::string eventAnim = attr(ev, "AnimName");
                            e.animHash = ape::HashName(eventAnim.empty() ? anim : eventAnim);
                            e.node = ev;
                            clip.events.push_back(e);
                        }
                    };
                    events(c, std::string());
                    for (ape::XmbNode a = c.FirstChild(); a; a = a.NextSibling()) {
                        if (a.NameHash() != kAnimChoice && a.NameHash() != kRandomChoice) continue;
                        const std::string an = attr(a, "AnimName");
                        if (an.empty()) continue;
                        events(a, an);
                        int32_t w = 1;
                        a.GetInt(ape::HashName("weight"), &w, 1);
                        clip.anims.push_back({an, w});
                    }
                    set.clips.emplace(ape::HashName(clip.name), std::move(clip));
                }
            m_animSets.emplace(ape::HashName(set.name), std::move(set));
        }
    }
    loadAmbient(level);
    ape::Log("world: %s: %zu instances, %zu entity defs, %zu anim sets, %zu animations", m_name.c_str(), m_level->instances.size(), m_defs.size(),
             m_animSets.size(), m_anims.Count());
    return true;
}

const hp::Instance* World::Instance(const std::string& name) const {
    const hp::Level& S = Scene();
    const auto it = S.instanceByName.find(ape::HashName(name));
    return it == S.instanceByName.end() ? nullptr : &S.instances[size_t(it->second)];
}
Mat4 World::InstanceWorld(const hp::Instance& in) const { return FromTransform(Scene().world(in)); }
bool World::PointWorld(const std::string& name, Mat4* out) const {
    const hp::Instance* in = Instance(name);
    if (!in) return false;
    *out = InstanceWorld(*in);
    return true;
}

const EntityDef* World::Def(const std::string& name) const {
    const auto it = m_defs.find(ape::HashName(name));
    return it == m_defs.end() ? nullptr : &it->second;
}
const AnimSet* World::FindAnimSet(const std::string& name) const {
    const auto it = m_animSets.find(ape::HashName(name));
    return it == m_animSets.end() ? nullptr : &it->second;
}

// ---------------------------------------------------------------- entities
// A prefab's light (LINS under the prefab's root): the original gives every placed prefab its own light at the prefab's
// transform (RPCS3's arcade: the seven hanging lamps over the prize counter, the cabinets' screen lights, the street's
// lamp posts, each where its prefab stands; measured in the RSX capture's point-light constants, hp-render4). The
// level's own copy sits at the template's place (near the origin) and lit nothing there in the original: it is off.
// a prefab light's copy for an entity (*source: the light copied); a removed entity's copy of the same light is reused
// (every spawned prefab with a light added one for good before, and the frame's light selection walks them all)
int World::cloneLight(uint32_t nameHash, const Mat4& world, int* source) {
    agl::Level& L = *m_level;
    for (size_t k = 0; k < L.lights.size(); ++k) {
        if (L.lights[k].nameHash != nameHash) continue;
        agl::LightState l = L.lights[k];
        L.lights[k].enabled = false, L.lights[k].entityOwned = true;
        l.entityOwned = false, l.enabled = true;
        l.pos = {world.at(0, 3), world.at(1, 3), world.at(2, 3)};
        std::array<float, 3> z{world.at(0, 2), world.at(1, 2), world.at(2, 2)};
        const float n = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
        if (n > 0) l.dir = {z[0] / n, z[1] / n, z[2] / n};
        agl::InitLightFlicker(l);   // (its own flicker record: own random units and start, 0x46cac0)
        if (source) *source = int(k);
        if (auto f = m_freeLights.find(int(k)); f != m_freeLights.end() && !f->second.empty()) {
            const int slot = f->second.back();
            f->second.pop_back();
            L.lights[size_t(slot)] = l;
            return slot;
        }
        L.lights.push_back(l);
        return int(L.lights.size()) - 1;
    }
    return -1;
}

namespace {
int findBone(const hp::hk::Skeleton& skeleton, uint32_t name) {
    if (!name) return -1;
    for (size_t i = 0; i < skeleton.bones.size(); ++i)
        if (ape::HashName(skeleton.bones[i]) == name) return int(i);
    return -1;
}

void bindSkin(const hp::Level& scene, const hp::hk::Skeleton& skeleton, Part& part, uint32_t geomHash) {
    const auto geom = scene.geoms.find(geomHash);
    if (geom == scene.geoms.end()) return;
    for (const hp::Bone& bone : geom->second.bones) {
        part.skinBones.push_back(findBone(skeleton, bone.nameHash));
        part.skinInvBind.push_back(FromTransform(hp::Transform::fromBasis(bone.xBasis, bone.zBasis, bone.position, {1, 1, 1})).inverse());
    }
}

Mat4 renderTransform(const Entity& e) {
    if (!e.lockRenderY) return e.world;

    // C8dcf30::vf14 builds X = world up cross Z and Z = X cross world up,
    // then normalizes the axes before updating the geometry instance.
    const Vec3 forward = col(e.world, 2);
    const float length = std::hypot(forward[0], forward[2]);
    Mat4 upright = Translate(col(e.world, 3));
    if (length > 0) {
        const float x = forward[0] / length, z = forward[2] / length;
        upright.at(0, 0) = z;
        upright.at(2, 0) = -x;
        upright.at(0, 2) = x;
        upright.at(2, 2) = z;
    }
    return upright;
}

int prefabBone(const hp::Level& scene, const hp::hk::Skeleton& skeleton, const hp::Instance& part, int root) {
    // Rigid descendants inherit the nearest animated ancestor. Their bind transforms are already relative to the prefab root.
    const hp::Instance* node = &part;
    for (int depth = 0; depth < 64; ++depth) {
        const int explicitBone = findBone(skeleton, node->parentPartHash);
        if (explicitBone >= 0) return explicitBone;
        const int instanceBone = findBone(skeleton, node->nameHash);
        if (instanceBone >= 0) return instanceBone;
        if (node == &scene.instances[size_t(root)] || node->parent < 0) break;
        node = &scene.instances[size_t(node->parent)];
    }
    return -1;
}
} // namespace

Entity* World::Spawn(const std::string& defName, const Mat4& where, const std::string& entityName, const std::string& object) {
    if (!m_level) return nullptr;
    const EntityDef* def = Def(defName);
    if (!def) {
        ape::Log("world: no entity def %s", defName.c_str());
        return nullptr;
    }
    auto e = std::make_unique<Entity>();
    e->id = m_nextId++;
    e->def = def;
    e->object = object;
    e->base = where;
    e->world = where;
    // FUN_00084b74 loads the limit used by EntitySimple's update at 0x9c388.
    if (def->node && def->node.NameHash() == ape::HashName("EntitySimple"))
        def->node.GetFloat(ape::HashName("LifetimeMax"), &e->lifeRemaining, -1);
    if (!entityName.empty()) e->name = entityName;
    else {
        char n[16];
        std::snprintf(n, sizeof n, "_%02d", ++m_spawnCount[ape::HashName(def->name)]);
        e->name = def->name + n;
    }
    ape::TraceCall("World_Spawn", "%s %s %s", def->name.c_str(), e->name.c_str(), object.c_str());
    // the skeleton (its reference pose, model space)
    if (!def->skeleton.empty()) e->skeleton = m_anims.Skeleton(def->skeleton);
    if (e->skeleton) {
        const hp::hk::Skeleton& sk = *e->skeleton;
        e->pose = sk.reference;
        e->model.resize(sk.reference.size());
        e->invBind.resize(sk.reference.size());
        for (size_t i = 0; i < sk.reference.size(); ++i) {
            const int p = i < sk.parents.size() ? sk.parents[i] : -1;
            e->model[i] = p >= 0 && size_t(p) < i ? e->model[size_t(p)] * FromQs(sk.reference[i]) : FromQs(sk.reference[i]);
            e->invBind[i] = e->model[i].inverse();
        }
        // the chains (their segment records are made at the first update, from the animation's pose: procAnim)
        for (const ProcAnimDef& pd : def->procAnims) {
            Entity::Chain c;
            c.def = &pd;
            for (const std::string& b : pd.segments) {
                const auto it = std::find(sk.bones.begin(), sk.bones.end(), b);
                if (it == sk.bones.end()) break;
                c.bones.push_back(int(it - sk.bones.begin()));
            }
            if (c.bones.empty() || c.bones.size() != pd.segments.size()) continue;
            c.parent = size_t(c.bones[0]) < sk.parents.size() ? sk.parents[size_t(c.bones[0])] : -1;
            e->chains.push_back(std::move(c));
        }
    }
    auto boneIndex = [&](uint32_t nameHash) {
        return e->skeleton ? findBone(*e->skeleton, nameHash) : -1;
    };
    const hp::Level& S = Scene();
    auto cloneInstance = [&](int templ, const Mat4& local, int bone) {
        agl::InstanceState s = m_level->instances[size_t(templ)];
        s.flags &= ~0x400u;
        s.sceneIndex = -1;
        // (an entity is in the scene: a HUD prefab a minigame places in front of its camera itself is drawn by the
        // scene's camera, not the HUD's: renderPass 0x20 is the HUD layer's, world/hud3d.cpp)
        s.renderPass = 0;
        int slot = -1;
        if (auto f = m_freeInstances.find(templ); f != m_freeInstances.end() && !f->second.empty()) {
            slot = f->second.back();
            f->second.pop_back();
            agl::ReuseInstance(*m_level, slot, s);
        } else {
            m_level->instances.push_back(s);
            slot = int(m_level->instances.size()) - 1;
        }
        Part part;
        part.instance = slot, part.local = local, part.bone = bone, part.templ = templ;
        e->parts.push_back(std::move(part));
    };
    if (!def->objDefName.empty()) {
        // a geometry: a new instance of it (from the level's own instance of the def when there is one: its light
        // group and pass), its skinning bones from the GeomDef's BONS
        const uint32_t gh = ape::HashName(def->objDefName);
        int templ = -1;
        for (size_t i = 0; i < S.instances.size() && templ < 0; ++i)
            if (S.instances[i].defHash == gh)
                if (auto it = m_instanceByHash.find(S.instances[i].nameHash); it != m_instanceByHash.end()) templ = it->second;
        if (templ < 0) {
            // (one hidden template per geometry: every spawn placed another before)
            if (auto pt = m_placedTemplates.find(gh); pt != m_placedTemplates.end()) templ = pt->second;
            else if (agl::PlaceModel(*m_level, def->objDefName, 0, 0, 0, 0)) {
                templ = int(m_level->instances.size()) - 1;
                m_level->instances[size_t(templ)].visible = false;
                m_placedTemplates[gh] = templ;
            }
        }
        if (templ >= 0) cloneInstance(templ, Mat4{}, -1);
        if (!e->parts.empty() && e->skeleton) bindSkin(S, *e->skeleton, e->parts.back(), gh);
    } else if (!def->objInstName.empty()) {
        // a prefab: its root instance and every instance under it, relative to the root (at the origin)
        const auto rit = S.instanceByName.find(ape::HashName(def->objInstName));
        if (rit != S.instanceByName.end()) {
            const Mat4 rootInv = InstanceWorld(S.instances[size_t(rit->second)]).inverse();
            for (size_t i = 0; i < S.instances.size(); ++i) {
                int p = int(i), guard = 0;
                while (p >= 0 && p != rit->second && guard++ < 64) p = S.instances[size_t(p)].parent;
                if (p != rit->second) continue;
                const hp::Instance& in = S.instances[i];
                const Mat4 local = rootInv * InstanceWorld(in);
                const int bone = e->skeleton ? prefabBone(S, *e->skeleton, in, rit->second) : -1;
                const auto ai = m_instanceByHash.find(in.nameHash);
                if (ai != m_instanceByHash.end()) {
                    cloneInstance(ai->second, local, bone);
                    if (e->skeleton) bindSkin(S, *e->skeleton, e->parts.back(), in.defHash);
                    continue;
                }
                if (in.kind == "LINS") {   // (the prefab's light: a copy that follows the entity, applyEntity)
                    int src = -1;
                    const int li = cloneLight(in.nameHash, local, &src);
                    if (li >= 0) {
                        Part part;
                        part.local = local, part.bone = bone, part.light = li, part.lightTempl = src;
                        e->parts.push_back(std::move(part));
                    }
                    continue;
                }
                // the prefab's particle emitters (all entity-owned in the arcade): placed with the entity
                if (in.kind == "EINS")
                    for (size_t k = 0; k < m_level->emitters.size(); ++k)
                        if (m_level->emitters[k].name == in.name && m_level->emitters[k].entityOwned) {
                            agl::EmitterState em = m_level->emitters[k];
                            em.entityOwned = false;
                            // (a removed entity's emitter slot of the same source is reused: every spawned effect
                            // added one for good before, and the frame simulates them all)
                            int slot = -1;
                            if (auto f = m_freeEmitters.find(int(k)); f != m_freeEmitters.end() && !f->second.empty()) {
                                slot = f->second.back();
                                f->second.pop_back();
                                m_level->emitters[size_t(slot)] = em;
                            } else {
                                m_level->emitters.push_back(em);
                                slot = int(m_level->emitters.size()) - 1;
                            }
                            Part part;
                            part.local = local, part.bone = bone, part.emitter = slot, part.templ = int(k);
                            e->parts.push_back(std::move(part));
                            break;
                        }
            }
        }
    }
    // the eyes (ProcEyes): their bones and the part that draws each eye's material
    if (e->skeleton)
        for (const EyeDef& d : def->eyes) {
            Entity::Eye eye;
            eye.def = &d;
            const std::string* names[4] = {&d.bone, &d.control, &d.lid, &d.lidControl};
            for (int k = 0; k < 4; ++k) eye.bones[k] = boneIndex(ape::HashName(*names[k]));
            eye.material = hp::xmbHash(d.material);
            for (const Part& part : e->parts) {
                if (part.instance < 0 || eye.instance >= 0) continue;
                const agl::InstanceState& in = m_level->instances[size_t(part.instance)];
                if (in.model < 0) continue;
                for (int pi : m_level->models[size_t(in.model)].prims) {
                    const int mi = m_level->prims[size_t(pi)].material;
                    const agl::MaterialState* m = mi >= 0 ? &m_level->materials[size_t(mi)] : nullptr;
                    if (!m || !m->src || hp::xmbHash(m->src->name) != eye.material) continue;
                    eye.instance = part.instance;
                    for (size_t k = 0; k < 2 && k < m->src->extra.size(); ++k) std::memcpy(&eye.words01[k], &m->src->extra[k], 4);
                    break;
                }
            }
            if (eye.instance >= 0 && eye.bones[0] >= 0) e->eyes.push_back(eye);
        }
    if (!def->animSet.empty()) e->animSet = FindAnimSet(def->animSet);
    Entity* out = e.get();
    m_entitiesInOrder = m_entities.empty() || (m_entitiesInOrder && m_entities.back()->id < e->id);
    m_entities.push_back(std::move(e));
    addHudMarkers(*out);
    applyEntity(*out);
    // the lifetime script starts with the entity's first update (RPCS3: the arcade's entities spawn their cabinets two
    // frames after they were spawned themselves, after the control script's own spawns)
    out->lifetimePending = !def->lifetime.empty();
    return out;
}

World::Counts World::Count() const {
    Counts c;
    c.entities = m_entities.size();
    for (const auto& e : m_entities) c.parts += e->parts.size();
    c.defs = m_defs.size(), c.geomDefs = m_geomDefs.size();
    for (const auto& [k, v] : m_freeInstances) c.freeInstances += v.size();
    for (const auto& [k, v] : m_freeEmitters) c.freeEmitters += v.size();
    for (const auto& [k, v] : m_freeLights) c.freeLights += v.size();
    c.clones = m_cloneTemplate.size(), c.placedTemplates = m_placedTemplates.size(), c.spawnNames = m_spawnCount.size();
    return c;
}

Entity* World::Get(int id) {
    if (m_entitiesInOrder) {
        const auto it = std::lower_bound(m_entities.begin(), m_entities.end(), id, [](const auto& e, int i) { return e->id < i; });
        return it != m_entities.end() && (*it)->id == id ? it->get() : nullptr;
    }
    for (auto& e : m_entities)
        if (e->id == id) return e.get();
    return nullptr;
}
Entity* World::Find(const std::string& entityName) {
    const uint32_t h = ape::HashName(entityName);
    for (auto& e : m_entities)
        if (ape::HashName(e->name) == h) return e.get();
    return nullptr;
}

void World::addHudMarkers(const Entity& entity) {
    for (const HudMarkerDef& def : entity.def->hudMarkers) {
        std::string name = "OffscreenMarker_" + std::to_string(entity.id) + "_" + std::to_string(def.name);
        m_hudMarkers.push_back({entity.id, &def, std::move(name), def.startEnabled});
    }
}

bool World::EnableHudMarker(int entity, uint32_t component, bool enabled) {
    for (HudMarker& marker : m_hudMarkers) {
        if (marker.entity != entity || marker.def->name != component) continue;
        marker.enabled = enabled;
        // The component's disable callback hides the marker geometry and its text immediately.
        if (!enabled) {
            game::Hud_Hide(marker.name);
            Hud3D_HideNow(marker.name);
        }
        ape::TraceCall("World_HudMarker", "%s %s %d @%d", marker.name.c_str(), marker.def->hud.c_str(), int(enabled), ape::Frame());
        return true;
    }
    return false;
}

void World::updateHudMarkers() {
    if (m_hudMarkers.empty() || game::PauseMenu_IsOpen()) return;
    const Mat4 sceneView = m_camera.world.inverseAffine();
    const Mat4 hudEye = Hud3D_Camera(Hud3D_Aspect()).view.inverseAffine();
    const Vec3 eye = hudEye.point({0, 0, 0});
    for (const HudMarker& marker : m_hudMarkers) {
        const game::Hud* hud = game::Hud_Find(marker.name);
        if (!marker.enabled) {
            // A marker hidden by Pause can be restored by the menu after a script disables it.
            if (hud && hud->shown) {
                game::Hud_Hide(marker.name);
                Hud3D_HideNow(marker.name);
            }
            continue;
        }
        const Entity* owner = Get(marker.entity);
        if (!owner) continue;
        const Vec3 point = sceneView.point({owner->world.at(0, 3), owner->world.at(1, 3), owner->world.at(2, 3)});
        const Vec3 ray = hudEye.dir(point);
        if (std::abs(ray[2]) < 1e-6f) continue;
        // FUN_0022c070 intersects the camera-space ray with z = 0 in the HUD.
        // A point behind the scene camera keeps its original screen direction.
        const float scale = -eye[2] / ray[2];
        const float sign = point[2] > 0 ? -1.0f : 1.0f;
        const Vec3 position{sign * (eye[0] + scale * ray[0]), sign * (eye[1] + scale * ray[1]), 0};
        if (!hud) {
            if (!game::Hud_ShowClone(marker.def->hud, marker.name, {})) continue;
        } else if (!hud->shown) {
            game::Hud_Show(marker.name);
        }
        Hud3D_SetPosition(marker.name, position);
    }
}

void World::Remove(int id) {
    for (size_t i = 0; i < m_entities.size(); ++i)
        if (m_entities[i]->id == id) {
            for (const Part& p : m_entities[i]->parts) {
                if (p.instance >= 0) m_level->instances[size_t(p.instance)].visible = false;
                if (p.instance >= 0 && p.templ >= 0) m_freeInstances[p.templ].push_back(p.instance);
                if (p.emitter >= 0) {
                    agl::EmitterState& em = m_level->emitters[size_t(p.emitter)];
                    em.visible = false;
                    em.particles.clear();
                    if (p.templ >= 0) m_freeEmitters[p.templ].push_back(p.emitter);
                }
                if (p.light >= 0) {
                    m_level->lights[size_t(p.light)].enabled = false;
                    if (p.lightTempl >= 0) m_freeLights[p.lightTempl].push_back(p.light);
                }
            }
            if (m_entities[i]->lifetime) game::Director_Stop(m_entities[i]->lifetime);
            StopEntitySounds(*m_entities[i]);
            m_hudMarkers.erase(std::remove_if(m_hudMarkers.begin(), m_hudMarkers.end(), [id](const HudMarker& marker) {
                if (marker.entity != id) return false;
                game::Hud_RemoveClone(marker.name);
                return true;
            }), m_hudMarkers.end());
            m_entities.erase(m_entities.begin() + ptrdiff_t(i));
            if (onEntityRemoved) onEntityRemoved(id);
            return;
        }
}
bool World::SwapGeometry(Entity& e, uint32_t geomDef) {
    if (!m_level) return false;
    const auto model = m_level->modelByGeom.find(geomDef);
    if (model == m_level->modelByGeom.end()) return false;
    for (const Part& p : e.parts) {
        if (p.instance < 0) continue;
        agl::InstanceState& in = m_level->instances[size_t(p.instance)];
        in.model = model->second;
        in.pvsKnown = false;
        return true;
    }
    return false;
}
void World::SetVisible(Entity& e, bool visible, bool propagateChildren) {
    e.visible = visible;
    applyEntity(e);
    if (!propagateChildren) return;

    std::vector<int> parents{e.id};
    for (size_t i = 0; i < parents.size(); ++i) {
        for (const auto& child : m_entities) {
            if (child->attachTo != parents[i] || std::find(parents.begin(), parents.end(), child->id) != parents.end()) continue;
            SetVisible(*child, visible);
            parents.push_back(child->id);
        }
    }
}
void World::SetTransform(Entity& e, const Mat4& where) {
    e.base = where;
    if (e.player.clip && e.player.extractMotion) e.motionStart = e.player.clip->Motion(e.player.time);
    applyEntity(e);
}
Entity* World::SpawnGeom(const std::string& geomName, const Mat4& where, const std::string& object) {
    const EntityDef* def = Def(geomName);
    if (!def) {
        for (const auto& d : m_geomDefs)
            if (d->name == geomName) def = d.get();
        if (!def) {
            auto d = std::make_unique<EntityDef>();
            d->name = geomName, d->cls = "Geom", d->objDefName = geomName;
            // a prefab root of that name (STATIC_* instances with children) rather than a lone geometry
            if (Instance(geomName)) d->objInstName = geomName, d->objDefName.clear();
            def = d.get();
            m_defs.emplace(ape::HashName(geomName), *d);
            m_geomDefs.push_back(std::move(d));
            def = Def(geomName);
        }
    }
    return def ? Spawn(def->name, where, std::string(), object) : nullptr;
}
Entity* World::Adopt(const std::string& instanceName, const std::string& defName) {
    if (!m_level) return nullptr;
    const hp::Level& S = Scene();
    const auto rit = S.instanceByName.find(ape::HashName(instanceName));
    if (rit == S.instanceByName.end()) return nullptr;
    auto e = std::make_unique<Entity>();
    e->id = m_nextId++;
    e->def = Def(defName);
    if (!e->def) {
        auto d = std::make_unique<EntityDef>();
        d->name = defName.empty() ? instanceName : defName, d->cls = "Adopted";
        m_geomDefs.push_back(std::move(d));
        e->def = m_geomDefs.back().get();
    }
    e->name = instanceName;
    const Mat4 root = InstanceWorld(S.instances[size_t(rit->second)]);
    e->base = e->world = root;
    const Mat4 rootInv = root.inverse();
    // the def's skeleton (h_46f408db), as Spawn's: an adopted iProp animates too (Spark Runner's moving boards:
    // SlidingPlatformB_SKEL's STATIC_SlidingPlatformBBoard slides in its lifetime's SlidingPlatformB_A_to_B); its parts
    // hang on the bone of their parentPartHash, else on the bone named like the part (the template's instance)
    if (!e->def->skeleton.empty()) e->skeleton = m_anims.Skeleton(e->def->skeleton);
    if (e->skeleton) {
        const hp::hk::Skeleton& sk = *e->skeleton;
        e->pose = sk.reference;
        e->model.resize(sk.reference.size());
        e->invBind.resize(sk.reference.size());
        for (size_t i = 0; i < sk.reference.size(); ++i) {
            const int p = i < sk.parents.size() ? sk.parents[i] : -1;
            e->model[i] = p >= 0 && size_t(p) < i ? e->model[size_t(p)] * FromQs(sk.reference[i]) : FromQs(sk.reference[i]);
            e->invBind[i] = e->model[i].inverse();
        }
    }
    const size_t firstPart = e->parts.size();
    std::vector<const hp::Instance*> partInst;   // (each part's scene instance: its bone below)
    for (size_t i = 0; i < S.instances.size(); ++i) {
        int p = int(i), guard = 0;
        while (p >= 0 && p != rit->second && guard++ < 64) p = S.instances[size_t(p)].parent;
        if (p != rit->second) continue;
        const hp::Instance& in = S.instances[i];
        const Mat4 local = rootInv * InstanceWorld(in);
        if (const auto ai = m_instanceByHash.find(in.nameHash); ai != m_instanceByHash.end()) {
            Part part;
            part.instance = ai->second, part.local = local;
            m_level->instances[size_t(ai->second)].flags &= ~0x400u;
            e->parts.push_back(std::move(part));
            partInst.push_back(&in);
        } else if (in.kind == "LINS") {
            int src = -1;
            const int li = cloneLight(in.nameHash, root * local, &src);
            if (li >= 0) {
                Part part;
                part.local = local, part.light = li, part.lightTempl = src;
                e->parts.push_back(std::move(part));
                partInst.push_back(&in);
            }
        } else if (in.kind == "EINS") {
            for (size_t k = 0; k < m_level->emitters.size(); ++k)
                if (m_level->emitters[k].name == in.name) {
                    m_level->emitters[k].entityOwned = false;
                    Part part;
                    part.local = local, part.emitter = int(k);
                    // (under a geometry part of this entity with its own motion: placed by that part)
                    for (size_t q = firstPart; q < e->parts.size(); ++q)
                        if (e->parts[q].instance >= 0 && in.parent >= 0 && partInst[q - firstPart] == &S.instances[size_t(in.parent)]) {
                            part.parentPart = int(q);
                            part.local = InstanceWorld(S.instances[size_t(in.parent)]).inverse() * InstanceWorld(in);
                            break;
                        }
                    e->parts.push_back(std::move(part));
                    partInst.push_back(&in);
                    break;
                }
        }
    }
    // an iProp placed by a geometry instance of its prefab's root: the template's parts too (the generators' glows)
    findTemplates();
    const size_t placedParts = partInst.size();
    int templateRoot = -1;
    if (const auto t = m_templates.find(S.instances[size_t(rit->second)].defHash); t != m_templates.end() && t->second != rit->second) {
        templateRoot = t->second;
        addTemplateParts(e.get(), templateRoot, S.instances[size_t(rit->second)], &partInst);
    }
    if (e->skeleton)
        for (size_t i = 0; i < partInst.size(); ++i) {
            const int sourceRoot = i < placedParts ? rit->second : templateRoot;
            Part& part = e->parts[firstPart + i];
            part.bone = prefabBone(S, *e->skeleton, *partInst[i], sourceRoot);
            if (part.instance >= 0) {
                const int model = m_level->instances[size_t(part.instance)].model;
                if (model >= 0) bindSkin(S, *e->skeleton, part, m_level->models[size_t(model)].geomHash);
            }
        }
    ape::TraceCall("World_Adopt", "%s %s", instanceName.c_str(), e->def->name.c_str());
    if (e->skeleton) {
        int bound = 0;
        for (size_t i = firstPart; i < e->parts.size(); ++i) bound += e->parts[i].bone >= 0 ? 1 : 0;
        ape::TraceCall("World_AdoptSkeleton", "%s %s bones %zu parts %zu bound %d", instanceName.c_str(), e->def->name.c_str(), e->skeleton->bones.size(),
                       e->parts.size() - firstPart, bound);
    }
    Entity* out = e.get();
    m_entitiesInOrder = m_entities.empty() || (m_entitiesInOrder && m_entities.back()->id < e->id);
    m_entities.push_back(std::move(e));
    addHudMarkers(*out);
    applyEntity(*out);
    out->lifetimePending = !out->def->lifetime.empty();
    return out;
}
std::vector<std::pair<int, int>> World::CloneTree(const std::string& rootName) {
    std::vector<std::pair<int, int>> out;
    if (!m_level) return out;
    const hp::Level& S = Scene();
    const auto rit = S.instanceByName.find(ape::HashName(rootName));
    if (rit == S.instanceByName.end()) return out;
    for (size_t i = 0; i < S.instances.size(); ++i) {
        int p = int(i), guard = 0;
        while (p >= 0 && p != rit->second && guard++ < 64) p = S.instances[size_t(p)].parent;
        if (p != rit->second) continue;
        const auto ai = m_instanceByHash.find(S.instances[i].nameHash);
        if (ai == m_instanceByHash.end()) continue;
        agl::InstanceState st = m_level->instances[size_t(ai->second)];
        st.flags &= ~0x400u;
        st.visible = false;
        st.sceneIndex = -1;
        int slot = -1;
        if (auto f = m_freeInstances.find(ai->second); f != m_freeInstances.end() && !f->second.empty()) {
            slot = f->second.back();
            f->second.pop_back();
            agl::ReuseInstance(*m_level, slot, st);
        } else {
            m_level->instances.push_back(st);
            slot = int(m_level->instances.size()) - 1;
        }
        m_cloneTemplate[slot] = ai->second;
        out.emplace_back(slot, int(i));
    }
    return out;
}
void World::ReleaseClones(const std::vector<std::pair<int, int>>& clones) {
    if (!m_level) return;
    for (const auto& [slot, scene] : clones) {
        if (slot < 0 || size_t(slot) >= m_level->instances.size()) continue;
        m_level->instances[size_t(slot)].visible = false;
        if (const auto t = m_cloneTemplate.find(slot); t != m_cloneTemplate.end()) m_freeInstances[t->second].push_back(slot);
    }
}
void World::findTemplates() {
    if (!m_templates.empty()) return;
    const hp::Level& S = Scene();
    std::vector<int> children(S.instances.size(), 0);
    for (const hp::Instance& in : S.instances)
        if (in.parent >= 0) ++children[size_t(in.parent)];
    // (also a placed root that other instances use as their definition: FrontEnd's STATIC_PARHangingLampA (flags 0x01)
    // and its bulb, glow and light, which every INST_PARHangingLampA* repeats in RPCS3's capture, hp-render4)
    std::set<uint32_t> usedAsDef;
    for (const hp::Instance& in : S.instances)
        if (in.kind == "GINS" && in.nameHash != in.defHash) usedAsDef.insert(in.defHash);
    for (size_t i = 0; i < S.instances.size(); ++i) {
        const hp::Instance& in = S.instances[i];
        if (in.parent < 0 && children[i] > 0 && ((in.flags & 0x400) || usedAsDef.count(in.nameHash))) m_templates.emplace(in.nameHash, int(i));
    }
}
void World::addTemplateParts(Entity* e, int templ, const hp::Instance& placement, std::vector<const hp::Instance*>* partInst) {
    const hp::Level& S = Scene();
    const Mat4 at = InstanceWorld(placement);
    const Mat4 rootInv = InstanceWorld(S.instances[size_t(templ)]).inverse();
    for (size_t i = 0; i < S.instances.size(); ++i) {
        if (int(i) == templ) continue;
        int p = int(i), guard = 0;
        while (p >= 0 && p != templ && guard++ < 64) p = S.instances[size_t(p)].parent;
        if (p != templ) continue;
        const hp::Instance& in = S.instances[i];
        if (in.kind == "EINS") {
            if (e || !(placement.flags & 0x01)) continue;
            // FUN_0046e870 clones the emitter. A placed root enables its children, including the flame cannon's Trail.
            auto& emitters = m_level->emitters;
            const auto source = std::find_if(emitters.begin(), emitters.end(), [i](const agl::EmitterState& em) {
                return em.sceneIndex == int(i);
            });
            if (source == emitters.end()) continue;
            agl::EmitterState copy = *source;
            copy.sceneIndex = -1;
            copy.entityOwned = false;
            copy.visible = !copy.hud;
            copy.world = at * rootInv * InstanceWorld(in);
            emitters.push_back(std::move(copy));
            continue;
        }
        if (in.kind == "LINS") {
            const Mat4 local = rootInv * InstanceWorld(in);
            int src = -1;
            const int li = cloneLight(in.nameHash, at * local, &src);
            if (e && li >= 0) {
                Part part;
                part.light = li, part.local = local, part.lightTempl = src;
                e->parts.push_back(std::move(part));
                if (partInst) partInst->push_back(&in);
            }
            continue;
        }
        const auto ai = m_instanceByHash.find(in.nameHash);
        if (ai == m_instanceByHash.end()) continue;
        const Mat4 local = rootInv * InstanceWorld(in);
        agl::InstanceState st = m_level->instances[size_t(ai->second)];
        st.flags &= ~0x400u;
        st.visible = true;
        st.world = at * local;
        m_level->instances.push_back(st);
        if (e) {
            Part part;
            part.instance = int(m_level->instances.size()) - 1, part.local = local;
            e->parts.push_back(std::move(part));
            if (partInst) partInst->push_back(&in);
        }
    }
}
int World::ExpandPrefabs(bool placedToo, const std::function<bool(const hp::Instance&)>& placedOk) {
    if (!m_level) return 0;
    findTemplates();
    const hp::Level& S = Scene();
    const size_t before = m_level->instances.size();
    if (std::getenv("BENTLEY_DBG_LINS"))
        for (const hp::Instance& in : S.instances)
            if (in.kind == "LINS") {
                std::fprintf(stderr, "LINS %s flags %x:", in.name.c_str(), in.flags);
                for (int p = in.parent, g = 0; p >= 0 && g < 10; p = S.instances[size_t(p)].parent, ++g)
                    std::fprintf(stderr, " <- %s (%x%s)", S.instances[size_t(p)].name.c_str(), S.instances[size_t(p)].flags, m_templates.count(S.instances[size_t(p)].nameHash) ? " T" : "");
                std::fprintf(stderr, "\n");
            }
    for (const hp::Instance& in : S.instances) {
        if (in.kind != "GINS" || in.nameHash == in.defHash) continue;
        if ((in.flags & 0x400) && !(placedToo && (in.flags & 0x01))) continue;
        if (placedOk && !placedOk(in)) continue;
        const auto t = m_templates.find(in.defHash);
        if (t == m_templates.end()) continue;
        addTemplateParts(nullptr, t->second, in);
    }
    ape::Log("world: %s: %zu prefab parts placed", m_name.c_str(), m_level->instances.size() - before);
    return int(m_level->instances.size() - before);
}

void World::SetCamera(const Mat4& world, float fovY) {
    m_camera.anim = AnimPlayer{};
    m_camera.stack.clear();
    m_camera.animWorld = m_camera.world = world;
    m_camera.animFov = m_camera.fov = fovY;
    m_camera.animDone = true;
}

bool World::Attach(Entity& e, Entity& target, const std::string& part, const std::string& locator, const Mat4& offset, bool translationOnly) {
    const hp::Level& S = Scene();
    auto boneByName = [&](const std::string& n) {
        if (!target.skeleton || n.empty()) return -1;
        for (size_t i = 0; i < target.skeleton->bones.size(); ++i)
            if (ape::HashName(target.skeleton->bones[i]) == ape::HashName(n)) return int(i);
        return -1;
    };
    int bone = boneByName(part);
    Mat4 local = offset;
    if (!locator.empty()) {
        // the locator: on one of the target's geometries (LCRD: quat, pos in the model's bind space, its bone)
        const uint32_t lh = ape::HashName(locator);
        const hp::Record* found = nullptr;
        for (const Part& p : target.parts) {
            if (p.instance < 0 || found) continue;
            const int mi = m_level->instances[size_t(p.instance)].model;
            if (mi < 0) continue;
            const auto g = S.geoms.find(m_level->models[size_t(mi)].geomHash);
            if (g == S.geoms.end()) continue;
            for (const hp::Record& l : g->second.locators)
                if (l.u("nameHash") == lh || ape::HashName(l.str("name")) == lh) found = &l;
        }
        if (found) {
            hp::hk::Qs q;
            const auto qv = found->v4("quat");
            q.r = {qv[0], qv[1], qv[2], qv[3]};
            q.t = found->v3("pos");
            if (bone < 0) bone = boneByName(found->str("boneName"));
            // (the locator is authored in the bone's space)
            local = FromQs(q) * offset;
        }
    }
    e.attachPart = -1;
    if (bone < 0 && !part.empty() && m_level) {
        const uint32_t ph = ape::HashName(part);
        for (size_t i = 0; i < target.parts.size(); ++i) {
            const Part& p = target.parts[i];
            if (p.instance < 0 || p.emitter >= 0 || p.light >= 0) continue;
            if (m_level->instances[size_t(p.instance)].nameHash == ph || ape::HashName(m_level->instances[size_t(p.instance)].name) == ph) {
                e.attachPart = int(i);
                break;
            }
        }
    }
    e.attachTo = target.id, e.attachBone = bone, e.attachLocal = local, e.attachTranslationOnly = translationOnly, e.attachOrient = Mat4{};
    return true;
}

void World::SetMaterialColour(const std::string& material, const uint8_t rgba[4]) {
    if (m_level) agl::SetMaterialColour(*m_level, ape::HashName(material), rgba);
}
bool World::SetPropTextureColour(uint32_t geometry, uint32_t texture, const uint8_t rgba[4]) {
    if (!m_level) return false;
    const hp::Level& scene = Scene();
    if (const auto it = scene.instanceByName.find(geometry); it != scene.instanceByName.end())
        geometry = scene.instances[size_t(it->second)].defHash;
    return agl::SetPropTextureColour(*m_level, geometry, texture, rgba);
}
void World::SetEmitRate(Entity& e, float rate) {
    for (const Part& p : e.parts)
        if (p.emitter >= 0) {
            agl::EmitterState& em = m_level->emitters[size_t(p.emitter)];
            em.rate = rate >= 0 ? rate : (em.def >= 0 ? m_level->emitterDefs[size_t(em.def)].rate : em.rate);
        }
}

void World::SetShade(Entity& e, int shade) {
    e.shade = std::clamp(shade, 0, 255);
    applyEntity(e);
}

int World::SetInstanceTreeVisible(const std::string& name, bool visible) {
    // the level's own instance by name (a placed one first) and everything parented under it
    const hp::Level& S = Scene();
    const uint32_t h = ape::HashName(name);
    int root = -1;
    for (size_t i = 0; i < S.instances.size(); ++i)
        if (S.instances[i].nameHash == h && (root < 0 || (S.instances[i].flags & 0x01))) root = int(i);
    if (root < 0) return 0;
    int n = 0;
    for (agl::InstanceState& in : m_level->instances) {
        for (int k = in.sceneIndex, guard = 0; k >= 0 && guard < 64; k = S.instances[size_t(k)].parent, ++guard)
            if (k == root) {
                in.visible = visible, ++n;
                break;
            }
    }
    return n;
}

void World::SetAlpha(Entity& e, float alpha) {
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    if (alpha == e.alpha) return;
    e.alpha = alpha;
    applyEntity(e);
}

bool World::PlayAnim(Entity& e, const std::string& clipOrAnim, float speed, float blend, EndState end, bool extractMotion, float* duration) {
    std::string anim = clipOrAnim;
    if (e.animSet)
        if (auto it = e.animSet->clips.find(ape::HashName(clipOrAnim)); it != e.animSet->clips.end() && !it->second.anims.empty()) {
            const AnimSetClip& c = it->second;
            // FUN_00381640: the weights' sum x the game RNG's [0, 1] -> the first animation whose running sum reaches it
            float total = 0;
            for (const auto& [n, w] : c.anims) total += float(w);
            const float at = c.random ? total * ape::GameRng().Unit() : 0;
            float sum = 0;
            anim = c.anims.back().first;
            for (const auto& [n, w] : c.anims) {
                sum += float(w);
                if (at <= sum) {
                    anim = n;
                    break;
                }
            }
            if (blend <= 0) blend = c.blendIn;
            if (end == EndState::Authored && c.loop) end = EndState::Loop;
        }
    const AnimClip* clip = m_anims.Find(anim);
    if (!clip) {
        ape::Log("world: %s: no animation %s", e.name.c_str(), clipOrAnim.c_str());
        return false;
    }
    e.setClip = nullptr;
    if (e.animSet) {
        if (auto it = e.animSet->clips.find(ape::HashName(clipOrAnim)); it != e.animSet->clips.end() && !it->second.events.empty())
            e.setClip = &it->second, e.setAnimHash = ape::HashName(anim);
        // an animation played by its own name (the vignettes' GamePlayAnim animation="FrontEnd_Exterior_Murray_Vignette_B"):
        // the AnimSet clip that plays it brings its AnimEvents (the vignettes' RPlaySndSFX: the cars, puddles, voices)
        if (!e.setClip)
            for (const auto& [h, c] : e.animSet->clips) {
                (void)h;
                if (c.events.empty()) continue;
                bool has = false;
                for (const auto& [n, w] : c.anims) has = has || ape::HashName(n) == ape::HashName(anim);
                if (has) {
                    e.setClip = &c, e.setAnimHash = ape::HashName(anim);
                    break;
                }
            }
    }
    e.animFresh = true;
    ape::TraceCall("World_PlayAnim", "%s %s %.3f", e.name.c_str(), clip->name.c_str(), speed);
    e.player.from = e.pose;
    e.player.Play(clip, speed, blend, end == EndState::Authored ? EndState::Hold : end, extractMotion);
    e.motionStart = clip->Motion(e.player.time);
    if (std::getenv("BENTLEY_ABS_MOTION")) {
        std::fprintf(stderr, "motion0 %s %s %.3f %.3f %.3f %.3f\n", e.name.c_str(), clip->name.c_str(), e.motionStart[0], e.motionStart[1], e.motionStart[2], e.motionStart[3]);
        if (*std::getenv("BENTLEY_ABS_MOTION") == '1') e.motionStart = {0, 0, 0, 0};
    }
    if (duration) *duration = clip->duration;
    return true;
}
void World::StopAnim(Entity& e) {
    // (h_f5c11b05 "StopAnim": the layer's animation stops; the pose stays)
    if (e.player.clip && e.player.extractMotion) {
        // keep where the root motion took it
        e.base = e.world;
        e.player.extractMotion = false;
    }
    e.player.clip = nullptr;
}

// the skeleton's model transforms from the pose, the root motion, then the chains' bones as the solver left them
void World::poseModels(Entity& e) {
    auto localPose = [&](size_t bone) {
        Mat4 local = FromQs(e.pose[bone]);
        for (const Entity::BoneRotation& adjustment : e.boneRotations) {
            if (adjustment.bone != bone) continue;
            const Vec3 pivot = col(local, 3);
            local = adjustment.rotation * local;
            for (int axis = 0; axis < 3; ++axis) local.at(axis, 3) = pivot[size_t(axis)];
            break;
        }
        return local;
    };
    if (e.skeleton)
        for (size_t i = 0; i < e.pose.size(); ++i) {
            const int p = i < e.skeleton->parents.size() ? e.skeleton->parents[i] : -1;
            const Mat4 local = localPose(i);
            e.model[i] = p >= 0 && size_t(p) < i ? e.model[size_t(p)] * local : local;
        }
    for (const Entity::Chain& c : e.chains) {
        if (!c.solved) continue;
        std::vector<char> moved(e.model.size(), 0);
        for (size_t k = 0; k < c.bones.size(); ++k) e.model[size_t(c.bones[k])] = c.out[k], moved[size_t(c.bones[k])] = 1;
        if (!c.def->children) continue;   // (the other children keep the animation's transforms)
        for (size_t i = 0; i < e.model.size(); ++i) {
            const int p = i < e.skeleton->parents.size() ? e.skeleton->parents[i] : -1;
            if (p < 0 || !moved[size_t(p)] || moved[i]) continue;
            e.model[i] = e.model[size_t(p)] * localPose(i), moved[i] = 1;
        }
    }
    // root motion (ExtractMotion: the clip's extracted reference frame moves the entity)
    e.world = e.base;
    if (e.player.clip && e.player.extractMotion) {
        const auto m = e.player.clip->Motion(e.player.time);
        e.world = e.base * Translate({m[0] - e.motionStart[0], m[1] - e.motionStart[1], m[2] - e.motionStart[2]}) * RotateY(m[3] - e.motionStart[3]);
    }
}

void World::procAnim(Entity& e, float dt) {
    for (Entity::Chain& c : e.chains) c.solved = false;
    if (!e.skeleton || dt <= 0) return;
    poseModels(e);   // (the animation's this frame)
    const Mat4 E = ProcAnimAxesNormalized(e.world);   // (the job's copy of the instance matrix, 0x4375a8)
    // the entity's velocity (vf8c), from its motion
    const Vec3 pos = {e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
    const Vec3 vel = e.hasLastPos ? v3mul(v3sub(pos, e.lastPos), 1 / dt) : Vec3{0, 0, 0};
    e.lastPos = pos, e.hasLastPos = true;
    static const float cutSpeed = 40;   // EntityComp.ProcAnim.CutSpeed (0xe052d0)
    for (Entity::Chain& c : e.chains) {
        const ProcAnimDef& d = *c.def;
        if (c.made.empty()) {
            // (the game makes them with the component, from the pose object as the entity's Anim component left it:
            // here at the first update with a clip playing, or at once when the entity has no animations)
            if (!e.player.clip && e.animSet) continue;
            ProcAnimMake(d, c, e.model, FromQs(e.pose[size_t(c.bones[0])]));
            static const bool dbg = std::getenv("BENTLEY_WORLD_PROCANIM") != nullptr;   // (the records, vs RPCS3's)
            if (dbg) {
                std::fprintf(stderr, "procanim %s %s (%08x) clip %s t %.3f:", e.name.c_str(), d.name.c_str(), ape::HashName(d.name), e.player.clip ? e.player.clip->name.c_str() : "-", e.player.time);
                for (float l : c.length) std::fprintf(stderr, " %.6f", l);
                std::fprintf(stderr, "\n");
            }
        }
        // 0x20b628: the root (the first bone's origin under its animated parent) and the point it aims away from
        const Mat4 parentModel = c.parent >= 0 ? e.model[size_t(c.parent)] : Mat4{};
        const Mat4 parentWorld = e.world * parentModel;
        const Vec3 root = parentWorld.point({c.rootLocal.at(0, 3), c.rootLocal.at(1, 3), c.rootLocal.at(2, 3)});
        const Vec3 rest = parentWorld.dir({c.rootLocal.at(0, 0), c.rootLocal.at(1, 0), c.rootLocal.at(2, 0)});
        const Vec3 aim = v3add(root, v3mul(rest, 0.1f * (d.negX ? 1.0f : -1.0f)));
        if (dt >= 1e-5f && v3len(v3sub(root, c.lastRoot)) > cutSpeed * dt) c.cut = true;
        ProcAnimStep(d, c, root, aim, vel, dt, E);   // the job (0xb78 / 0x20a180)
        ProcAnimBones(d, c, parentModel, E);
        c.solved = true;
    }
}

void World::EnablePrefabMotion(Entity& e) {
    if (!m_level || e.prefabMotion) return;
    const hp::Level& scene = Scene();
    std::map<int, const Part*> sceneParts;
    for (const Part& p : e.parts) {
        if (p.instance < 0) continue;
        const int source = p.templ >= 0 ? p.templ : p.instance;
        const int sceneIndex = m_level->instances[size_t(source)].sceneIndex;
        if (sceneIndex >= 0) sceneParts.emplace(sceneIndex, &p);
    }

    // FUN_0045ed70 registers the TAG2 channels for each placed instance.
    std::map<int, size_t> animated;
    auto motion = std::make_unique<Entity::PrefabMotion>();
    const auto start = [](agl::ProcAnim& anim) {
        for (auto& channel : anim.rot) channel.restart();
        for (auto& channel : anim.pos) channel.restart();
        anim.advance(0);
    };
    for (const auto& [index, part] : sceneParts) {
        const int source = part->templ >= 0 ? part->templ : part->instance;
        const int proc = m_level->instances[size_t(source)].procAnim;
        if (proc < 0) continue;
        agl::ProcAnim& anim = motion->parts.emplace_back(m_level->procAnims[size_t(proc)]);
        anim.instance = part->instance;
        anim.followers.clear();
        // The first registration evaluates a local pose before the entity's copy
        // is registered again by FUN_0009075c. That pose is the live motion's base.
        start(anim);
        anim.base = anim.local;
        start(anim);
        animated.emplace(index, motion->parts.size() - 1);
    }
    if (motion->parts.empty()) return;

    for (const auto& [index, part] : sceneParts) {
        int depth = 0;
        for (int parent = scene.instances[size_t(index)].parent; parent >= 0 && depth < 64; parent = scene.instances[size_t(parent)].parent, ++depth) {
            const auto found = animated.find(parent);
            if (found == animated.end()) continue;
            const Mat4 local = sceneParts.at(parent)->local.inverse() * part->local;
            motion->parts[found->second].followers.emplace_back(part->instance, local);
            break;
        }
    }
    e.prefabMotion = std::move(motion);
    applyEntity(e);
}

void World::applyEntity(Entity& e, float dt) {
    poseModels(e);
    const float shade = float(e.shade) / 255.0f;
    const Mat4 renderWorld = renderTransform(e);
    for (const Part& p : e.parts) {
        Mat4 w = renderWorld;
        if (p.bone >= 0 && size_t(p.bone) < e.model.size() && p.skinBones.empty()) w = w * e.model[size_t(p.bone)] * e.invBind[size_t(p.bone)];
        if (p.light >= 0) {
            agl::LightState& l = m_level->lights[size_t(p.light)];
            const Mat4 lw = w * p.local;
            l.pos = {lw.at(0, 3), lw.at(1, 3), lw.at(2, 3)};
            std::array<float, 3> z{lw.at(0, 2), lw.at(1, 2), lw.at(2, 2)};
            const float n = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
            if (n > 0) l.dir = {z[0] / n, z[1] / n, z[2] / n};
            l.enabled = e.visible;
            continue;
        }
        if (p.emitter >= 0) {
            agl::EmitterState& em = m_level->emitters[size_t(p.emitter)];
            em.world = w * p.local, em.visible = e.visible && e.alpha > 0;
            // (in the HUD's pass: the HUD camera's space; under a moving part: that part's instance, already placed)
            em.hud = e.hudPass;
            // (a mesh-particle emitter -- GeoParticle -- of an entity that only follows a FreezeEntity into the HUD's
            // pass is not drawn there: RPCS3 scN_rsxwin draws the muzzle rings STATICParticle_SShipMuzRingA before the
            // post chain, at one place behind the ship (they do not turn with the gun), faint (additive, a dark green
            // vertex colour) and covered by the ship over HACK COMPLETE's swirl; only the flash sprites follow the gun in
            // the HUD's pass. Ours, drawn at the turning gun 5 m from the camera, were the large green slabs)
            if (em.hud && e.hudFromAttach && em.def >= 0 && size_t(em.def) < m_level->emitterDefs.size() && m_level->emitterDefs[size_t(em.def)].objType == 1)
                em.visible = false, em.particles.clear();
            if (em.hud && !e.hudSpace) em.world = m_sceneToHud * em.world;
            if (p.parentPart >= 0 && size_t(p.parentPart) < e.parts.size() && e.parts[size_t(p.parentPart)].instance >= 0)
                em.world = m_level->instances[size_t(e.parts[size_t(p.parentPart)].instance)].world * p.local;
            static const bool dbg = std::getenv("BENTLEY_WORLD_EMITTERS") != nullptr;
            if (dbg && em.visible)
                std::fprintf(stderr, "entity emitter %s: %s bone %d entity (%.2f %.2f %.2f) local (%.2f %.2f %.2f) -> (%.2f %.2f %.2f)\n", e.def ? e.def->name.c_str() : "?",
                             em.name.c_str(), p.bone, e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3), p.local.at(0, 3), p.local.at(1, 3), p.local.at(2, 3),
                             em.world.at(0, 3), em.world.at(1, 3), em.world.at(2, 3));
            continue;
        }
        agl::InstanceState& in = m_level->instances[size_t(p.instance)];
        in.world = w * p.local;
        Mat4 motion;   // its template's procedural motion (spinning pickups, holograms: RENDER.md "Procedural motion")
        if (!e.prefabMotion) {
            if (p.templ >= 0 && agl::ProceduralMotion(*m_level, p.templ, motion)) in.world = in.world * motion;
            else if (p.ownMotion && agl::ProceduralMotion(*m_level, p.instance, motion)) in.world = in.world * motion;
        }
        in.visible = e.visible && e.alpha > 0;
        in.colour[3] = e.alpha;
        in.cubeScale[0] = in.cubeScale[1] = in.cubeScale[2] = shade;
        in.overlay = e.overlay;
        in.hudAccentLight = e.hudAccentLight;
        in.lightFromScene = e.hudPass && !e.hudSpace && e.hudSceneLit;
        if (in.lightFromScene) in.lightWorld = in.world;
        if (e.hudPass) {
            if (p.pass0 < 0) p.pass0 = in.renderPass;
            if (!e.hudSpace) in.world = m_sceneToHud * in.world;
            in.renderPass = agl::kHudRenderPass;
        } else if (p.pass0 >= 0) {
            in.renderPass = uint8_t(p.pass0), p.pass0 = -1;   // (back in the scene)
        }
    }
    if (e.prefabMotion) {
        for (agl::ProcAnim& a : e.prefabMotion->parts) {
            agl::InstanceState& in = m_level->instances[size_t(a.instance)];
            const Vec3 offset = v3sub(in.world.point({0, 0, 0}), m_level->lastEye);
            if (dt > 0 && (!m_level->eyeKnown || v3dot(offset, offset) <= a.cullDist * a.cullDist))
                a.advance(std::min(dt, 0.25f));
            in.world = in.world * a.base * a.local;
            for (const auto& [child, local] : a.followers)
                m_level->instances[size_t(child)].world = in.world * local;
        }
    }
    // the skinning palettes (3 rows x 4 per GeomDef bone)
    for (const Part& p : e.parts) {
        if (p.skinBones.empty() || p.instance < 0) continue;
        std::vector<float> rows(p.skinBones.size() * 12);
        for (size_t i = 0; i < p.skinBones.size(); ++i) {
            const int b = p.skinBones[i];
            const Mat4 m = b >= 0 ? e.model[size_t(b)] * p.skinInvBind[i] : Mat4{};
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) rows[i * 12 + size_t(r * 4 + c)] = m.at(r, c);
        }
        setBonesImpl(*m_level, p.instance, rows.data(), int(p.skinBones.size()), 0);
    }
    // the eye controller (ProcEyes, FUN_0020c4d8): the eye material's projector words from the bones' model transforms,
    // positions relative to the root bone's: words 3-5 the control bone, 6-8 the eyeball, 9-11 the eyeball's y axis
    // (the iris projector: from, to, up), 12-14 / 15-17 / 18-20 the same for the lid bones; 0-2 the iris frames, the
    // fov, the frame (1), 21-23 near 0.1, far 2, aspect 1, 24 / 25 the lids' blink offsets (the blink timer in Update),
    // 26 / 27 the lids' angles (the clips' float tracks), 28-31 the pivots (RPCS3's arcade: the same layout and values)
    for (const Entity::Eye& eye : e.eyes) {
        auto pos = [&](int b) -> std::array<float, 3> {
            if (b < 0 || size_t(b) >= e.model.size() || e.model.empty()) return {0, 0, 0};
            const Mat4& m = e.model[size_t(b)];
            const Mat4& r = e.model[0];
            return {m.at(0, 3) - r.at(0, 3), m.at(1, 3) - r.at(1, 3), m.at(2, 3) - r.at(2, 3)};
        };
        auto yAxis = [&](int b) -> std::array<float, 3> {
            if (b < 0 || size_t(b) >= e.model.size()) return {0, 1, 0};
            const Mat4& m = e.model[size_t(b)];
            return {m.at(0, 1), m.at(1, 1), m.at(2, 1)};
        };
        float w[32] = {eye.words01[0], eye.words01[1] * 3.14159265f / 180.0f, 1};   // (the fov: degrees in MTLH)
        auto put = [&](int at, const std::array<float, 3>& v) { w[at] = v[0], w[at + 1] = v[1], w[at + 2] = v[2]; };
        const int lid = eye.bones[2] >= 0 ? eye.bones[2] : eye.bones[0], lidCtl = eye.bones[3] >= 0 ? eye.bones[3] : eye.bones[1];
        put(3, pos(eye.bones[1])), put(6, pos(eye.bones[0])), put(9, yAxis(eye.bones[0]));
        put(12, pos(lidCtl)), put(15, pos(lid)), put(18, yAxis(lid));
        w[21] = 0.1f, w[22] = 2, w[23] = 1;
        w[24] = eye.words24[0], w[25] = eye.words24[1], w[26] = eye.upperAngle, w[27] = eye.lowerAngle;
        for (int k = 0; k < 4; ++k) w[28 + k] = eye.def->pivots[k];
        agl::SetMaterialWords(*m_level, eye.instance, eye.material, w, 32);
    }
}

// ---------------------------------------------------------------- the camera
bool World::PlayCamera(const std::string& anim, float speed, float blend) {
    const AnimClip* clip = m_anims.Find(anim);
    if (!clip) {
        ape::Log("world: no camera animation %s", anim.c_str());
        return false;
    }
    ape::TraceCall("World_PlayCamera", "%s %.3f (%.3f s)", clip->name.c_str(), speed, clip->duration);
    m_camera.anim.Play(clip, speed, blend, EndState::Hold, false);
    m_camera.animDone = false;
    updateCamera(0, 0, 0);
    return true;
}
void World::SetStaticCamera(const Mat4& world, float fovY) {
    m_camera.anim = AnimPlayer{};
    m_camera.stack.clear();
    m_camera.animWorld = m_camera.world = world;
    m_camera.animFov = m_camera.fov = fovY;
    m_camera.animDone = true;
}
void World::PushCamera(const CameraRig::Pushed& p, float ease) {
    m_camera.stack.push_back(p);
    m_camera.stack.back().from = m_camera.animWorld;
    m_camera.easingOut = false;
    m_camera.easeTime = std::max(0.0f, ease);
    m_camera.ease = ease > 0 ? 0.0f : 1.0f;
}
void World::PopCamera(float easeTime) {
    if (m_camera.stack.empty()) return;
    m_camera.easingOut = true;
    m_camera.easeTime = std::max(0.0f, easeTime);
    if (easeTime <= 0) m_camera.stack.pop_back(), m_camera.ease = 0, m_camera.easingOut = false;
}

void World::updateCamera(float dt, float sx, float sy) {
    CameraRig& c = m_camera;
    // the animated camera: the "Camera" bone under its export root
    if (const AnimClip* clip = c.anim.clip) {
        const bool ended = c.anim.Advance(dt);
        std::vector<Qs> tracks;
        std::vector<float> floats;
        clip->Sample(c.anim.time, tracks, &floats);
        Mat4 w;
        for (size_t i = 0; i < tracks.size(); ++i) w = w * FromQs(tracks[i]);   // (root, camera: a chain)
        c.animWorld = w;
        const float fov = clip->Float(floats, "FOV", 0);
        if (fov > 1) c.animFov = fov;
        if (ended && !c.animDone) {
            c.animDone = true;
            if (onCameraDone) onCameraDone();
        }
    }
    Mat4 out = c.animWorld;
    if (!c.stack.empty()) {
        CameraRig::Pushed& p = c.stack.back();
        const auto [orbitX, orbitY] = p.mouseOrbit.Apply(sx, sy);
        // The stick or a left-button drag turns within the authored ranges and speeds.
        p.yaw = std::clamp(p.yaw - orbitX * p.horizSpeed * dt, -p.horizRange, p.horizRange);
        // (stick up = ly 0 = sy < 0 turns the camera to look up, as RPCS3 does: routes/arcade_ceiling.json; it was inverted)
        p.pitch = std::clamp(p.pitch - orbitY * p.vertSpeed * dt, -p.vertRange, p.vertRange);
        // the shot the camera had when pushed (measured in RPCS3: Bentley's Arcade's CloseUp shot is the end of the
        // camera's clip, within 0.16 units), turned about the target: yaw about +y, pitch about the camera's x
        const float yr = p.yaw * 3.14159265f / 180, pr = p.pitch * 3.14159265f / 180;
        const Vec3 ax = norm(col(p.from, 0));
        const float pc = std::cos(pr), ps = std::sin(pr);
        Mat4 pitch;   // Rodrigues about ax
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                pitch.at(i, j) = (i == j ? pc : 0) + (1 - pc) * ax[size_t(i)] * ax[size_t(j)] +
                                 ps * (i == 0 ? (j == 1 ? -ax[2] : j == 2 ? ax[1] : 0) : i == 1 ? (j == 0 ? ax[2] : j == 2 ? -ax[0] : 0) : (j == 0 ? -ax[1] : j == 1 ? ax[0] : 0));
        const Mat4 pushed = Translate(p.target) * RotateY(yr) * pitch * Translate(mul(p.target, -1)) * p.from;
        if (c.easeTime > 0) c.ease = std::clamp(c.ease + (c.easingOut ? -dt : dt) / c.easeTime, 0.0f, 1.0f);
        else c.ease = c.easingOut ? 0.0f : 1.0f;
        out = blendCamera(c.animWorld, pushed, smooth(c.ease));
        if (c.easingOut && c.ease <= 0) c.stack.pop_back(), c.easingOut = false;
    }
    c.world = out;
    c.fov = c.animFov;
}

agl::View World::View(float aspect) const {
    agl::View v;
    v.view = m_camera.world.inverse();
    v.fovY = m_camera.fov;
    v.nearZ = m_camera.nearZ, v.farZ = m_camera.farZ;
    v.aspect = aspect;
    return v;
}

// ---------------------------------------------------------------- ambient sound / sound zone triggers
// C8dd910 (the ambient trigger, def h_e65ddb0f: Bank, sound, objPrefix): vf10 each frame: while the listener is in the
// trigger's volume (vf13c: a box shape in the body's space) the loop plays (vf11c: 0x31a63c), at the volume's point
// nearest to the listener (FUN_001c84b0: the listener itself inside); it is killed when the listener leaves (vf120).
// FUN_001ca4d0 (the sound zone trigger, h_184a4683: SoundZone): the zone while the listener is inside.
namespace {
using Q4 = std::array<float, 4>;
std::array<float, 3> qrot(const Q4& q, const std::array<float, 3>& v, bool inverse) {
    const float x = inverse ? -q[0] : q[0], y = inverse ? -q[1] : q[1], z = inverse ? -q[2] : q[2], w = q[3];
    // v + 2w (u x v) + 2 u x (u x v)
    const float cx = y * v[2] - z * v[1], cy = z * v[0] - x * v[2], cz = x * v[1] - y * v[0];
    const float ccx = y * cz - z * cy, ccy = z * cx - x * cz, ccz = x * cy - y * cx;
    return {v[0] + 2 * (w * cx + ccx), v[1] + 2 * (w * cy + ccy), v[2] + 2 * (w * cz + ccz)};
}
}  // namespace

void World::loadAmbient(const ape::ApeLevel& level) {
    m_ambient.clear();
#if BENTLEY_PHYSICS
    struct Prefix {
        std::string prefix, sound, zone;
    };
    std::vector<Prefix> prefixes;
    for (const auto& [h, d] : m_defs) {
        (void)h;
        if (d.cls != "h_e65ddb0f" && d.cls != "h_184a4683") continue;
        Prefix p;
        p.prefix = attr(d.node, "objPrefix");
        if (d.cls == "h_e65ddb0f") p.sound = attr(d.node, "sound");
        else p.zone = attr(d.node, "SoundZone");
        if (!p.prefix.empty() && (!p.sound.empty() || !p.zone.empty())) prefixes.push_back(std::move(p));
    }
    if (prefixes.empty()) return;
    for (game::LevelResource& r : game::Level_Resources(level, "HVK")) {
        bphys::HkxPhysics hk;
        std::string err;
        if (!bphys::loadNativePhysics(r.data.data(), r.data.size(), hk, &err)) continue;
        for (const bphys::BodyCinfo& b : hk.bodies) {
            for (const Prefix& p : prefixes) {
                if (b.name.rfind(p.prefix, 0) != 0 || !b.shape) continue;
                AmbTrigger t;
                t.name = b.name, t.sound = p.sound, t.zone = p.zone;
                t.rot = {b.rotation.x, b.rotation.y, b.rotation.z, b.rotation.w};
                t.pos = {b.position.x, b.position.y, b.position.z};
                const bphys::Aabb box = b.shape->aabb(bphys::Transform{}, 0);
                t.lo = {box.lo.x, box.lo.y, box.lo.z}, t.hi = {box.hi.x, box.hi.y, box.hi.z};
                ape::Log("world: ambient trigger %s (%s%s) box (%.1f %.1f %.1f)-(%.1f %.1f %.1f) at (%.1f %.1f %.1f)", t.name.c_str(),
                         t.sound.c_str(), t.zone.c_str(), t.lo[0], t.lo[1], t.lo[2], t.hi[0], t.hi[1], t.hi[2], t.pos[0], t.pos[1], t.pos[2]);
                m_ambient.push_back(std::move(t));
                break;
            }
        }
    }
#else
    (void)level;
#endif
}

void World::updateAmbient() {
    if (m_ambient.empty()) return;
    const Mat4& c = m_camera.world;
    const std::array<float, 3> L{c.at(0, 3), c.at(1, 3), c.at(2, 3)};
    for (AmbTrigger& t : m_ambient) {
        const std::array<float, 3> local = qrot(t.rot, {L[0] - t.pos[0], L[1] - t.pos[1], L[2] - t.pos[2]}, true);
        // the trigger is live in its box grown by the sound's fade distances (SPMD; ~AMB_Arcade_Ext 30 m, ~AMB_Arcade
        // 1 m); outside the box the fade goes 0 -> 1 over them, the volume 1 - fade^curve (FUN_001c84b0 / vf140)
        float ext[6]{}, curve = 1;
        if (t.zone.empty() && !t.settings) t.settings = true, snd::SoundMgr_AmbientSettings(t.sound.c_str(), t.ext.data(), &t.curve);
        for (int k = 0; k < 6; ++k) ext[k] = t.zone.empty() ? t.ext[size_t(k)] : 0.0f;
        curve = t.curve;
        bool inside = true;
        float fade = 0;
        std::array<float, 3> near = local;
        for (int k = 0; k < 3; ++k) {
            const float v = local[size_t(k)], lo = t.lo[size_t(k)], hi = t.hi[size_t(k)];
            const float up = ext[k], dn = ext[k + 3];
            if (v > hi) fade = std::max(fade, up > 0 ? (v - hi) / up : 2.0f);
            if (v < lo) fade = std::max(fade, dn > 0 ? (lo - v) / dn : 2.0f);
            near[size_t(k)] = std::clamp(v, lo, hi);
        }
        if (fade >= 1) inside = false;
        const float vol = 1 - std::pow(std::clamp(fade, 0.0f, 1.0f), curve);
        const std::array<float, 3> r = qrot(t.rot, near, false);
        const float at[3] = {r[0] + t.pos[0], r[1] + t.pos[1], r[2] + t.pos[2]};
        if (!t.zone.empty()) {
            if (inside != t.active) {
                if (inside) m_zoneBefore = snd::SoundMgr_SoundZone(), snd::SoundMgr_SetSoundZone(t.zone.c_str());
                else snd::SoundMgr_SetSoundZone(m_zoneBefore.c_str());
                t.active = inside;
            }
            continue;
        }
        if (inside && !t.active) {
            t.handle = snd::SoundMgr_Play(t.sound.c_str(), at, vol);
            t.active = true;
            ape::TraceCall("World_Ambient", "%s %s on", t.name.c_str(), t.sound.c_str());
        } else if (inside && t.handle) {
            snd::SoundMgr_SetPosition(t.handle, at);
            snd::SoundMgr_SetVolume(t.handle, vol);
        } else if (!inside && t.active) {
            snd::SoundMgr_Stop(t.handle, true);
            t.handle = 0, t.active = false;
            ape::TraceCall("World_Ambient", "%s %s off", t.name.c_str(), t.sound.c_str());
        }
    }
}

void World::stopAmbient() {
    for (AmbTrigger& t : m_ambient) {
        if (t.handle) snd::SoundMgr_Stop(t.handle, true);
        if (t.active && !t.zone.empty()) snd::SoundMgr_SetSoundZone(m_zoneBefore.c_str());
        t.handle = 0, t.active = false;
    }
}

// ---------------------------------------------------------------- the entities' sounds
// FUN_00098b90 (the entity's sound: RPlaySndSFX, PlaySound RefObject=): by AttachType
//   AttachToEntity 0x7641a763: at the entity (or its Part), in one of 4 slots taken in turn; the entity moves it
//   AttachToAnim   0x411d6991: at the entity, on its anim component (at most 8: "Too many sounds attached"), stopped
//                  with the entity (C8dfb48::vf10)
//   Ambient        0xf59e7e78: no position (2D)
//   (none / other)  once at the entity's position
// Is3DSnd="0": 2D as well.
uint32_t World::PlayEntitySound(Entity& e, const std::string& sound, uint32_t attach, bool is3D, float volume, const std::string& part,
                                uint32_t exclusivityGroup, int exclusivityPriority) {
    constexpr uint32_t kAttachEntity = 0x7641a763u, kAttachAnim = 0x411d6991u, kAmbient = 0xf59e7e78u;
    Vec3 p{e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
    if (!part.empty() && e.skeleton && e.model.size() == e.skeleton->bones.size()) {
        const uint32_t h = ape::HashName(part);
        for (size_t i = 0; i < e.skeleton->bones.size(); ++i)
            if (ape::HashName(e.skeleton->bones[i]) == h) {
                const Mat4 m = e.world * e.model[i];
                p = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
                break;
            }
    }
    const float pos[3] = {p[0], p[1], p[2]};
    const bool flat = attach == kAmbient || !is3D;
    if (attach == kAttachAnim) {
        size_t live = 0;
        for (const Entity::Sound& s : e.sounds) live += !s.follow;
        if (live >= 8) return 0;
    }
    const uint32_t h = snd::SoundMgr_Play(sound.c_str(), flat ? nullptr : pos, volume, exclusivityGroup, exclusivityPriority);
    if (!h) return 0;
    if (attach == kAttachEntity || attach == kAttachAnim) {
        // (the bank-local / looping markers are not part of the name the sound is found by)
        const std::string bare = sound.empty() || (sound[0] != '.' && sound[0] != '~') ? sound : sound.substr(1);
        Entity::Sound s;
        s.handle = h, s.nameHash = ape::HashName(bare), s.follow = attach == kAttachEntity && !flat;
        if (attach == kAttachEntity) {
            // the 4 slots: the slot's previous sound is forgotten (not stopped), as the original overwrites it
            int n = 0;
            for (size_t i = 0; i < e.sounds.size(); ++i)
                if (e.sounds[i].follow || (attach == kAttachEntity && flat)) ++n;
            if (n >= 4)
                for (size_t i = 0; i < e.sounds.size(); ++i)
                    if (e.sounds[i].follow) {
                        e.sounds.erase(e.sounds.begin() + ptrdiff_t(i));
                        break;
                    }
            e.soundSlot = (e.soundSlot + 1) & 3;
        }
        e.sounds.push_back(s);
    }
    return h;
}

void World::StopEntitySounds(Entity& e, uint32_t nameHash) {
    for (size_t i = 0; i < e.sounds.size();) {
        if (nameHash && e.sounds[i].nameHash != nameHash) {
            ++i;
            continue;
        }
        snd::SoundMgr_Stop(e.sounds[i].handle, true);
        e.sounds.erase(e.sounds.begin() + ptrdiff_t(i));
    }
}

// an AnimEvent's actions (FUN_00381640's clip data; the R* actions on the entity): RChangeDirectorState -> its
// lifetime script's state (Bentley's Band loop: Basement_SoundBrdOn / Off, Basement_KeytarOn / Off: the keytar he
// plays in the basement), RPlayDirScript -> a one-shot script with This = the entity (Sly_HideCrook, MechWolf_ShowSword
// ...), RStopDirScript -> the last one stopped, RPlaySndSFX / RStopSndSFX -> the entity's sounds (PlayEntitySound).
// REnableComponent, RSetMaxRotationRate, RMotionExTuning, RPlayAnimDirect are not run.
void World::animEvent(int id, const ape::XmbNode& ev) {
    static const uint32_t kState = ape::HashName("RChangeDirectorState"), kPlay = ape::HashName("RPlayDirScript"),
                          kStop = ape::HashName("RStopDirScript"), kSnd = ape::HashName("RPlaySndSFX"),
                          kStopSnd = ape::HashName("RStopSndSFX"), kFire = ape::HashName("RFireWeapon");
    for (ape::XmbNode a = ev.FirstChild(); a; a = a.NextSibling()) {
        Entity* e = Get(id);
        if (!e) return;
        const uint32_t k = a.NameHash();
        if (k == kSnd) {
            // RPlaySndSFX (its reflection 0x573fc4: SndName, UseDefaultSndLib, Is3DSnd = 1, AttachType,
            // AttachTypePlayer, UseSurfaceData = 1, Layer, ExclusivityGroup / Priority) -> FUN_00098b90
            const std::string name = attr(a, "SndName");
            if (name.empty()) continue;
            bool is3D = true;
            a.GetBool(ape::HashName("Is3DSnd"), &is3D, true);
            const std::string at = attr(a, "AttachType");
            PlayEntitySound(*e, name, at.empty() ? 0u : ape::HashName(at), is3D);
            continue;
        }
        if (k == kStopSnd) {
            const std::string name = attr(a, "SndName");
            StopEntitySounds(*e, name.empty() ? 0u : ape::HashName(name[0] == '.' || name[0] == '~' ? name.substr(1) : name));
            continue;
        }
        if (k == kFire) {
            game::ae::AnimFireWeapon(id);
        } else if (k == kState) {
            if (e->lifetime) e->lifetime->ChangeState(attr(a, "state"));
        } else if (k == kPlay) {
            const std::string script = attr(a, "DirScriptName");
            if (script.empty() || !game::Director_Def(script)) continue;
            std::map<uint32_t, int> params{{ape::HashName("This"), id}};
            ape::TraceCall("World_AnimEvent", "%s %s", e->name.c_str(), script.c_str());
            e->animScript = game::Director_OneShot(game::Director_Start(script, std::string(), nullptr, &params, nullptr, game::Director_OneShotFlag));
        } else if (k == kStop) {
            if (e->animScript) {
                bool alive = false;
                for (game::Director* d : game::Director_All()) alive = alive || d == e->animScript;
                if (alive) game::Director_Stop(e->animScript);
                e->animScript = nullptr;
            }
        }
    }
}

// ---------------------------------------------------------------- the frame
void World::Update(float dt, float sx, float sy, const Vec3* listenerTarget) {
    if (!m_level) return;
    std::vector<int> expired;
    for (size_t i = 0; i < m_entities.size(); ++i) {
        if (m_entities[i]->lifetimePending) {
            Entity* le = m_entities[i].get();
            le->lifetimePending = false;
            std::map<uint32_t, int> params{{ape::HashName("This"), le->id}};
            game::Director* lifetime = game::Director_Start(le->def->lifetime, std::string(), nullptr, &params, nullptr, game::Director_OwnEffectsFlag);
            if (i >= m_entities.size() || m_entities[i].get() != le) continue;   // (it killed itself)
            le->lifetime = lifetime;
            if (lifetime && !lifetime->ended && !le->pendingLifetimeState.empty()) {
                const std::string state = std::move(le->pendingLifetimeState);
                lifetime->ChangeState(state);
                if (i >= m_entities.size() || m_entities[i].get() != le) continue;
            }
        }
        Entity& e = *m_entities[i];
        if (e.lifeRemaining >= 0 && (e.lifeRemaining -= dt) <= 0) {
            ape::TraceCall("World_Expire", "%s @%d", e.name.c_str(), ape::Frame());
            expired.push_back(e.id);
        }
        if (e.player.clip) {
            const float before = e.player.time;
            const AnimClip* playing = e.player.clip;
            const bool wasDone = e.player.done;
            e.player.Advance(dt);
            if (e.setClip && !wasDone && e.player.clip == playing && playing->duration > 0) {
                // the AnimEvents passed this frame (a loop's wrap counts the end and the start)
                const float d = playing->duration, after = e.player.time;
                const AnimSetClip* sc = e.setClip;
                const int id = e.id;
                for (const AnimSetClip::Event& ev : sc->events) {
                    if (ev.animHash && ev.animHash != e.setAnimHash) continue;
                    const float at = ev.percent / 100.0f * d;
                    bool hit;
                    const bool from = e.animFresh ? at >= before : at > before;   // (the first frame: an event at 0 too)
                    if (e.player.speed >= 0) hit = after >= before ? (from && at <= after) : (from || at <= after);
                    else hit = after <= before ? (at < before && at >= after) : (at < before || at >= after);
                    if (hit) animEvent(id, ev.node);
                    if (i >= m_entities.size() || m_entities[i]->id != id) break;
                }
                if (i >= m_entities.size() || m_entities[i]->id != id) continue;
            }
            e.animFresh = false;
            if (e.skeleton) {
                std::vector<Qs> tracks;
                std::vector<float> floats;
                e.player.clip->Sample(e.player.time, tracks, e.eyes.empty() ? nullptr : &floats);
                // the clip's float tracks reach the eye controller by name (0x20ce08: "<eye Name>_<channel>"):
                // _UpperLid_Blink / _LowerLid_Blink the lids' values while the eye does not blink by itself,
                // _UpperLid_Angle / _LowerLid_Angle the lids' angles in degrees
                const auto& slots = e.player.clip->floatSlots;
                for (size_t k = 0; k < floats.size() && k < slots.size(); ++k) {
                    const size_t us = slots[k].find('_');
                    if (us == std::string::npos) continue;
                    const uint32_t eyeName = ape::HashName(slots[k].substr(0, us)), ch = ape::HashName(slots[k].substr(us));
                    for (Entity::Eye& eye : e.eyes) {
                        if (eye.def->name != eyeName) continue;
                        const bool auto_ = eye.def->blink;   // (+0x20 != 0: the blink values are the timer's)
                        if (ch == 0xff411741u) { if (!auto_) eye.upperBlink = floats[k]; }
                        else if (ch == 0x55cd7fc2u) { if (!auto_) eye.lowerBlink = floats[k]; }
                        else if (ch == 0xff33e0b8u) eye.upperAngle = floats[k] * 0.017453292f;
                        else if (ch == 0x55c04939u) eye.lowerAngle = floats[k] * 0.017453292f;
                        break;
                    }
                }
                std::vector<Qs> pose = e.skeleton->reference;
                const std::vector<int>& bones = e.player.clip->BoneMap(*e.skeleton);   // (by name, once per skeleton)
                for (size_t t = 0; t < tracks.size() && t < bones.size(); ++t) {
                    const int b = bones[t];
                    if (b >= 0 && size_t(b) < pose.size()) pose[size_t(b)] = tracks[t];
                }
                if (e.player.blend > 0 && e.player.blendTime < e.player.blend && e.player.from.size() == pose.size()) {
                    const float k = e.player.blendTime / e.player.blend;
                    for (size_t b = 0; b < pose.size(); ++b) pose[b] = Lerp(e.player.from[b], pose[b], k);
                }
                e.pose = std::move(pose);
            }
        }
        // the eye controller's blink (0x20c4d8): wait a random BlinkRateMin..Max (the game's RNG; with the
        // ProcEyes' sync the later eyes take the first eye's wait and duration), then the lids' blink values run
        // 0 -> 0.5 over the duration and snap open; the next wait is drawn the frame after
        for (size_t k = 0; k < e.eyes.size(); ++k) {
            Entity::Eye& eye = e.eyes[k];
            const Entity::Eye& first = e.eyes[0];
            eye.words24[0] = eye.upperBlink, eye.words24[1] = eye.lowerBlink;
            if (!eye.def->blink) continue;
            const bool synced = k > 0 && eye.def->syncFirst;
            if (eye.wait <= 0)
                eye.wait = synced ? first.wait : eye.def->rateMin + (eye.def->rateMax - eye.def->rateMin) * ape::GameRng().Unit();
            if (eye.waited < eye.wait) eye.waited += dt;
            const float duration = synced ? first.def->duration : eye.def->duration;
            if (eye.waited < eye.wait || duration < eye.blinkTime) {
                if (eye.wait <= eye.waited) eye.blinkTime = eye.waited = eye.wait = 0;
            } else {
                eye.blinkTime += dt;
                const float v = eye.blinkTime / duration * 0.5f;
                eye.words24[0] = eye.words24[1] = v - 0.5f < 0 ? v : 0.5f;
            }
        }
        if (!e.chains.empty()) {
            if (e.visible) procAnim(e, dt);
            else
                for (Entity::Chain& c : e.chains) c.solved = false;   // (the job is not queued: the animation's pose)
        }
        applyEntity(e, dt);
    }
    for (int id : expired) Remove(id);
    // the attached entities (AttachObject), after the entities they follow
    for (auto& up : m_entities) {
        Entity& e = *up;
        if (e.attachTo < 0) continue;
        Entity* t = Get(e.attachTo);
        if (!t) {
            e.attachTo = -1;
            if (e.hudFromAttach) e.hudPass = e.hudSpace = e.hudSceneLit = e.hudFromAttach = false;
            continue;
        }
        Mat4 w = renderTransform(*t);
        if (e.attachBone >= 0 && size_t(e.attachBone) < t->model.size()) w = w * t->model[size_t(e.attachBone)];
        else if (e.attachPart >= 0 && size_t(e.attachPart) < t->parts.size()) {
            const Part& part = t->parts[size_t(e.attachPart)];
            if (t->prefabMotion) {
                w = m_level->instances[size_t(part.instance)].world;
                if (t->hudPass && !t->hudSpace) w = m_sceneToHud.inverse() * w;
            } else {
                w = w * part.local;
            }
        }
        Mat4 placed = w * e.attachLocal;
        if (e.attachTranslationOnly) {
            // (TranslationOnly: the locator / offset point's position on the target, the offset's own turn, none of
            // the target's)
            Mat4 turn = e.attachLocal;
            turn.at(0, 3) = turn.at(1, 3) = turn.at(2, 3) = 0;
            placed = Translate({placed.at(0, 3), placed.at(1, 3), placed.at(2, 3)}) * turn;
        }
        e.base = e.world = placed * e.attachOrient;
        if (t->hudPass && !e.hudPass) {
            e.hudPass = e.hudFromAttach = true;
            e.hudSpace = t->hudSpace, e.hudSceneLit = t->hudSceneLit;
        } else if (e.hudFromAttach && !t->hudPass) {
            e.hudPass = e.hudSpace = e.hudSceneLit = e.hudFromAttach = false;
        } else if (e.hudFromAttach) {
            e.hudSpace = t->hudSpace, e.hudSceneLit = t->hudSceneLit;
        }
        applyEntity(e);
    }
    updateCamera(dt, sx, sy);
    updateHudMarkers();
    agl::Advance(*m_level, dt);   // the materials' UV animations and the emitters' particles (RENDER.md)
    // the entities' sounds: AttachToEntity's follow the entity; finished ones are dropped (FUN_0021e328)
    for (auto& ep : m_entities) {
        Entity& e = *ep;
        for (size_t k = 0; k < e.sounds.size();) {
            if (!snd::SoundMgr_IsPlaying(e.sounds[k].handle)) {
                e.sounds.erase(e.sounds.begin() + ptrdiff_t(k));
                continue;
            }
            if (e.sounds[k].follow) {
                const float p[3] = {e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
                snd::SoundMgr_SetPosition(e.sounds[k].handle, p);
            }
            ++k;
        }
    }
    updateAmbient();
    // GameApp::vf10 keeps the view's orientation and blends the listener from the player toward the camera.
    {
        const Mat4& c = m_camera.world;
        auto n3 = [](float x, float y, float z, float* o) {
            const float l = std::sqrt(x * x + y * y + z * z);
            o[0] = l > 0 ? x / l : 0, o[1] = l > 0 ? y / l : 0, o[2] = l > 0 ? z / l : 0;
        };
        float pos[3] = {c.at(0, 3), c.at(1, 3), c.at(2, 3)}, fwd[3], up[3];
        if (listenerTarget) {
            static const ape::TuneRef cameraWeight("Audio.DefaultListenerPosCameraWeight");
            for (int i = 0; i < 3; ++i)
                pos[i] = std::lerp((*listenerTarget)[i], pos[i], cameraWeight->f);
        }
        n3(-c.at(0, 2), -c.at(1, 2), -c.at(2, 2), fwd);
        n3(c.at(0, 1), c.at(1, 1), c.at(2, 1), up);
        snd::SoundMgr_SetListener(pos, fwd, up);
    }
}

namespace {
ViewHook g_viewHook = nullptr;
}

void World::Draw(int width, int height) {
    if (!m_level) return;
    agl::BeginFrame(width, height);
    agl::View v = View(float(width) / float(std::max(1, height)));
    // (debug: BENTLEY_CAMERA_EYES=ENTITY,DIST: the camera DIST m in front of that entity's first eye, looking at it)
    if (const char* ce = std::getenv("BENTLEY_CAMERA_EYES")) {
        const std::string spec = ce;
        const size_t comma = spec.find(',');
        const float dist = comma == std::string::npos ? 0.6f : float(std::atof(spec.c_str() + comma + 1));
        for (const auto& e : m_entities)
            if (!e->eyes.empty() && e->name.find(spec.substr(0, comma)) != std::string::npos && e->eyes[0].bones[0] >= 0) {
                const Mat4& b = e->model[size_t(e->eyes[0].bones[0])];
                const Mat4 w = e->world;
                const auto c = w.point({b.at(0, 3), b.at(1, 3), b.at(2, 3)});
                const auto f = w.dir({b.at(0, 2), b.at(1, 2), b.at(2, 2)});
                const float fl = std::max(1e-4f, std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]));
                const std::array<float, 3> eye{c[0] + f[0] / fl * dist, c[1] + f[1] / fl * dist, c[2] + f[2] / fl * dist};
                // look-at (camera looks down -z): z = eye - target
                std::array<float, 3> z{eye[0] - c[0], eye[1] - c[1], eye[2] - c[2]};
                const float zl = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
                for (float& k : z) k /= zl;
                std::array<float, 3> x{z[2], 0, -z[0]};   // (up = +y: x = up x z)
                const float xl = std::max(1e-4f, std::sqrt(x[0] * x[0] + x[2] * x[2]));
                x[0] /= xl, x[2] /= xl;
                const std::array<float, 3> y{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
                Mat4 cam;
                for (int r = 0; r < 3; ++r) cam.at(r, 0) = x[size_t(r)], cam.at(r, 1) = y[size_t(r)], cam.at(r, 2) = z[size_t(r)], cam.at(r, 3) = eye[size_t(r)];
                v.view = cam.inverse();
                v.fovY = 30;
                break;
            }
    }
    if (g_viewHook) g_viewHook(v);   // (the debug menu's free / frozen camera: game/debugmenu.cpp)
    agl::DrawLevel(*m_level, v);
}

void SetViewHook(ViewHook hook) { g_viewHook = hook; }

void World::Dump(FILE* out) {
    if (!m_level) return;
    const hp::Level& S = Scene();
    std::fprintf(out, "world %s: %zu render instances, %zu scene instances, %zu entity defs, %zu anim sets, %zu animations\n", m_name.c_str(),
                 m_level->instances.size(), S.instances.size(), m_defs.size(), m_animSets.size(), m_anims.Count());
    for (const std::string& n : m_anims.Names()) std::fprintf(out, "anim %s\n", n.c_str());
    for (const auto& [h, d] : m_defs)
        std::fprintf(out, "def %-32s %-14s geom=%s prefab=%s skel=%s animset=%s lifetime=%s\n", d.name.c_str(), d.cls.c_str(), d.objDefName.c_str(),
                     d.objInstName.c_str(), d.skeleton.c_str(), d.animSet.c_str(), d.lifetime.c_str());
    for (const auto& e : m_entities) {
        const Vec3 p = col(e->world, 3);
        std::fprintf(out, "entity %3d %-28s %-24s object=%s at (%.3f %.3f %.3f) parts=%zu skel=%zu skin=%zu anim=%s t=%.3f visible=%d\n", e->id,
                     e->name.c_str(), e->def->name.c_str(), e->object.c_str(), p[0], p[1], p[2], e->parts.size(), e->pose.size(), e->parts.empty() ? size_t(0) : e->parts.front().skinBones.size(),
                     e->player.clip ? e->player.clip->name.c_str() : "-", e->player.time, int(e->visible));
        if (std::getenv("BENTLEY_WORLD_DUMP_BONES") && e->player.clip && e->player.extractMotion) {
            const auto m = e->player.clip->Motion(e->player.time);
            const Vec3 bx = col(e->base, 0), bz = col(e->base, 2), bp = col(e->base, 3);
            std::fprintf(out, "  base at (%.2f %.2f %.2f) x (%.2f %.2f %.2f) z (%.2f %.2f %.2f) motion (%.2f %.2f %.2f yaw %.2f)\n", bp[0], bp[1], bp[2], bx[0], bx[1], bx[2],
                         bz[0], bz[1], bz[2], m[0], m[1], m[2], m[3]);
        }
        if (std::getenv("BENTLEY_WORLD_DUMP_BONES") && e->skeleton && e->player.clip) {
            const AnimClip& c = *e->player.clip;
            size_t named = 0, mapped = 0;
            std::string missing;
            for (size_t t = 0; t < c.trackNames.size(); ++t) {
                if (c.trackNames[t].empty()) continue;
                ++named;
                if (std::find(e->skeleton->bones.begin(), e->skeleton->bones.end(), c.trackNames[t]) != e->skeleton->bones.end()) ++mapped;
                else if (missing.size() < 200) missing += c.trackNames[t] + " ";
            }
            for (const Part& pt : e->parts) {
                std::string un;
                const hp::Level& S = Scene();
                (void)S;
                int miss = 0;
                for (size_t q = 0; q < pt.skinBones.size(); ++q)
                    if (pt.skinBones[q] < 0) ++miss;
                if (!pt.skinBones.empty()) std::fprintf(out, "  skin part: %zu bones, %d unmatched\n", pt.skinBones.size(), miss);
            }
            std::fprintf(out, "  clip tracks %zu named %zu mapped %zu bindings %zu skeleton bones %zu missing: %s\n", c.trackNames.size(), named, mapped,
                         c.trackToBone.size(), e->skeleton->bones.size(), missing.c_str());
        }
        if (std::getenv("BENTLEY_WORLD_DUMP_BONES") && e->skeleton)
            for (size_t b = 0; b < e->pose.size(); ++b) {
                if (b >= 6 && e->skeleton->bones[b].find(std::getenv("BENTLEY_WORLD_DUMP_BONES")) == std::string::npos) continue;
                const Qs& r = e->skeleton->reference[b];
                const Qs& q = e->pose[b];
                const Vec3 m = col(e->model[b], 3);
                std::fprintf(out, "  bone %zu %-20s ref t(%.3f %.3f %.3f) r(%.3f %.3f %.3f %.3f) pose t(%.3f %.3f %.3f) r(%.3f %.3f %.3f %.3f) model at (%.3f %.3f %.3f)\n", b,
                             e->skeleton->bones[b].c_str(), r.t[0], r.t[1], r.t[2], r.r[0], r.r[1], r.r[2], r.r[3], q.t[0], q.t[1], q.t[2], q.r[0], q.r[1], q.r[2], q.r[3], m[0], m[1], m[2]);
            }
    }
    const Vec3 cp = col(m_camera.world, 3), cz = col(m_camera.world, 2);
    std::fprintf(out, "camera at (%.3f %.3f %.3f) back (%.3f %.3f %.3f) fov %.2f anim %s t=%.3f pushed %zu ease %.2f\n", cp[0], cp[1], cp[2], cz[0], cz[1], cz[2],
                 m_camera.fov, m_camera.anim.clip ? m_camera.anim.clip->name.c_str() : "-", m_camera.anim.time, m_camera.stack.size(), m_camera.ease);
    const Vec3 ap = col(m_camera.animWorld, 3), ax = col(m_camera.animWorld, 0), ay = col(m_camera.animWorld, 1), az = col(m_camera.animWorld, 2);
    std::fprintf(out, "anim camera at (%.3f %.3f %.3f) x (%.3f %.3f %.3f) y (%.3f %.3f %.3f) z (%.3f %.3f %.3f)\n", ap[0], ap[1], ap[2], ax[0], ax[1], ax[2],
                 ay[0], ay[1], ay[2], az[0], az[1], az[2]);
    for (const CameraRig::Pushed& p : m_camera.stack)
        std::fprintf(out, "pushed %s target (%.3f %.3f %.3f) offset (%.3f %.3f %.3f)\n", p.type.c_str(), p.target[0], p.target[1], p.target[2], p.offset[0],
                     p.offset[1], p.offset[2]);
}

}  // namespace world
