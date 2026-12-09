#pragma once
// Sanzaru scene data in a cooked level: textures (TXRH), materials (MTLH/MTLC), geometry definitions
// (GEOB: GEOH, GLOD, SKEL/SKHD/BONS skeleton, LOCA/LCRH/LCRD locators), light / emitter / point / camera / spline
// definitions, their instances (GINS, LINS, EINS, PNTC, SPIS, CMIS: transform + def + parent), PVS regions.
// Record layouts are the executable's chunk readers (the field names are theirs: ApeGeomDef 0x465f68, GeomInstance
// 0x46bfa0, LightDef 0x466830, CameraDef 0x467534, SplineDef 0x469e7c, PointDef 0x468c10, EmitterDef 0x468258,
// AglMaterial 0x3e6794 (MTLH) + 0x3d67e8 (render state), AglTexture 0x3e7544, skeleton 0x44f958 / 0x44f9d8, locators
// 0x473b94, PVS 0x4655b4). All little-endian. See Bentley-Release/notes/FORMATS.md.
#include <algorithm>
#include <cmath>
#include <map>
#include <type_traits>
#include <unordered_map>
#include <variant>

#include "cooked.h"
#include "material.h"
#include "mesh_container.h"
#include "outline.h"
#include "xmb.h"

namespace hp {

// ---------------------------------------------------------------- generic records (for dumps)
enum class FT : uint8_t { U8, S8, U16, U32, Hash, F32, V3, V4, Name, Rgba };
struct FieldSpec {
    const char* name;
    FT type;
};
struct FieldValue {
    FT type = FT::U32;
    uint32_t u = 0;
    int32_t i = 0;
    std::array<float, 4> f{};
    std::string s;
};
struct Record {
    std::string tag;
    std::vector<std::pair<std::string, FieldValue>> fields;
    size_t used = 0, size = 0;  // bytes read / payload size (the rest is padding or a tail the schema doesn't name)
    const FieldValue* get(std::string_view n) const {
        for (const auto& [k, v] : fields)
            if (k == n) return &v;
        return nullptr;
    }
    uint32_t u(std::string_view n) const { return get(n) ? get(n)->u : 0; }
    float f(std::string_view n) const { return get(n) ? get(n)->f[0] : 0.0f; }
    std::array<float, 3> v3(std::string_view n) const {
        const auto* v = get(n);
        return v ? std::array<float, 3>{v->f[0], v->f[1], v->f[2]} : std::array<float, 3>{};
    }
    std::array<float, 4> v4(std::string_view n) const { return get(n) ? get(n)->f : std::array<float, 4>{}; }
    std::string str(std::string_view n) const { return get(n) ? get(n)->s : std::string(); }
};
inline void readField(LeIn& r, const char* name, FT t, Record& rec) {
    FieldValue v;
    v.type = t;
    switch (t) {
        case FT::U8: v.u = r.u8(); break;
        case FT::S8: v.i = r.s8(), v.u = uint32_t(v.i); break;
        case FT::U16: v.u = r.u16(); break;
        case FT::U32: case FT::Hash: v.u = r.u32(); break;
        case FT::F32: v.f[0] = r.f32(); break;
        case FT::V3: {
            auto a = r.v3();
            v.f = {a[0], a[1], a[2], 0};
            break;
        }
        case FT::V4: v.f = r.v4(); break;
        case FT::Name: v.s = r.name32(); break;
        case FT::Rgba: {
            auto a = r.raw4();
            v.u = uint32_t(a[0]) << 24 | uint32_t(a[1]) << 16 | uint32_t(a[2]) << 8 | a[3];
            break;
        }
    }
    rec.fields.push_back({std::string(name), v});
}
inline size_t fieldBytes(FT t) {
    switch (t) {
        case FT::U8: case FT::S8: return 1;
        case FT::U16: return 2;
        case FT::V3: return 12;
        case FT::V4: return 16;
        case FT::Name: return 32;
        default: return 4;
    }
}
// a field named "x[]" repeats to the end of the chunk (key-frame arrays)
inline Record readRecord(const Bytes& d, const CookedChunk& c, std::initializer_list<FieldSpec> spec) {
    Record rec;
    rec.tag = std::string(c.name()), rec.size = c.payloadSize();
    LeIn r(&d[c.payloadOffset()], c.payloadSize());
    for (const auto& f : spec) {
        const std::string_view n = f.name;
        if (n.size() > 2 && n.substr(n.size() - 2) == "[]") {
            for (size_t i = 0; r.left() >= fieldBytes(f.type); ++i) readField(r, (std::string(n.substr(0, n.size() - 2)) + std::to_string(i)).c_str(), f.type, rec);
            continue;
        }
        readField(r, f.name, f.type, rec);
    }
    rec.used = r.bad ? rec.size + 1 : r.o;
    return rec;
}
// the schemas (as the executable's readers read them; "pad" = a leading byte the reader skips)
inline const std::initializer_list<FieldSpec>& instanceSchema() {
    static const std::initializer_list<FieldSpec> s = {
        {"pad", FT::U8}, {"version", FT::U8}, {"xBasis", FT::V3}, {"zBasis", FT::V3}, {"position", FT::V3}, {"scale", FT::V3}, {"flags", FT::U32},
        {"nameHash", FT::Hash}, {"animHash", FT::Hash}, {"name", FT::Name}, {"defHash", FT::Hash}, {"parentHash", FT::Hash},
        {"parentPartHash", FT::Hash}, {"pvsHash", FT::Hash}, {"lightGroup", FT::U32}, {"sortOffset", FT::S8}, {"fogGroup", FT::U8}, {"renderPass", FT::U8}};
    return s;
}
inline Record readHeaderRecord(const Bytes& d, const CookedChunk& c) {
    const std::string_view t = c.name();
    if (t == "GINH" || t == "LINH" || t == "EINH" || t == "SPIH" || t == "PNTH" || t == "CMIH") return readRecord(d, c, instanceSchema());
    if (t == "MSHH") return readRecord(d, c, {{"ver", FT::U8}, {"center", FT::V3}, {"radius", FT::F32}, {"hash", FT::Hash}, {"vertexCompressionMode", FT::U8}});
    if (t == "TXRH") {
        const auto payload = c.inlinePayload(d);
        LeIn reader(payload.data(), payload.size());
        auto texture = TextureHeader::read(reader);
        Record rec;
        rec.tag = "TXRH";
        rec.size = c.payloadSize();
        rec.used = reader.bad ? rec.size + 1 : reader.o;
        rec.fields = {{"ver", {FT::U8, texture.version, 0, {}, {}}},
                      {"nameHash", {FT::Hash, texture.nameHash, 0, {}, {}}},
                      {"width", {FT::U16, texture.width, 0, {}, {}}},
                      {"height", {FT::U16, texture.height, 0, {}, {}}},
                      {"depth", {FT::U8, texture.depth, 0, {}, {}}},
                      {"bpp", {FT::U8, texture.bpp, 0, {}, {}}},
                      {"type", {FT::U8, texture.type, 0, {}, {}}},
                      {"name", {FT::Name, 0, 0, {}, std::move(texture.name)}},
                      {"packBufOfst", {FT::U32, texture.packBufOfst, 0, {}, {}}},
                      {"packBufSize", {FT::U32, texture.packBufSize, 0, {}, {}}}};
        return rec;
    }
    if (t == "MTLC") {
        const auto payload = c.inlinePayload(d);
        LeIn reader(payload.data(), payload.size());
        const auto animation = MaterialAnimation::read(reader);
        Record rec;
        rec.tag = "MTLC";
        rec.size = c.payloadSize();
        rec.used = reader.bad ? rec.size + 1 : reader.o;
        rec.fields = {{"ver", {FT::U8, animation.version, 0, {}, {}}},
                      {"speed", {FT::F32, 0, 0, {animation.speed}, {}}},
                      {"steps", {FT::F32, 0, 0, {animation.steps}, {}}},
                      {"limit", {FT::F32, 0, 0, {animation.limit}, {}}},
                      {"delayMin", {FT::F32, 0, 0, {animation.delayMin}, {}}},
                      {"delayMax", {FT::F32, 0, 0, {animation.delayMax}, {}}},
                      {"playTime", {FT::F32, 0, 0, {animation.playTime}, {}}},
                      {"uOffset", {FT::F32, 0, 0, {animation.uOffset}, {}}},
                      {"vOffset", {FT::F32, 0, 0, {animation.vOffset}, {}}},
                      {"mode", {FT::U8, animation.mode, 0, {}, {}}},
                      {"channel", {FT::U8, animation.channel, 0, {}, {}}},
                      {"flags", {FT::U8, animation.flags, 0, {}, {}}}};
        return rec;
    }
    if (t == "GEOH")
        return readRecord(d, c, {{"version", FT::U8}, {"bboxMin", FT::V3}, {"bboxMax", FT::V3}, {"nameHash", FT::Hash}, {"animHash", FT::Hash},
                                 {"lightGroup", FT::U32}, {"name", FT::Name}, {"collisionHash", FT::Hash}, {"nearZFadeRange", FT::F32},
                                 {"nearZFadeDist", FT::F32}, {"shadowType", FT::U8}, {"shadowExtrusionLength", FT::U8}, {"shadowLOD", FT::U8},
                                 {"shadowZCullDist", FT::F32}, {"minNearFadeAlpha", FT::F32}});
    if (t == "GLOD") return readRecord(d, c, {{"ver", FT::U8}, {"meshHash", FT::Hash}, {"switchDist", FT::F32}});
    if (t == "SKHD") return readRecord(d, c, {{"ver", FT::U8}, {"numBones", FT::U32}});
    if (t == "LCRH") return readRecord(d, c, {{"ver", FT::U8}, {"numLocators", FT::U16}});
    if (t == "LCRD")
        return readRecord(d, c, {{"ver", FT::U8}, {"nameHash", FT::Hash}, {"quat", FT::V4}, {"pos", FT::V3}, {"boneHash", FT::Hash}, {"name", FT::Name},
                                 {"boneName", FT::Name}});
    if (t == "LITH") {
        Record rec;
        rec.tag = "LITH", rec.size = c.payloadSize();
        LeIn r(&d[c.payloadOffset()], c.payloadSize());
        for (auto [n, ty] : std::initializer_list<FieldSpec>{{"ver", FT::U8}, {"type", FT::U8}, {"lightModel", FT::U8}, {"lightGroup", FT::U32},
                                                            {"color", FT::Rgba}, {"intensity", FT::F32}})
            readField(r, n, ty, rec);
        if (rec.u("lightModel") == 0)
            for (const char* n : {"constantAtten", "linearAtten", "quadraticAtten"}) readField(r, n, FT::F32, rec);
        else
            for (const char* n : {"startAtten", "endAtten"}) readField(r, n, FT::F32, rec);
        for (auto [n, ty] : std::initializer_list<FieldSpec>{{"nameHash", FT::Hash}, {"animHash", FT::Hash}, {"name", FT::Name}, {"radius", FT::F32},
                                                            {"priority", FT::U8}, {"fadeDist", FT::F32}, {"fadeRange", FT::F32}})
            readField(r, n, ty, rec);
        rec.used = r.bad ? rec.size + 1 : r.o;
        return rec;
    }
    if (t == "CAMH")
        return readRecord(d, c, {{"ver", FT::U8}, {"xBasis", FT::V3}, {"zBasis", FT::V3}, {"pos", FT::V3}, {"fov", FT::F32}, {"nameHash", FT::Hash},
                                 {"animHash", FT::Hash}, {"name", FT::Name}});
    if (t == "EMIH")
        return readRecord(d, c, {{"ver", FT::U8}, {"bboxMin", FT::V3}, {"bboxMax", FT::V3}, {"nameHash", FT::Hash}, {"animHash", FT::Hash},
                                 {"lightGroup", FT::U32}, {"name", FT::Name}});
    if (t == "EMPH")
        return readRecord(d, c, {{"version", FT::U8}, {"ttl", FT::F32}, {"ttlVar", FT::F32}, {"emitRate", FT::F32}, {"emitObjHash", FT::Hash},
                                 {"emitObjType", FT::U8}, {"renderFlags", FT::U8}, {"processClass", FT::U8}, {"alignment", FT::U8},
                                 {"ptlNearZCull", FT::F32}, {"ptlFarZCull", FT::F32}, {"emitFarZCull", FT::F32}, {"emitFarZFadeDist", FT::F32},
                                 {"emitRateVar", FT::F32}, {"burstEmitDelay", FT::F32}, {"burstEmitDelayVar", FT::F32}, {"burstEmitDuration", FT::F32},
                                 {"burstEmitDurationVar", FT::F32}, {"emitMeshHash0", FT::Hash}, {"emitMeshHash1", FT::Hash}, {"emitMeshHash2", FT::Hash}});
    if (t == "EPIB")
        return readRecord(d, c, {{"ver", FT::U8}, {"flags", FT::U8}, {"type", FT::U8}, {"speed", FT::F32}, {"speedVar", FT::F32}, {"axisOfstX", FT::F32},
                                 {"axisSpreadX", FT::F32}, {"axisOfstZ", FT::F32}, {"axisSpreadZ", FT::F32}, {"size", FT::V3}});
    if (t == "EPNM") return readRecord(d, c, {{"ver", FT::U8}, {"force", FT::V3}, {"noForceTime", FT::F32}});
    if (t == "EPUV") return readRecord(d, c, {{"ver", FT::U8}, {"mode", FT::U8}, {"numFrameX", FT::F32}, {"speed", FT::F32}, {"variance", FT::F32}});
    if (t == "EPCT") return readRecord(d, c, {{"ver", FT::U8}, {"alphaFadeIn", FT::F32}, {"alphaFadeOut", FT::F32}, {"shadeVariance", FT::F32}, {"RGBA[]", FT::Rgba}});
    if (t == "EPTC") return readRecord(d, c, {{"alphaFadeIn", FT::F32}, {"alphaFadeOut", FT::F32}, {"RGBA[]", FT::Rgba}});
    if (t == "EPTS") return readRecord(d, c, {{"ver", FT::U8}, {"variance", FT::F32}, {"Scale[]", FT::F32}});
    if (t == "EPMN") return readRecord(d, c, {{"force", FT::V3}});
    if (t == "EPTR")
        return readRecord(d, c, {{"VersionNumber", FT::U8}, {"axis", FT::V3}, {"variance", FT::F32}, {"initialAngleRange", FT::F32},
                                 {"randomDirEnable", FT::U8}, {"Rot[]", FT::F32}});
    if (t == "EPCP") return readRecord(d, c, {{"ver", FT::U8}, {"bounce", FT::F32}, {"planes0", FT::V4}, {"planes1", FT::V4}, {"planes2", FT::V4}, {"planes3", FT::V4}, {"planes4", FT::V4}, {"planes5", FT::V4}});
    if (t == "EPSP") return readRecord(d, c, {{"ver", FT::U8}, {"isLoop", FT::U32}, {"numPoints", FT::U32}});
    if (t == "PNDH") return readRecord(d, c, {{"ver", FT::U8}, {"nameHash", FT::Hash}, {"name", FT::Name}, {"bboxMin", FT::V3}, {"bboxMax", FT::V3}});
    if (t == "SPDH") return readRecord(d, c, {{"ver", FT::U8}, {"name", FT::Name}, {"flags", FT::U16}, {"numPoints", FT::U16}});
    if (t == "PVSH") return readRecord(d, c, {{"ver", FT::U8}, {"numRegions", FT::U16}});
    if (t == "PVSR")
        return readRecord(d, c, {{"version", FT::U8}, {"regionID", FT::U8}, {"visRegionsMask", FT::U32}, {"minPoint", FT::V3}, {"maxPoint", FT::V3},
                                 {"rotation", FT::V4}, {"name", FT::Name}, {"nameHash", FT::Hash}});
    if (t == "OTLH" || t == "OUTA") {
        Record rec;
        rec.tag = std::string(t);
        rec.size = c.payloadSize();
        LeIn reader(d.data() + c.payloadOffset(), rec.size);
        if (t == "OTLH") {
            const auto header = OutlineHeader::read(reader);
            rec.fields = {{"ver", {FT::U8, header.version, 0, {}, {}}}, {"numBatches", {FT::U16, header.numBatches, 0, {}, {}}},
                          {"vertScale", {FT::F32, 0, 0, {header.vertScale}, {}}}, {"isSkinned", {FT::U8, header.isSkinned, 0, {}, {}}}};
        } else {
            const auto header = OutlineBatchHeader::read(reader);
            rec.fields = {{"ver", {FT::U8, header.version, 0, {}, {}}}, {"numVerts", {FT::U16, header.numVerts, 0, {}, {}}},
                          {"numEdges", {FT::U16, header.numEdges, 0, {}, {}}}, {"isSkinned", {FT::U8, header.isSkinned, 0, {}, {}}}};
        }
        rec.used = reader.bad ? rec.size + 1 : reader.o;
        return rec;
    }
    Record r;
    r.tag = std::string(t), r.size = c.payloadSize();
    return r;
}

// ---------------------------------------------------------------- materials
// The shader families: the shader type objects the renderer registers (Agl 0x4a5398 / 0x497538), keyed by the XMB
// name hash. A material names its family by shaderTypeHash; an unknown hash falls back to "Debug".
struct ShaderFamily {
    const char* name;
    const char* role;
};
inline const std::vector<ShaderFamily>& shaderFamilies() {
    static const std::vector<ShaderFamily> f = {
        {"Debug", "fallback"}, {"PrimTxr", "2D / debug primitives, textured"}, {"PrimNoTxr", "2D / debug primitives"},
        {"SimpleColorTxr", "unlit colour x texture"}, {"SimpleColorTxrUV", "unlit colour x texture, UV transform (Lit0-3 / Skin / UVX permutations)"},
        {"TextureWarp", "UV distortion"}, {"ScreenWarp", "screen-space distortion"}, {"LineOutline", "line outlines"}, {"Outline", "cel outlines (OUTL edges)"},
        {"ParticleMaterial", "particles"}, {"GeoParticle", "mesh particles"}, {"SprParticle", "sprite particles"}, {"Shadow", "shadow casters"},
        {"ProjTxr", "projected texture"}, {"ProjTxr_Deferred", "projected texture, deferred"}, {"FluidSim", "fluid simulation"}, {"ZPass", "depth pre-pass"},
        {"Diffuse", "generic lit diffuse"}, {"Decal", "generic decal"}, {"EnvMap", "generic environment map"}, {"SelfLight", "generic self-lit"},
        {"AngleIndex", "angle-indexed"}, {"Water", "generic water"}, {"SAC_Skinned", "SAC skinned"}, {"SAC_Environment", "SAC environment"},
        {"SAC_Prop", "SAC prop"}, {"SAC_LitProp", "SAC lit prop"}, {"SAC_FastProp", "SAC fast prop"}, {"SAC_EnvMap", "SAC env map"},
        {"SAC_Panorama", "SAC panorama"}, {"SAC_Particle", "SAC particle"}, {"Sly2UV", "two UV sets (detail / lightmap)"},
        {"SlyCaustics", "caustics"}, {"SlyCharacter", "characters (skinned, lit, normal/spec)"}, {"SlyCharacter2", "characters v2"},
        {"SlyCharacterEye", "eyes"}, {"SlyCharacterFur", "shell fur"}, {"SlyCharacterFurFin", "fur fins"}, {"SlyCharacterFakeFur", "fake fur"},
        {"SlyCharacterCollectible", "collectibles"}, {"SlyDecal", "decals"}, {"SlyDecal4", "4-layer decals"}, {"SlyEnvMap", "environment-mapped props"},
        {"SlyHeightFog", "height fog volumes"}, {"SlyLightMap", "lightmapped geometry"}, {"SlyMirror", "mirrors"}, {"SlyPanorama", "sky / panorama"},
        {"SlyProjTxr", "projected texture"}, {"SlyProp", "props (the default lit textured surface)"}, {"SlyScreenWarp", "screen distortion"},
        {"SlyShadowMap", "shadow-map receivers"}, {"SlyShrub", "foliage"}, {"SlyTerrain", "terrain"}, {"SlyTerrainSnow", "snowy terrain"},
        {"SlyTerrainSnowDecal", "snow decals"}, {"SlyTextureWarp", "UV distortion"}, {"SlyWater", "water"}, {"SlyWater2", "water v2"},
        {"SlyWater3", "water v3"}, {"SHO_Default", "SHO default"}, {"SHO_TextureWarp", "SHO texture warp"}, {"SHO_NightBlend", "SHO night blend"},
        {"SlyParticle", "particle materials (not registered: the renderer falls back to Debug; emitters draw them)"},
    };
    return f;
}
inline const ShaderFamily* shaderFamily(uint32_t hash) {
    static const std::map<uint32_t, const ShaderFamily*> m = [] {
        std::map<uint32_t, const ShaderFamily*> r;
        for (const auto& f : shaderFamilies()) r[xmbHash(f.name)] = &f;
        return r;
    }();
    const auto it = m.find(hash);
    return it == m.end() ? nullptr : it->second;
}

// Render state (from 0x3d67e8): blendMode 0 opaque (blending off), 1 blending on with destination factor ZERO
// (writes like opaque), 2 alpha blend (destination 1 - source alpha), 3 additive (destination ONE), 4 subtractive
// (reverse-subtract, destination ONE); cullMode 0 / 1 cull clockwise faces, 2 no culling; flags 0x08 depth test
// (LEQUAL, else ALWAYS), 0x10 depth write, 0x20 alpha test (reference 8), 0x01 / 0x02 / 0x04 further material bits;
// clampModeU/V 0 wrap, 1 clamp to edge, 2 mirror; sortLayer -> render bucket (0x20 0, 0x28 1, 0x2c 2, 0x2f 3,
// 0x30 4, 0x38 5, 0x3c 6, 0x2e 12, 0x40/0x50/0x60 9, 0x66 13, else 0); diffuseColor / specColor are RGBA bytes (/255).
struct Material : MaterialHeader {
    std::optional<Record> anim;   // MTLC (the first)
    std::vector<Record> anims;    // every MTLC (UV animation: one per channel, 0 u, 1 v, 2 rotation; RENDER.md "UV animation")
    const char* familyName() const {
        const auto* f = shaderFamily(shaderTypeHash);
        return f ? f->name : "Debug";
    }
    bool alphaBlend() const { return blendMode == 2; }
    bool additive() const { return blendMode == 3 || blendMode == 4; }
    bool alphaTest() const { return flags & 0x20; }
    bool doubleSided() const { return cullMode == 2; }
    bool depthTest() const { return flags & 0x08; }
    bool depthWrite() const { return flags & 0x10; }
};

// ---------------------------------------------------------------- the level
struct Transform {
    std::array<float, 3> x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, p{};  // columns (scaled axes) and the position
    static Transform fromBasis(std::array<float, 3> xb, std::array<float, 3> zb, std::array<float, 3> pos, std::array<float, 3> s) {
        Transform t;
        const std::array<float, 3> yb{zb[1] * xb[2] - zb[2] * xb[1], zb[2] * xb[0] - zb[0] * xb[2], zb[0] * xb[1] - zb[1] * xb[0]};  // z x x
        for (int i = 0; i < 3; ++i) t.x[size_t(i)] = xb[size_t(i)] * s[0], t.y[size_t(i)] = yb[size_t(i)] * s[1], t.z[size_t(i)] = zb[size_t(i)] * s[2];
        t.p = pos;
        return t;
    }
    std::array<float, 3> apply(const std::array<float, 3>& v) const {
        return {x[0] * v[0] + y[0] * v[1] + z[0] * v[2] + p[0], x[1] * v[0] + y[1] * v[1] + z[1] * v[2] + p[1], x[2] * v[0] + y[2] * v[1] + z[2] * v[2] + p[2]};
    }
    std::array<float, 3> applyDir(const std::array<float, 3>& v) const {
        return {x[0] * v[0] + y[0] * v[1] + z[0] * v[2], x[1] * v[0] + y[1] * v[1] + z[1] * v[2], x[2] * v[0] + y[2] * v[1] + z[2] * v[2]};
    }
    Transform operator*(const Transform& b) const {  // this after b
        Transform t;
        t.x = applyDir(b.x), t.y = applyDir(b.y), t.z = applyDir(b.z), t.p = apply(b.p);
        return t;
    }
    std::array<float, 16> matrix() const {  // column-major 4x4
        return {x[0], x[1], x[2], 0, y[0], y[1], y[2], 0, z[0], z[1], z[2], 0, p[0], p[1], p[2], 1};
    }
};
struct Instance {
    Record rec;        // the header record by name (dev tools: Level::load fills it; the native scene table does not)
    std::string kind;  // GINS, LINS, EINS, PNTC, SPIS, CMIS
    uint32_t nameHash = 0, defHash = 0, parentHash = 0, flags = 0;
    uint32_t animHash = 0, parentPartHash = 0, pvsHash = 0, lightGroup = 0;
    int8_t sortOffset = 0;
    uint8_t fogGroup = 0, renderPass = 0;
    std::string name;
    Transform local;
    const CookedChunk* chunk = nullptr;
    int parent = -1;  // index of the parent instance (by parentHash), -1 = world
};
struct Bone {
    uint32_t nameHash = 0, parentNameHash = 0;
    std::array<float, 3> xBasis{}, zBasis{}, position{};
    std::string name;
};
struct GeomDef {
    Record header;  // GEOH by name (dev tools: Level::load fills it; the native scene table does not: the fields below)
    std::string name;
    uint32_t nameHash = 0;
    std::array<float, 3> bboxMin{}, bboxMax{};
    uint32_t animHash = 0, lightGroup = 0, collisionHash = 0;
    float nearZFadeRange = 0, nearZFadeDist = 0, shadowZCullDist = 0, minNearFadeAlpha = 0;
    uint8_t shadowType = 0, shadowExtrusionLength = 0, shadowLOD = 0;
    std::vector<std::pair<uint32_t, float>> lods;  // (meshHash, switchDist)
    std::vector<Bone> bones;
    std::vector<Record> locators;
};
struct TextureRef {
    std::string name;
    uint32_t nameHash = 0;
    uint16_t width = 0, height = 0;
    const CookedChunk* tgtf = nullptr;
};

struct Level {
    const Cooked* cooked = nullptr;
    std::map<uint32_t, TextureRef> textures;
    std::map<uint32_t, Material> materials;
    std::map<uint32_t, const CookedChunk*> meshes;  // MSHH hash -> MESH
    std::map<uint32_t, GeomDef> geoms;              // GEOH nameHash
    std::map<uint32_t, Record> lights, emitters, cameras, points, splines;  // definitions by name hash
    std::map<uint32_t, std::vector<Record>> emitterParams;  // an emitter's EMPC records (EMPH, EPIB, EPNM, EPUV, EPCT, EPTS, EPTR ...)
    std::map<uint32_t, std::vector<std::array<float, 9>>> splinePoints;     // SPDP: position, control1, control2
    std::vector<Record> pvsRegions;
    std::vector<Instance> instances;
    std::map<uint32_t, int> instanceByName;
    std::vector<std::string> problems;

    static uint32_t defNameHash(const Record& r) {
        if (r.get("nameHash")) return r.u("nameHash");
        return xmbHash(r.str("name"));  // SPDH has only the name
    }
    // from the install's native scene table (Cooked::sceneTable, sceneTableBuild below): no chunk walk, no records
    // parsed but the few small definitions; the same structures as load() except Instance::rec / GeomDef::header
    static Level fromTable(const Cooked& c, const Bytes& table);
    static Level load(const Cooked& c) {
        Level L;
        L.cooked = &c;
        const Bytes& d = c.raw;
        auto child = [](const CookedChunk* it, std::string_view tag) -> const CookedChunk* {
            for (const auto& k : it->children)
                if (k.name() == tag) return &k;
            return nullptr;
        };
        std::function<void(const CookedChunk&, const std::string&, int)> addInstance = [&](const CookedChunk& it, const std::string& kind, int parent) {
            const CookedChunk* h = it.children.empty() ? nullptr : &it.children[0];
            if (!h) return;
            Instance in;
            in.rec = readHeaderRecord(d, *h);
            in.kind = kind, in.chunk = &it;
            in.nameHash = in.rec.u("nameHash"), in.defHash = in.rec.u("defHash"), in.parentHash = in.rec.u("parentHash"), in.flags = in.rec.u("flags");
            in.animHash = in.rec.u("animHash"), in.parentPartHash = in.rec.u("parentPartHash"), in.pvsHash = in.rec.u("pvsHash");
            in.lightGroup = in.rec.u("lightGroup"), in.sortOffset = int8_t(in.rec.u("sortOffset")), in.fogGroup = uint8_t(in.rec.u("fogGroup"));
            in.renderPass = uint8_t(in.rec.u("renderPass"));
            in.name = in.rec.str("name");
            in.local = Transform::fromBasis(in.rec.v3("xBasis"), in.rec.v3("zBasis"), in.rec.v3("position"), in.rec.v3("scale"));
            in.parent = parent;
            const int me = int(L.instances.size());
            L.instances.push_back(in);
            // nested instances: a PNTC group's points, and the other kinds a point carries (System Cracker's moving
            // lasers: SLaserSpline_MovingCD1 holds its SPIS Spline_LaserMovingC1 / D1, the anchors and fields theirs)
            for (size_t k = 1; k < it.children.size(); ++k) {
                const std::string_view ck = it.children[k].name();
                if (ck == "GINS" || ck == "LINS" || ck == "EINS" || ck == "PNTC" || ck == "SPIS" || ck == "CMIS")
                    addInstance(it.children[k], std::string(ck), me);
            }
        };
        for (const auto& [prof, it] : c.items()) {
            const std::string_view t = it->name();
            if (t == "TEXR") {
                const CookedChunk* h = child(it, "TXRH");
                if (!h) continue;
                const auto payload = h->inlinePayload(d);
                LeIn reader(payload.data(), payload.size());
                auto header = TextureHeader::read(reader);
                L.textures[header.nameHash] = {std::move(header.name), header.nameHash, header.width, header.height, child(it, "TGTF")};
            } else if (t == "MATL") {
                const CookedChunk* h = child(it, "MTLH");
                if (!h) continue;
                auto header = MaterialHeader::parse(h->inlinePayload(d));
                if (!header) {
                    L.problems.push_back("material: invalid MTLH header");
                    continue;
                }
                Material material{std::move(*header), {}, {}};
                for (const auto& k : it->children)
                    if (k.name() == "MTLC") material.anims.push_back(readHeaderRecord(d, k));
                if (!material.anims.empty()) material.anim = material.anims.front();
                L.materials[material.nameHash] = std::move(material);
            } else if (t == "MESH") {
                if (const CookedChunk* h = child(it, "MSHH")) {
                    const auto bytes = h->inlinePayload(d);
                    L.meshes[MeshItemHeader::parse(bytes.data(), bytes.size()).hash] = it;
                }
            } else if (t == "GEOB") {
                GeomDef g;
                for (const auto& k : it->children) {
                    if (k.name() == "GEOH") {
                        g.header = readHeaderRecord(d, k), g.name = g.header.str("name"), g.nameHash = g.header.u("nameHash");
                        const Record& r = g.header;
                        g.bboxMin = r.v3("bboxMin"), g.bboxMax = r.v3("bboxMax");
                        g.animHash = r.u("animHash"), g.lightGroup = r.u("lightGroup"), g.collisionHash = r.u("collisionHash");
                        g.nearZFadeRange = r.f("nearZFadeRange"), g.nearZFadeDist = r.f("nearZFadeDist");
                        g.shadowType = uint8_t(r.u("shadowType")), g.shadowExtrusionLength = uint8_t(r.u("shadowExtrusionLength"));
                        g.shadowLOD = uint8_t(r.u("shadowLOD")), g.shadowZCullDist = r.f("shadowZCullDist"), g.minNearFadeAlpha = r.f("minNearFadeAlpha");
                    }
                    else if (k.name() == "GLOD") {
                        const Record r = readHeaderRecord(d, k);
                        g.lods.push_back({r.u("meshHash"), r.f("switchDist")});
                    } else if (k.name() == "SKEL") {
                        for (const auto& s : k.children)
                            if (s.name() == "BONS")
                                for (uint32_t o = 0; o + 76 <= s.payloadSize(); o += 76) {
                                    LeIn r(&d[s.payloadOffset() + o], 76);
                                    Bone b;
                                    b.nameHash = r.u32(), b.parentNameHash = r.u32(), b.xBasis = r.v3(), b.zBasis = r.v3(), b.position = r.v3();
                                    b.name = r.name32();
                                    g.bones.push_back(b);
                                }
                    } else if (k.name() == "LOCA") {
                        for (const auto& s : k.children)
                            if (s.name() == "LCRD") g.locators.push_back(readHeaderRecord(d, s));
                    }
                }
                L.geoms[g.nameHash] = std::move(g);
            } else if (t == "LITB" || t == "EMIT" || t == "CAMC" || t == "PNDC" || t == "SPDS") {
                const CookedChunk* h = it->children.empty() ? nullptr : &it->children[0];
                if (!h) continue;
                Record r = readHeaderRecord(d, *h);
                auto& m = t == "LITB" ? L.lights : t == "EMIT" ? L.emitters : t == "CAMC" ? L.cameras : t == "PNDC" ? L.points : L.splines;
                const uint32_t key = defNameHash(r);
                if (t == "SPDS")
                    if (const CookedChunk* p = child(it, "SPDP")) {
                        auto& pts = L.splinePoints[key];
                        for (uint32_t o = 0; o + 36 <= p->payloadSize(); o += 36) {
                            LeIn rr(&d[p->payloadOffset() + o], 36);
                            std::array<float, 9> v{};
                            for (auto& f : v) f = rr.f32();
                            pts.push_back(v);
                        }
                    }
                if (t == "EMIT")
                    for (const auto& k : it->children)
                        if (k.name() == "EMPC")
                            for (const auto& e : k.children) L.emitterParams[key].push_back(readHeaderRecord(d, e));
                m[key] = std::move(r);
            } else if (t == "PVS " || t == "PVS") {
                for (const auto& k : it->children)
                    if (k.name() == "PVSR") L.pvsRegions.push_back(readHeaderRecord(d, k));
            } else if (t == "GINS" || t == "LINS" || t == "EINS" || t == "PNTC" || t == "SPIS" || t == "CMIS") {
                addInstance(*it, std::string(t), -1);
            }
        }
        for (int i = 0; i < int(L.instances.size()); ++i) L.instanceByName.emplace(L.instances[size_t(i)].nameHash, i);
        for (auto& in : L.instances)
            if (in.parent < 0 && in.parentHash)
                if (auto it = L.instanceByName.find(in.parentHash); it != L.instanceByName.end()) in.parent = it->second;
        return L;
    }
    // world transform: instance transforms are relative to the parent instance (parentHash), e.g. a gun on a ship
    Transform world(const Instance& in) const {
        Transform t = in.local;
        int guard = 0;
        for (int p = in.parent; p >= 0 && guard < 64; p = instances[size_t(p)].parent, ++guard) t = instances[size_t(p)].local * t;
        return t;
    }
    // flag 0x400: owned by an entity / prefab (menus, pickups, enemies: the scripts show or spawn them); 0x001 / 0x011:
    // placed level art
    static bool entityOwned(const Instance& in) { return in.flags & 0x400; }
    const char* defKind(const Instance& in) const {
        if (geoms.count(in.defHash)) return "geom";
        if (lights.count(in.defHash)) return "light";
        if (emitters.count(in.defHash)) return "emitter";
        if (cameras.count(in.defHash)) return "camera";
        if (points.count(in.defHash)) return "point";
        if (splines.count(in.defHash)) return "spline";
        return in.defHash ? "?" : "-";
    }
};


// ---------------------------------------------------------------- the native scene table (install, HSCN)
// A cooked level's scene as flat little-endian records, made by the installer from the level (sceneTableBuild) and
// stored beside its chunk tree (hp_install.h: the file record's table blob, codec 8). The runtime builds its Level from
// it (Level::fromTable) instead of walking the chunk tree and parsing every header; chunks are named by their node
// (depth-first index in the level's tree, as the install index stores it). Bentley-Release/notes/FORMATS.md
// "Native render data".
//   Header (16 + 16 x 8): 'HSCN', u32 version 1, u32 nodes (the level's node count), u32 sections (16); then per
//   section u32 offset, u32 count. Sections (4-aligned, record sizes in sceneTable::k*):
//     0 strings (bytes)        1 textures   2 materials   3 meshes   4 geoms   5 LODs   6 bones   7 locator nodes
//     8 definitions            9 f32 pool (spline points: 9 each)   10 instances   11 u32 pool (material params)
//     12 PVS region nodes      13 MTLC nodes (materials' UV animations)   14 EMPC record nodes (emitters' parameters)
//     15 unused
namespace sceneTable {
inline constexpr uint32_t kVersion = 1, kSections = 16, kNone = 0xFFFFFFFFu;
enum Section : uint32_t { Strings, Textures, Materials, Meshes, Geoms, Lods, Bones, Locators, Defs, Floats, Instances, Words, Pvs, Mtlc, Empc };
#pragma pack(push, 1)
struct TexRec { uint32_t nameHash, name; uint16_t width, height; uint32_t node; };
struct MatRec {
    uint32_t nameHash, name, diffuseHash, envMapHash, normalMapHash, specularMapHash, decalMapHash, shaderTypeHash;
    uint8_t version, blendMode, cullMode, flags, clampModeU, clampModeV, sortLayer, envMapType, envMapBlendMode, pad[3];
    uint8_t diffuseColor[4], specColor[4];
    float specPower;
    uint32_t extraFirst, extraCount, mtlcFirst, mtlcCount;   // (MTLC: nodes in section 13)
};
struct MeshRec { uint32_t hash, node; };
struct GeomRec {
    uint32_t nameHash, name, headerNode;
    float bboxMin[3], bboxMax[3];
    uint32_t animHash, lightGroup, collisionHash;
    float nearZFadeRange, nearZFadeDist, shadowZCullDist, minNearFadeAlpha;
    uint8_t shadowType, shadowExtrusionLength, shadowLOD, pad;
    uint32_t lodFirst, lodCount, boneFirst, boneCount, locFirst, locCount;
};
struct LodRec { uint32_t meshHash; float switchDist; };
struct BoneRec { uint32_t nameHash, parentNameHash; float x[3], z[3], p[3]; uint32_t name; };
// kind 0 light, 1 emitter, 2 camera, 3 point, 4 spline; points: spline points (pointFirst ~0 with no points: an empty
// entry); params: an emitter's EMPC records (nodes in section 14)
struct DefRec { uint32_t kind, key, headerNode, pointFirst, pointCount, paramFirst, paramCount; };
struct InstRec {
    char kind[4];
    uint32_t nameHash, defHash, parentHash, flags, animHash, parentPartHash, pvsHash, lightGroup;
    int8_t sortOffset;
    uint8_t fogGroup, renderPass, pad;
    float local[12];   // x, y, z columns, position
    int32_t parent;
    uint32_t name, itemNode;
};
#pragma pack(pop)
static_assert(sizeof(TexRec) == 16 && sizeof(MatRec) == 72 && sizeof(GeomRec) == 92 && sizeof(BoneRec) == 48 && sizeof(DefRec) == 28 && sizeof(InstRec) == 100,
              "HSCN records");

// the chunks of a tree in depth-first order (the install's node order)
inline std::vector<const CookedChunk*> nodesOf(const Cooked& c) {
    std::vector<const CookedChunk*> out;
    std::function<void(const CookedChunk&)> walk = [&](const CookedChunk& ch) {
        out.push_back(&ch);
        for (const auto& k : ch.children) walk(k);
    };
    for (const auto& r : c.roots) walk(r);
    return out;
}
template <class T>
const T* records(const Bytes& t, Section s, uint32_t* count) {
    const uint32_t off = le32(&t[16 + 8 * s]), n = le32(&t[20 + 8 * s]);
    const size_t unit = std::is_same_v<T, uint8_t> ? 1 : sizeof(T);
    if (uint64_t(off) + uint64_t(n) * unit > t.size()) throw std::runtime_error("scene table: damaged section");
    *count = n;
    return reinterpret_cast<const T*>(t.data() + off);
}
}  // namespace sceneTable

inline Level Level::fromTable(const Cooked& c, const Bytes& t) {
    using namespace sceneTable;
    if (t.size() < 16 + 8 * kSections || std::memcmp(t.data(), "HSCN", 4) != 0 || le32(&t[4]) != kVersion || le32(&t[12]) != kSections)
        throw std::runtime_error("scene table: not an HSCN v1 table");
    const std::vector<const CookedChunk*> order = nodesOf(c);
    if (le32(&t[8]) != order.size()) throw std::runtime_error("scene table: another level's table");
    auto chunk = [&](uint32_t n) -> const CookedChunk* {
        if (n == kNone) return nullptr;
        if (n >= order.size()) throw std::runtime_error("scene table: a node outside the level");
        return order[n];
    };
    uint32_t ns = 0, n = 0;
    const char* strs = reinterpret_cast<const char*>(records<uint8_t>(t, Strings, &ns));
    auto str = [&](uint32_t o) {
        if (o >= ns) throw std::runtime_error("scene table: a string outside the pool");
        return std::string(strs + o, strnlen(strs + o, ns - o));
    };
    Level L;
    L.cooked = &c;
    for (const TexRec* r = records<TexRec>(t, Textures, &n), *e = r + n; r < e; ++r) {
        TextureRef tr;
        tr.name = str(r->name), tr.nameHash = r->nameHash, tr.width = r->width, tr.height = r->height, tr.tgtf = chunk(r->node);
        L.textures.emplace_hint(L.textures.end(), tr.nameHash, std::move(tr));
    }
    uint32_t nw = 0, nmtlc = 0, nempc = 0;
    const uint32_t* words = records<uint32_t>(t, Words, &nw);
    const uint32_t* mtlcNodes = records<uint32_t>(t, Mtlc, &nmtlc);
    const uint32_t* empcNodes = records<uint32_t>(t, Empc, &nempc);
    for (const MatRec* r = records<MatRec>(t, Materials, &n), *e = r + n; r < e; ++r) {
        Material m;
        m.nameHash = r->nameHash, m.name = str(r->name), m.diffuseHash = r->diffuseHash, m.envMapHash = r->envMapHash, m.normalMapHash = r->normalMapHash;
        m.specularMapHash = r->specularMapHash, m.decalMapHash = r->decalMapHash, m.shaderTypeHash = r->shaderTypeHash;
        m.version = r->version, m.blendMode = r->blendMode, m.cullMode = r->cullMode, m.flags = r->flags, m.clampModeU = r->clampModeU;
        m.clampModeV = r->clampModeV, m.sortLayer = r->sortLayer, m.envMapType = r->envMapType, m.envMapBlendMode = r->envMapBlendMode;
        std::memcpy(m.diffuseColor.data(), r->diffuseColor, 4), std::memcpy(m.specColor.data(), r->specColor, 4);
        m.specPower = r->specPower;
        if (uint64_t(r->extraFirst) + r->extraCount > nw) throw std::runtime_error("scene table: material parameters");
        m.extra.assign(words + r->extraFirst, words + r->extraFirst + r->extraCount);
        if (uint64_t(r->mtlcFirst) + r->mtlcCount > nmtlc) throw std::runtime_error("scene table: material animations");
        for (uint32_t k = 0; k < r->mtlcCount; ++k) m.anims.push_back(readHeaderRecord(c.raw, *chunk(mtlcNodes[r->mtlcFirst + k])));
        if (!m.anims.empty()) m.anim = m.anims.front();
        L.materials.emplace_hint(L.materials.end(), m.nameHash, std::move(m));
    }
    for (const MeshRec* r = records<MeshRec>(t, Meshes, &n), *e = r + n; r < e; ++r) L.meshes.emplace_hint(L.meshes.end(), r->hash, chunk(r->node));
    uint32_t nl = 0, nb = 0, nloc = 0;
    const LodRec* lods = records<LodRec>(t, Lods, &nl);
    const BoneRec* bones = records<BoneRec>(t, Bones, &nb);
    const uint32_t* locs = records<uint32_t>(t, Locators, &nloc);
    for (const GeomRec* r = records<GeomRec>(t, Geoms, &n), *e = r + n; r < e; ++r) {
        GeomDef g;
        g.nameHash = r->nameHash, g.name = str(r->name);
        for (int k = 0; k < 3; ++k) g.bboxMin[size_t(k)] = r->bboxMin[k], g.bboxMax[size_t(k)] = r->bboxMax[k];
        g.animHash = r->animHash, g.lightGroup = r->lightGroup, g.collisionHash = r->collisionHash;
        g.nearZFadeRange = r->nearZFadeRange, g.nearZFadeDist = r->nearZFadeDist, g.shadowZCullDist = r->shadowZCullDist, g.minNearFadeAlpha = r->minNearFadeAlpha;
        g.shadowType = r->shadowType, g.shadowExtrusionLength = r->shadowExtrusionLength, g.shadowLOD = r->shadowLOD;
        if (uint64_t(r->lodFirst) + r->lodCount > nl || uint64_t(r->boneFirst) + r->boneCount > nb || uint64_t(r->locFirst) + r->locCount > nloc)
            throw std::runtime_error("scene table: a geometry's lists");
        for (uint32_t k = 0; k < r->lodCount; ++k) g.lods.push_back({lods[r->lodFirst + k].meshHash, lods[r->lodFirst + k].switchDist});
        g.bones.reserve(r->boneCount);
        for (uint32_t k = 0; k < r->boneCount; ++k) {
            const BoneRec& b = bones[r->boneFirst + k];
            Bone o;
            o.nameHash = b.nameHash, o.parentNameHash = b.parentNameHash, o.name = str(b.name);
            for (int j = 0; j < 3; ++j) o.xBasis[size_t(j)] = b.x[j], o.zBasis[size_t(j)] = b.z[j], o.position[size_t(j)] = b.p[j];
            g.bones.push_back(std::move(o));
        }
        for (uint32_t k = 0; k < r->locCount; ++k) g.locators.push_back(readHeaderRecord(c.raw, *chunk(locs[r->locFirst + k])));
        L.geoms.emplace_hint(L.geoms.end(), g.nameHash, std::move(g));
    }
    uint32_t nf = 0;
    const float* floats = records<float>(t, Floats, &nf);
    for (const DefRec* r = records<DefRec>(t, Defs, &n), *e = r + n; r < e; ++r) {
        if (r->kind > 4) throw std::runtime_error("scene table: a definition's kind");
        auto& m = r->kind == 0 ? L.lights : r->kind == 1 ? L.emitters : r->kind == 2 ? L.cameras : r->kind == 3 ? L.points : L.splines;
        m[r->key] = readHeaderRecord(c.raw, *chunk(r->headerNode));
        if (r->kind == 1 && r->paramCount) {
            if (uint64_t(r->paramFirst) + r->paramCount > nempc) throw std::runtime_error("scene table: emitter parameters");
            auto& ps = L.emitterParams[r->key];
            for (uint32_t k = 0; k < r->paramCount; ++k) ps.push_back(readHeaderRecord(c.raw, *chunk(empcNodes[r->paramFirst + k])));
        }
        if (r->kind == 4 && (r->pointCount || r->pointFirst == kNone)) {
            if (r->pointCount && (uint64_t(r->pointFirst) + r->pointCount) * 9 > nf) throw std::runtime_error("scene table: spline points");
            auto& pts = L.splinePoints[r->key];
            for (uint32_t k = 0; k < r->pointCount; ++k) {
                std::array<float, 9> v;
                std::memcpy(v.data(), floats + 9 * size_t(r->pointFirst + k), 36);
                pts.push_back(v);
            }
        }
    }
    for (const uint32_t* r = records<uint32_t>(t, Pvs, &n), *e = r + n; r < e; ++r) L.pvsRegions.push_back(readHeaderRecord(c.raw, *chunk(*r)));
    const InstRec* insts = records<InstRec>(t, Instances, &n);
    L.instances.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        const InstRec& r = insts[i];
        Instance& in = L.instances[i];
        in.kind.assign(r.kind, strnlen(r.kind, 4));
        in.nameHash = r.nameHash, in.defHash = r.defHash, in.parentHash = r.parentHash, in.flags = r.flags, in.animHash = r.animHash;
        in.parentPartHash = r.parentPartHash, in.pvsHash = r.pvsHash, in.lightGroup = r.lightGroup;
        in.sortOffset = r.sortOffset, in.fogGroup = r.fogGroup, in.renderPass = r.renderPass;
        for (int k = 0; k < 3; ++k)
            in.local.x[size_t(k)] = r.local[k], in.local.y[size_t(k)] = r.local[3 + k], in.local.z[size_t(k)] = r.local[6 + k], in.local.p[size_t(k)] = r.local[9 + k];
        if (r.parent < -1 || r.parent >= int32_t(n)) throw std::runtime_error("scene table: an instance's parent");
        in.parent = r.parent, in.name = str(r.name), in.chunk = chunk(r.itemNode);
    }
    for (int i = 0; i < int(L.instances.size()); ++i) L.instanceByName.emplace(L.instances[size_t(i)].nameHash, i);
    return L;
}

}  // namespace hp
