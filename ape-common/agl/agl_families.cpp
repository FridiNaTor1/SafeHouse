#include <cstdio>
#include <cstdlib>
#include <set>
// Agl: the shader families (the shader type objects the original registers at 0x4a5398): which program variant a
// draw uses (each family's vf10) and the constants it sends (each family's vf04 for the material's parameters, the
// program class's vf0c for the per-draw upload). RENDER.md "Shader families" lists each family's registers.
#include "agl_internal.h"
#include "fast_trig.h"

#include <bit>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <numbers>
#include <vector>

namespace agl {

namespace {
struct FamilyInfo {
    Family family;
    const char* name;
};
constexpr FamilyInfo kFamilies[] = {
    {Family::Debug, "Debug"},
    {Family::SlyProp, "SlyProp"},
    {Family::SlyTerrain, "SlyTerrain"},
    {Family::SlyCharacter, "SlyCharacter"},
    {Family::SlyCharacter2, "SlyCharacter2"},
    {Family::SlyCharacterCollectible, "SlyCharacterCollectible"},
    {Family::SlyCharacterEye, "SlyCharacterEye"},
    {Family::SlyCharacterFakeFur, "SlyCharacterFakeFur"},
    {Family::SlyEnvMap, "SlyEnvMap"},
    {Family::SlyPanorama, "SlyPanorama"},
    {Family::SlyShrub, "SlyShrub"},
    {Family::SlyCaustics, "SlyCaustics"},
    {Family::SlyWater2, "SlyWater2"},
    {Family::SlyScreenWarp, "SlyScreenWarp"},
    {Family::SlyShadowMap, "SlyShadowMap"},
    {Family::SlyParticle, "SlyParticle"},
    {Family::SlyTextureWarp, "SlyTextureWarp"},
    {Family::SlyHeightFog, "SlyHeightFog"},
};

void set4(float* d, float x, float y, float z, float w) { d[0] = x, d[1] = y, d[2] = z, d[3] = w; }
void row(float* d, const Mat4& m, int r) { set4(d, m.at(r, 0), m.at(r, 1), m.at(r, 2), m.at(r, 3)); }
std::array<float, 3> normalize3(std::array<float, 3> v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0) v[0] /= l, v[1] /= l, v[2] /= l;
    return v;
}
}  // namespace

const char* FamilyName(Family f) {
    for (const auto& i : kFamilies)
        if (i.family == f) return i.name;
    return "?";
}
Family FamilyOf(uint32_t hash) {
    for (const auto& i : kFamilies)
        if (hp::xmbHash(i.name) == hash) return i.family;
    return Family::Debug;
}

bool ProgramKey::operator<(const ProgramKey& o) const {
    auto t = [](const ProgramKey& k) {
        return uint64_t(k.family) << 48 | uint64_t(k.lit) << 40 | uint64_t(k.points) << 32 | uint64_t(k.spec) << 4 | uint64_t(k.uvx) << 3 |
               uint64_t(k.nrm) << 2 | uint64_t(k.nofog) << 1 | uint64_t(k.skin);
    };
    return t(*this) < t(o);
}

// The GLSL file pair a family is written in and the #defines of a variant. The same list is in
// cmake/vulkan_shaders.py (BENTLEY_PROGRAMS), which compiles every variant to SPIR-V at build time.
static const char* FamilyFile(Family f) {
    switch (f) {
        case Family::SlyProp: case Family::SlyTerrain: case Family::SlyPanorama: case Family::SlyTextureWarp: return "sly_lit";
        case Family::SlyCharacter: case Family::SlyCharacterCollectible: return "sly_character";
        case Family::SlyCharacter2: return "sly_character2";
        case Family::SlyCharacterFakeFur: return "sly_character2";
        case Family::SlyCharacterEye: return "sly_eye";
        case Family::SlyEnvMap: return "sly_envmap";
        case Family::SlyShrub: return "sly_shrub";
        case Family::SlyCaustics: return "sly_caustics";
        case Family::SlyWater2: return "sly_water2";
        case Family::SlyScreenWarp: return "sly_screenwarp";
        case Family::SlyHeightFog: return "sly_heightfog";
        default: return "sly_lit";
    }
}
std::string ProgramKey::defines() const {
    std::string s;
    auto def = [&](const char* n, int v) { s += std::string("#define ") + n + " " + std::to_string(v) + "\n"; };
    def("LIT", lit);
    if (family == Family::SlyProp) def("PROP", 1);
    if (family == Family::SlyTextureWarp) def("WARP", 1);
    // (SlyHeightFog's variant by the texture count, vf10 0x5c8284: 2 -> _W (the warp), 3 -> _W_R (and the ramp))
    if (family == Family::SlyHeightFog) return def("R", nrm ? 1 : 0), def("W", spec ? 1 : 0), s;
    if (spec) def("SPEC", 1);
    if (family == Family::SlyCharacterFakeFur) def("FUR", 1);
    if (nrm) def("NRM", 1);
    if (skin) def("SKIN", 1);
    return s;
}
std::string ProgramKey::name() const {
    std::string n = FamilyName(family);
    if (family == Family::SlyCharacterCollectible) n = "SlyCharacter";
    if (lit == 1) n += "_Lit";
    if (lit == 2) n += std::string("PP_Lit") + (nrm ? "_Nrm" : "") + (spec ? "_Spec" : "");
    if (points) n += "_" + std::to_string(points);
    return n;
}
const char* ProgramFile(const ProgramKey& k) { return FamilyFile(k.family); }

static uint32_t lightingGroup(const Level* level, const InstanceState& instance) {
    if (instance.lightGroupOverride) return *instance.lightGroupOverride;
    if (level && instance.model >= 0 && size_t(instance.model) < level->models.size()) {
        if (const uint32_t group = level->models[size_t(instance.model)].lightGroup) return group;
    }
    return instance.lightGroup;
}

// ---------------------------------------------------------------- program choice (each family's vf10)
// The light set: present when the material is lit (MTLH flags 0x01 -> the runtime material's +0x64 bit 7) and the
// object has lights. The render context's lighting level (+0x2c) then picks per-vertex or per-pixel programs; the
// thresholds differ per family (SlyProp: 1 vertex, 2 per pixel, 3+ per pixel + specular; SlyCharacter: below 3
// vertex, 3 per pixel, 4+ specular). RENDER.md "Lighting mode".
ProgramKey SelectProgram(const DrawContext& ctx, const MaterialState& m, const Prim& p, const InstanceState& in, int pointLights) {
    ProgramKey k;
    k.family = m.family;
    // (and the object has a light set: none when neither its GeomDef nor the instance has a light group; RPCS3's
    // street capture draws the 22 STATIC_BulbSmallA* (Mat_MetalStep_Env, groups 0) with the unlit SlyEnvMap programs
    // and the carpet steps of the same material (group 0x380) with SlyEnvMap_Lit_2 / _3; hp-glass)
    const uint32_t groups = lightingGroup(ctx.level, in);
    const bool lit = m.src && (m.src->flags & 0x01) && p.hasNormal && groups != 0;
    k.points = uint8_t(std::min(pointLights, 3));
    // the skinned variant (the palette in the bone buffer from the instance's boneRow): never chosen before, so every
    // character drew in its bind pose whatever the animation did. Only the character families have one: the others'
    // variant table holds a UVX twin in that slot (RENDER.md "Which variant"), so a skinned prim of a SlyProp /
    // SlyTerrain / SlyPanorama material draws unskinned with the UV transform (RPCS3 rsx_srH: Spark Runner's
    // STATIC_Atom glow rings, skinned meshes, draw SlyPanorama_UVX_V; ours asked for a SKIN variant of sly_lit that
    // the Vulkan layer never built, and the rings were not drawn at all)
    const std::string file = FamilyFile(m.family);
    k.skin = p.skinned && (file == "sly_character" || file == "sly_character2" || file == "sly_eye");
    // the texture count each family's vf04 leaves in the render material (+0x2c): the diffuse, then its own
    // (the specular map is bound only when the normal map was: vf04 0x4979f0 / 0x4883d0 nest it; RPCS3's System Cracker
    // capture, hp-render4: the floor tiles' Mat_ExagonAA has a specular map and no normal map and draws SlyProp_Lit,
    // vertex lit, where counting the specular alone chose the per-pixel program)
    const int n = m.normal ? 1 + (m.specular ? 1 : 0) : 0;
    const bool params = m.src && !m.src->extra.empty();
    int count = 1;
    switch (m.family) {
        case Family::SlyProp: case Family::SlyTerrain: case Family::SlyPanorama: count = 1 + (params ? n : 0); break;
        case Family::SlyCharacter: case Family::SlyCharacterCollectible: count = 2 + (params ? n : 0); break;
        case Family::SlyEnvMap: count = 1 + (m.env ? 1 : 0) + (params ? n : 0); break;
        case Family::SlyCharacter2: count = 2 + (params ? n : 0); break;
        case Family::SlyCharacterFakeFur: count = 3 + (params ? n : 0); break;
        case Family::SlyCharacterEye: count = 3; break;
        default: break;
    }
    if (ctx.lightingMode >= 0) count = ctx.lightingMode;   // (viewer: --lighting N forces it)
    if (lit) switch (m.family) {
        case Family::SlyProp: case Family::SlyPanorama: {
            // (SlyProp's vf04 0x4979f0: a material with fewer than 4 parameters or parameter 3 zero becomes a SlyTerrain
            // one, per pixel only within the distance = parameter 4 (default 30): every SlyProp material of the arcade;
            // RPCS3 draws them with the SlyTerrain-shaped programs)
            const bool asTerrain = m.family == Family::SlyProp && (!m.src || m.src->extra.size() < 4 || m.src->extra[3] == 0);
            k.lit = count == 1 ? 1 : 2, k.spec = count >= 3;
            if (asTerrain && k.lit == 2) {
                float dist = 30.0f;
                if (m.src && m.src->extra.size() > 4) std::memcpy(&dist, &m.src->extra[4], 4);
                const auto c = in.world.point({p.sphere[0], p.sphere[1], p.sphere[2]});
                const float dx = c[0] - ctx.eye[0], dy = c[1] - ctx.eye[1], dz = c[2] - ctx.eye[2];
                if (dx * dx + dy * dy + dz * dz > dist * dist) k.lit = 1, k.spec = false;
            }
            break;
        }
        case Family::SlyTerrain: {
            // per pixel only near the camera: within the material's distance (parameter 3, default 30)
            k.lit = 1;
            if (count > 1) {
                const float dist = m.src->extra.size() > 3 ? m.params[3] : 30.0f;
                const auto c = in.world.point({p.sphere[0], p.sphere[1], p.sphere[2]});
                const float dx = c[0] - ctx.eye[0], dy = c[1] - ctx.eye[1], dz = c[2] - ctx.eye[2];
                if (dx * dx + dy * dy + dz * dz <= dist * dist) k.lit = 2, k.spec = count >= 3;
            }
            break;
        }
        case Family::SlyCharacter: case Family::SlyCharacterCollectible:
            k.lit = count < 3 ? 1 : 2, k.spec = count >= 4;
            break;
        case Family::SlyEnvMap:
            // (2 vertex, 3 per pixel, 4+ per pixel + specular: RPCS3's street capture draws the taxi's windows,
            // Mat_TaxiGlass2 with its normal and specular maps, with SlyEnvMapPP_Lit_Spec_1; hp-glass)
            k.lit = count == 2 ? 1 : 2, k.spec = count >= 4;
            break;
        case Family::SlyCharacter2:
            k.lit = 2, k.nrm = count >= 3 && p.hasTangent;
            break;
        case Family::SlyCharacterFakeFur:
            k.lit = 2, k.nrm = count >= 4 && p.hasTangent;
            break;
        case Family::SlyCharacterEye:
            k.lit = count < 4 ? 1 : 0;
            break;
        case Family::SlyTextureWarp:
            // (vf10 0x5d2110: SlyTextureWarp_Lit when the material is lit and has a light set, else SlyTextureWarp)
            k.lit = 1;
            break;
        case Family::SlyHeightFog:
            break;
        default:
            k.lit = 1;
            break;
    }
    if (!k.lit) k.points = 0, k.spec = false;
    if (m.family == Family::SlyHeightFog) {
        // (unlit; vf04 0x5c7e68 binds the material's env texture as the warp (TEXUNIT1) and its normal-map texture as
        // the ramp (TEXUNIT2, clamped); the variant follows the count: W with the warp, W_R with both. The key's spec /
        // nrm bits carry W / R)
        k.lit = 0, k.points = 0;
        k.spec = m.env != 0;
        k.nrm = m.env != 0 && m.normal != 0;
    }
    return k;
}

// ---------------------------------------------------------------- constants
Mat4 InstanceDrawWorld(const View& view, const InstanceState& in, bool yawFacing) {
    const unsigned mode = (in.flags >> 6) & 3u;
    Mat4 facing;
    if (mode == 1) {
        // GINS facing mode 1 (FUN_0043cce0) rotates the authored basis
        // by the camera's orientation and keeps the object's position.
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col)
                facing.at(row, col) = view.view.at(col, row);
    } else if (mode == 2 && yawFacing) {
        // (Sly 4) mode 2 (FUN_00572b30 with DAT_010dd940, made by FUN_00511670: FUN_0056a490 about the vertical
        // DAT_01164b60 by -atan2 of the camera matrix's (+0x2f0) row 2 x and z, its parabolic sine and cosine): the
        // basis turned about the vertical to the camera's heading, the position kept
        const float a = -std::atan2(view.view.at(0, 2), view.view.at(2, 2));
        const float s = ape::FastSin(a), c = ape::FastCos(a);
        facing.at(0, 0) = c, facing.at(0, 2) = s;
        facing.at(2, 0) = -s, facing.at(2, 2) = c;
    } else {
        return in.world;
    }
    Mat4 world = facing * in.world;
    for (int row = 0; row < 3; ++row) world.at(row, 3) = in.world.at(row, 3);
    return world;
}

void FillConstants(const DrawContext& ctx, const MaterialState& m, const Prim& p, const InstanceState& in, DrawConstants& dc) {
    std::memset(&dc, 0, sizeof dc);
    const Mat4 world = InstanceDrawWorld(*ctx.view, in, ctx.level && ctx.level->instanceYawFacing);
    const Mat4 mvp = ctx.viewProj * world;
    for (int r = 0; r < 4; ++r) row(dc.vc[r], mvp, r);
    // gmUVXForm: the material's UV animation (MTLC: RENDER.md "UV animation"), else the identity
    if (!MaterialUvForm(m, dc.vc[4], dc.vc[5])) {
        set4(dc.vc[4], 1, 0, 0, 0);
        set4(dc.vc[5], 0, 1, 0, 0);
    }
    // the clip z conversion: z * c47.x + w * c47.y (OpenGL: the identity, the projection is already GL style; Vulkan:
    // (z + w) / 2, its 0..w clip range: agl_frame.cpp uploadViewProj)
    if (IsVulkan()) set4(dc.vc[47], 0.5f, 0.5f, 0, 0);
    else set4(dc.vc[47], 1, 0, 0, 0);
    // (SlyPanorama, the sky domes ~1500 m out, has no special depth: the original's far plane is 5000, World::Load)
    // (the per-instance part, cached per pass: DrawContext::lightCache; BENTLEY_AGL_LIGHTS debugging bypasses it)
    static const char* lightsDebug = std::getenv("BENTLEY_AGL_LIGHTS");
    DrawContext::InstanceLights local;
    DrawContext::InstanceLights* cached = nullptr;
    if (ctx.lightCache && !lightsDebug) {
        const size_t idx = size_t(&in - ctx.level->instances.data());
        if (idx < ctx.lightCache->size()) cached = &(*ctx.lightCache)[idx];
    }
    DrawContext::InstanceLights& il = cached ? *cached : local;
    const bool fresh = !cached || il.pass != ctx.lightPass;
    const Level& L = *ctx.level;
    const LightState* accent = in.hudAccentLight >= 0 && size_t(in.hudAccentLight) < L.lights.size()
        ? &L.lights[size_t(in.hudAccentLight)] : nullptr;
    const bool scaledAxes = accent || in.scaledHudLighting;
    // (a scene piece in the HUD's pass: the lights in its scene frame; the eye keeps its place relative to it, the
    // HUD's mapping keeps the view)
    if (fresh) {
        const Mat4 inverseWorld = world.inverse();
        il.inv = in.lightFromScene ? in.lightWorld.inverse() : inverseWorld;
        if (scaledAxes) {
            // The inspection HUD projects points onto the scaled axes in the eye and light constants.
            for (int r = 0; r < 3; ++r) {
                il.inv.at(r, 3) = 0;
                for (int c = 0; c < 3; ++c) {
                    il.inv.at(r, c) = world.at(c, r);
                    il.inv.at(r, 3) -= world.at(c, r) * world.at(c, 3);
                }
            }
        }
        il.eyeObj = (scaledAxes ? il.inv : inverseWorld).point(ctx.eye);
    }
    const Mat4& inv = il.inv;
    const auto eyeObj = il.eyeObj;
    // family registers
    switch (m.family) {
        case Family::SlyProp: {
            // gvs_Color: the instance's colour bytes / 256 (the captures' 0.996094 = 255 / 256 for white)
            const auto& colours = ctx.level->models[size_t(in.model)].textureColours;
            const auto tint = m.src ? colours.find(m.src->diffuseHash) : colours.end();
            for (size_t channel = 0; channel < 4; ++channel) {
                const float component = tint == colours.end() ? 255.0f : float(tint->second[channel]);
                dc.vc[7][channel] = in.colour[channel] * component / 256.0f;
            }
            break;
        }
        case Family::SlyCharacter: case Family::SlyCharacterCollectible: case Family::SlyEnvMap: {
            const Mat4 objToCam = ctx.view->view * world;
            const bool transpose = m.family == Family::SlyEnvMap && L.transposeEnvMapBasis;
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    dc.vc[7 + r][c] = transpose ? objToCam.at(c, r) : objToCam.at(r, c);
            set4(dc.vc[10], eyeObj[0], eyeObj[1], eyeObj[2], 1);   // gvObjSpcCamPos
            break;
        }
        case Family::SlyCharacter2: case Family::SlyCharacterFakeFur:
            for (int r = 0; r < 4; ++r) row(dc.vc[6 + r], world, r);   // gvs_worldMatrix rows (this layer: c6-9 for both)
            break;
        default: break;
    }
    // lights (object space), as the original's light set holds them (RENDER.md "Lights"): c16 the ambient lights' sum,
    // c17 the directional light's colour, c18 the direction to it + its intensity, c19-27 up to three point lights
    // (position, colour, (end, fade / (end - start), 0, fade)). Every colour is the light's colour (x intensity for
    // ambient) x the material's diffuse colour (MTLH diffuseColor / 255: the build function's floats, 0x7f -> 0.498).
    const uint8_t* dcol = m.colourSet ? m.colour : m.src ? m.src->diffuseColor.data() : nullptr;
    const float md[3] = {dcol ? dcol[0] / 255.0f : 1.0f, dcol ? dcol[1] / 255.0f : 1.0f, dcol ? dcol[2] / 255.0f : 1.0f};
    {
        float amb[3]{0, 0, 0}, col[3]{0, 0, 0};
        std::array<float, 3> dir{0, 1, 0};
        float intensity = 0;
        // the GeomDef's light group decides (RSX capture, hp-render4: of 847 point lights the arcade's draws use, every
        // one shares a bit with the draw's GeomDef group, 198 none with the instance's: the prize packages' instances say
        // 0x27 (the fill light), their GeomDef 0x380 (the prize-room lamps), and the original lights them by the lamps);
        // the instance's group only when the GeomDef has none
        const uint32_t groups = lightingGroup(&L, in);
        // The light set (RENDER.md "Lights"): FUN_0044c438 takes the instance's lights that share a lightGroup bit:
        // the ambient of the first ambient light (in the level's order), the strongest directional light (intensity^2
        // x |colour|; the first on a tie); FUN_0044c9a8 then fills the three point-light slots from the light grid:
        // a light is a candidate when the instance's bounding sphere touches the light's sphere (its centre, radius
        // = the reach) and the instance's world box is within the reach; with more than three, the three with the
        // smallest (255 - priority) << 24 | int(centre distance^2), i.e. the highest priority, then the nearest.
        struct Near { uint32_t key; float d; const LightState* l; };
        static thread_local std::vector<Near> points;
        points.clear();
        std::array<float, 3> centre{};
        if (fresh) {
            const Model& model = L.models[size_t(in.model)];
            std::array<float, 3> bmin{1e30f, 1e30f, 1e30f}, bmax{-1e30f, -1e30f, -1e30f};
            for (int c = 0; c < 8; ++c) {
                const auto w = (in.lightFromScene ? in.lightWorld : world).point({(c & 1) ? model.bboxMax[0] : model.bboxMin[0], (c & 2) ? model.bboxMax[1] : model.bboxMin[1],
                                               (c & 4) ? model.bboxMax[2] : model.bboxMin[2]});
                for (int k = 0; k < 3; ++k) bmin[size_t(k)] = std::min(bmin[size_t(k)], w[size_t(k)]), bmax[size_t(k)] = std::max(bmax[size_t(k)], w[size_t(k)]);
            }
            for (int k = 0; k < 3; ++k) centre[size_t(k)] = (bmin[size_t(k)] + bmax[size_t(k)]) * 0.5f;
            const float objR = 0.5f * std::sqrt((bmax[0] - bmin[0]) * (bmax[0] - bmin[0]) + (bmax[1] - bmin[1]) * (bmax[1] - bmin[1]) +
                                                (bmax[2] - bmin[2]) * (bmax[2] - bmin[2]));
            const LightState* ambient = nullptr;
            const LightState* directional = nullptr;
            float dirKey = -1;
            for (const auto& l : L.lights) {
                if (!l.enabled || !(l.lightGroup & groups)) continue;
                if (l.type == 0) {
                    if (!ambient) ambient = &l;
                } else if (l.type == 1) {
                    const float i2 = l.intensity * l.intensity;
                    const float k = i2 * i2 * std::sqrt(l.colour[0] * l.colour[0] + l.colour[1] * l.colour[1] + l.colour[2] * l.colour[2]);
                    if (k > dirKey) dirKey = k, directional = &l;
                } else if (l.type == 2) {
                    const float reach = l.endAtten;
                    const float dx = l.pos[0] - centre[0], dy = l.pos[1] - centre[1], dz = l.pos[2] - centre[2];
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    if (d2 >= (reach + objR) * (reach + objR)) continue;
                    float box = 0;
                    for (int k = 0; k < 3; ++k) {
                        const float v = l.pos[size_t(k)];
                        if (v < bmin[size_t(k)]) box += (v - bmin[size_t(k)]) * (v - bmin[size_t(k)]);
                        else if (v > bmax[size_t(k)]) box += (v - bmax[size_t(k)]) * (v - bmax[size_t(k)]);
                    }
                    if (box > reach * reach) continue;
                    const uint32_t key = (uint32_t(255 - l.priority) << 24) | (uint32_t(int64_t(d2)) & 0xffffffu);
                    points.push_back({key, std::sqrt(d2), &l});
                }
            }
            if (points.size() > 3)
                std::stable_sort(points.begin(), points.end(), [](const Near& a, const Near& b) { return a.key < b.key; });
            static const bool oldSelection = std::getenv("BENTLEY_AGL_NEAREST_LIGHTS") != nullptr;   // (debug: round 2's choice)
            if (oldSelection) {
                for (Near& q : points) q.d = (q.d - objR) / std::max(q.l->endAtten, 1e-3f);
                std::sort(points.begin(), points.end(), [](const Near& a, const Near& b) { return a.d < b.d; });
            }
            il.ambient = ambient, il.directional = directional;
            if (accent) {
                il.nPoints = 1;
                il.points[0] = accent;
            } else {
                il.nPoints = std::min<int>(3, int(points.size()));
                for (int i = 0; i < il.nPoints; ++i) il.points[i] = points[size_t(i)].l;
            }
            il.pass = ctx.lightPass;
        }
        const LightState* ambient = il.ambient;
        const LightState* directional = il.directional;
        // (the ambient's intensity saturated: the arcade's 0.75 counts, Alter Ego's AmbientLevel 1.2 / AmbientActors 1.6
        // send the bare colour x the material, RPCS3 rsx_ae: c16 = #b6b1ff x 0.498 on the bits and Bentley's gun)
        if (ambient)
            for (int k = 0; k < 3; ++k) amb[k] = ambient->colour[k] * std::min(ambient->intensity, 1.0f) * md[k];
        if (directional) {
            for (int k = 0; k < 3; ++k) col[k] = directional->colour[k] * md[k];
            intensity = directional->intensity, dir = directional->dir;
        }
        auto d = normalize3(inv.dir(dir));
        // (w: the material colour's alpha, as the original's constants carry it; no program reads it)
        const float ma = dcol ? dcol[3] / 255.0f : 1.0f;
        int n = il.nPoints;
        if (m.family == Family::SlyCharacterCollectible) {
            // SlyCharacterCollectible's own light rig, not the level's: its program class' vf0c (Sly 4
            // FUN_005c2900 at 0x5c2f5c..0x5c3228, the Hackpack's 0x48cf20 at 0x48d57c) uploads, whenever the draw is lit,
            // ambient = the family's (0.5 0.5 0.5 1) (0x1196f80, set by FUN_005d9890; Hackpack 0xfc7e00) x the material
            // colour (render material +0x40), the directional colour = the family's (0.6 0.6 0.6 1) (0x1196f90) x the
            // material colour, and the direction = the family's (0, 0, 1) (0x1196fa0) through the camera's world rows
            // (0x10dd880..0x10dd8a0: the camera's z axis, towards the viewer) into the object's frame by FUN_0055346c
            // (the dots with the object matrix's axes, not normalised), w 1; vertex c16-18 (SlyCharacter_Lit) or
            // fragment c16-18 (PP); no point lights (the family's program table has no _1.._3 variants). So coins,
            // health pickups and the other collectibles are lit from the camera at a fixed level everywhere; ours had
            // the level's light set (Paris: a dim blue ambient, the directional at 0.5): dark coins.
            const Mat4 camera = ctx.view->view.inverse();
            const std::array<float, 3> z{camera.at(0, 2), camera.at(1, 2), camera.at(2, 2)};
            for (int k = 0; k < 3; ++k)
                d[size_t(k)] = z[0] * world.at(0, k) + z[1] * world.at(1, k) + z[2] * world.at(2, k);
            for (int k = 0; k < 3; ++k) amb[k] = 0.5f * md[k], col[k] = 0.6f * md[k];
            intensity = 1.0f;
            n = 0;
        }
        set4(dc.vc[16], amb[0], amb[1], amb[2], ma);
        set4(dc.vc[17], col[0], col[1], col[2], ma);
        set4(dc.vc[18], d[0], d[1], d[2], intensity);
        for (int i = 0; i < n; ++i) {
            const LightState& l = *il.points[i];
            const auto lp = inv.point(l.pos);
            set4(dc.vc[19 + 3 * i], lp[0], lp[1], lp[2], 1);
            // (measured in RPCS3's command buffer: the colour x the material colour; the intensity goes into the
            // fall-off: (end, intensity / (end - start), 0, intensity))
            set4(dc.vc[20 + 3 * i], l.colour[0] * md[0], l.colour[1] * md[1], l.colour[2] * md[2], 1);
            const float range = std::max(l.endAtten - l.startAtten, 1e-3f);
            set4(dc.vc[21 + 3 * i], l.endAtten, l.intensity / range, 0, l.intensity);
        }
        dc.info[1] = n;
        // BENTLEY_AGL_LIGHTS=substring: the lights chosen for the instances whose name contains it (once per instance)
        const char* dbg = lightsDebug;
        if (dbg && (in.name.find(dbg) != std::string::npos || (!std::strcmp(dbg, "@arcade") && std::fabs(centre[0]) < 15 && std::fabs(centre[2]) < 15 && in.boneRow > 0))) {
            static std::set<std::string> seen;
            char key[160];
            std::snprintf(key, sizeof key, "%s@%.0f,%.0f,%.0f", in.name.c_str(), centre[0], centre[1], centre[2]);
            if (seen.insert(key).second) {
                std::fprintf(stderr, "lightsmat %s %s %s flags %02x md (%.3f %.3f %.3f) col (%.3f %.3f %.3f %.3f) cube (%.3f %.3f %.3f) words", key,
                             m.src ? m.src->name.c_str() : "?", FamilyName(m.family), m.src ? m.src->flags : 0, md[0], md[1], md[2], in.colour[0], in.colour[1],
                             in.colour[2], in.colour[3], in.cubeScale[0], in.cubeScale[1], in.cubeScale[2]);
                if (m.src)
                    for (uint32_t w : m.src->extra) std::fprintf(stderr, " %08x", w);
                if (const std::vector<float>* iw = m.src ? in.wordsFor(hp::xmbHash(m.src->name)) : nullptr) {
                    std::fprintf(stderr, " instance words");
                    for (float w : *iw) std::fprintf(stderr, " %g", w);
                }
                std::fprintf(stderr, " normal %u env %u\n", m.normal, m.env);
                std::fprintf(stderr, "lights %s group %08x amb (%.3f %.3f %.3f) dir (%.3f %.3f %.3f) x %.2f, %zu points in range:", key, groups,
                             amb[0], amb[1], amb[2], col[0], col[1], col[2], intensity, points.size());
                for (const Near& q : points)
                    std::fprintf(stderr, " [%s g%08x c(%.2f %.2f %.2f) i%.2f end %.1f prio %d d %.2f]", q.l->name.c_str(), q.l->lightGroup, q.l->colour[0], q.l->colour[1],
                                 q.l->colour[2], q.l->intensity, q.l->endAtten, int(q.l->priority), q.d);
                for (const auto& l : L.lights)
                    if (l.type < 2 && l.enabled && (l.lightGroup & groups))
                        std::fprintf(stderr, " {%s type %d g%08x c(%.2f %.2f %.2f) i%.2f}", l.name.c_str(), int(l.type), l.lightGroup, l.colour[0], l.colour[1], l.colour[2], l.intensity);
                std::fprintf(stderr, "\n");
            }
        }
    }
    // fragment registers: gvParams (c0), gObjSpcEyePos (c1), gfBlendAlpha (c2: minimum alpha, alpha scale)
    set4(dc.fc[0], m.params[0], m.params[1], m.params[2], m.params[3]);
    set4(dc.fc[1], eyeObj[0], eyeObj[1], eyeObj[2], 1);
    set4(dc.fc[2], 0, 1, 0, 0);
    // the families' own registers that need the lights or the material's parameter words (each family's vf04:
    // MTLH parameters by index, with the defaults the game uses when a material has fewer; RENDER.md per family)
    const auto param = [&](size_t i, float def) { return m.src && m.src->extra.size() > i ? m.params[std::min<size_t>(i, 7)] : def; };
    const auto word = [&](size_t i) -> uint32_t { return m.src && m.src->extra.size() > i ? m.src->extra[i] : 0xff7f7f7fu; };
    const auto fword = [&](size_t i, float def) {
        if (!m.src || m.src->extra.size() <= i) return def;
        float f;
        std::memcpy(&f, &m.src->extra[i], 4);
        return f;
    };
    (void)param;
    switch (m.family) {
        case Family::SlyCharacter2: case Family::SlyCharacterFakeFur: {
            // the ambient cube (c10-15: -x +x -y +y -z +z): the level's AmbCubeColor0..5 (STATIC_EnvProps, x the
            // render context's scale 1.0) x the instance's cube scale (0x486f98: an ARGB word / 255; RPCS3: 0x7f, so
            // the cube x 0.498, w x alpha / 255)
            // (the scale: the upload (Hackpack 0x486f98, Sly 4 FUN_005bc978 at 0x5bcd04) reads the render material's
            // parameter words (+0x7c) at +0x2c: word 11 as a runtime 0xAARRGGBB word / 255 -> x y z w. The cooked file
            // holds the colour as bytes R G B A, which our little-endian word read gives as 0xAABBGGRR, the same layout
            // as the rim colour, word 8 (the Paris rats' Mat_RatTrooper_Main1 file word 0xffffa300 is
            // 0xff00a3ff in RPCS3's heap, and the capture's cube is (0, 0.64, 1) x the level's cube; the Hackpack's
            // greys 0x7f / 0x3f read the same either way). A material with fewer words keeps the instance's scale,
            // 0x7f unless the engine sets it)
            float scale[4]{in.cubeScale[0], in.cubeScale[1], in.cubeScale[2], in.cubeScale[3]};
            if (m.src && m.src->extra.size() > 11) {
                const uint32_t w = m.src->extra[11];
                scale[0] = float(w & 255) / 255, scale[1] = float((w >> 8) & 255) / 255, scale[2] = float((w >> 16) & 255) / 255, scale[3] = float(w >> 24) / 255;
            }
            for (int f = 0; f < 6; ++f) {
                const float* c = ctx.level->env.ambCube[f];
                set4(dc.vc[10 + f], c[0] * scale[0], c[1] * scale[1], c[2] * scale[2], c[3] * scale[3]);
            }
            // (RSX capture, hp-render4: the rim colour word is the file's bytes R G B A (0xAABBGGRR in our read, red in
            // the low byte; the runtime word is 0xAARRGGBB, as word 11) times word 9 (default 2;
            // Murray's 1, Sly's / Dimitri's 2), power word 7; gps_vLightMultParams = (word 10, word 12, 0, 0): word 9 is
            // not the ambient's multiplier, the characters' ambient was doubled)
            const uint32_t rc = word(8);
            const float rs = fword(9, 2.0f) / 255.0f;
            set4(dc.fc[3], float(rc & 255) * rs, float((rc >> 8) & 255) * rs, float((rc >> 16) & 255) * rs, fword(7, 2.5f));
            set4(dc.fc[4], fword(10, 1.0f), fword(12, 1.0f), 0, 0);   // gps_vLightMultParams
            set4(dc.fc[5], fword(13, 1.0f), 0, 0, 0);                              // gps_vFurParams
            break;
        }
        case Family::SlyCharacterEye: {
            // the eye program's upload (C8e6a58::vf0c 0x4887a0; RENDER.md "SlyCharacterEye"): everything from the
            // material's parameter words (the render material's +0x7c array; the eye controller animates them) and
            // the draw's matrix without its scale (0x41ebc8). Two projectors, each a look-at from a point to a point
            // with an up vector (words 3-5, 6-8, 9-11: the iris; 12-14, 15-17, 18-20: the eyelids; the points through
            // the matrix, the up vectors through its rotation), a D3D-style perspective (fov word 1, aspect word 23,
            // near word 21, far word 22; 0x434548) and the bias (0.5, -0.5, 0.5) + 0.5 (0xfc78c0): 0x47b390 ->
            // gmUVProjMtx c4-7 / gmUVEyelidProjMtx c9-12, the iris projector's axis in object space -> c8; c13 =
            // (words 24, 25, 0, 0), c14 = words 28-31, the lids' rotations about z by words 26 / 27 (0x41e288) ->
            // c33-35 / c36-38; fragment c0 = (words 15-17, 1), c3 gfEyeParams = (word 0, word 2, 1, 0)
            // (the words: the instance's (the eye controller's, SetMaterialWords), else the material's own when it has
            // them all; absent words as the original's array has them by default: frames 1, frame 1, near 0.1, far 2,
            // aspect 1, pivots (0.5, 0, 0.5, 1), measured in RPCS3's arcade)
            const std::vector<float>* iw = m.src ? in.wordsFor(hp::xmbHash(m.src->name)) : nullptr;
            const size_t nWords = iw ? iw->size() : (m.src ? m.src->extra.size() : 0);
            if (nWords >= 21) {
                auto w = [&](size_t i) -> float {
                    if (iw) {
                        if (i < iw->size()) return (*iw)[i];
                    } else if (m.src && i < m.src->extra.size()) {
                        float f;
                        std::memcpy(&f, &m.src->extra[i], 4);
                        return f;
                    }
                    static const float def[32] = {1, 0.1702f, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.1f, 2, 1, 0, 0, 0, 0, 0.5f, 0, 0.5f, 1};
                    return i < 32 ? def[i] : 0.0f;
                };
                // the draw's matrix without its scale (columns: the object's axes in the world); a scene piece in the
                // HUD's pass (a freeze screen's FreezeEntity) keeps its rigid scene matrix: the original draws it in
                // its world place with the scene camera (RSX capture of the Carmelita card: a rigid gvs_worldMatrix,
                // the iris axis c8 a unit vector); the scene-to-HUD mapping scales view depth and would shear the eye
                Mat4 O = in.lightFromScene ? in.lightWorld : world;
                for (int c = 0; c < 3; ++c) {
                    const float l = std::sqrt(O.at(0, c) * O.at(0, c) + O.at(1, c) * O.at(1, c) + O.at(2, c) * O.at(2, c));
                    if (l > 0)
                        for (int r = 0; r < 3; ++r) O.at(r, c) /= l;
                }
                // (the words are relative to the skeleton's root bone; our skinned vertices are in the model's space,
                // where the root sits at wordsOrigin, so the projectors' points (and fc0) are the words + wordsOrigin:
                // the original's skinned draw is placed at its root, so its words and vertices agree. Without this the
                // title's flying Static_Sly / Static_Murray projected their irises from the wormhole's start: dark eyes)
                const std::array<float, 3>& origin = in.wordsOrigin;
                Mat4 P;   // (column-vector form of the row-vector perspective)
                {
                    const float fov = w(1), aspect = w(23), zn = w(21), zf = w(22);
                    const float f = 1.0f / std::tan(fov * 0.5f);
                    P.m = {aspect != 0 ? f / aspect : f, 0, 0, 0, 0, f, 0, 0, 0, 0, zn != zf ? zf / (zn - zf) : 0, -1, 0, 0, zn != zf ? zn * zf / (zn - zf) : 0, 0};
                }
                Mat4 B;
                B.m = {0.5f, 0, 0, 0, 0, -0.5f, 0, 0, 0, 0, 0.5f, 0, 0.5f, 0.5f, 0.5f, 1};
                auto projector = [&](size_t eyeW, std::array<float, 3>* axisObj) {
                    const auto eye = O.point({w(eyeW) + origin[0], w(eyeW + 1) + origin[1], w(eyeW + 2) + origin[2]});
                    const auto at = O.point({w(eyeW + 3) + origin[0], w(eyeW + 4) + origin[1], w(eyeW + 5) + origin[2]});
                    const auto up = O.dir({w(eyeW + 6), w(eyeW + 7), w(eyeW + 8)});
                    const auto z = normalize3({eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]});
                    const auto xa = normalize3({up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]});
                    const std::array<float, 3> ya{z[1] * xa[2] - z[2] * xa[1], z[2] * xa[0] - z[0] * xa[2], z[0] * xa[1] - z[1] * xa[0]};
                    Mat4 L;
                    const std::array<float, 3>* axes[3] = {&xa, &ya, &z};
                    for (int r = 0; r < 3; ++r) {
                        for (int c = 0; c < 3; ++c) L.at(r, c) = (*axes[r])[size_t(c)];
                        L.at(r, 3) = -((*axes[r])[0] * eye[0] + (*axes[r])[1] * eye[1] + (*axes[r])[2] * eye[2]);
                    }
                    if (axisObj) {   // (the axis back through the rotation: the transposed matrix)
                        for (int r = 0; r < 3; ++r) (*axisObj)[size_t(r)] = O.at(0, r) * z[0] + O.at(1, r) * z[1] + O.at(2, r) * z[2];
                    }
                    return B * P * L * O;
                };
                std::array<float, 3> axis{0, 0, 1};
                const Mat4 iris = projector(3, &axis), lids = projector(12, nullptr);
                for (int r = 0; r < 4; ++r) row(dc.vc[4 + r], iris, r), row(dc.vc[9 + r], lids, r);
                set4(dc.vc[8], axis[0], axis[1], axis[2], 1);
                set4(dc.vc[13], w(24), w(25), 0, 0);
                set4(dc.vc[14], w(28), w(29), w(30), w(31));
                for (int k = 0; k < 2; ++k) {
                    const float a = w(26 + size_t(k)), c = std::cos(a), sn = std::sin(a);
                    set4(dc.vc[33 + 3 * k], c, sn, 0, 0), set4(dc.vc[34 + 3 * k], -sn, c, 0, 0), set4(dc.vc[35 + 3 * k], 0, 0, 1, 0);
                }
                set4(dc.fc[0], w(15) + origin[0], w(16) + origin[1], w(17) + origin[2], 1);   // gLocalSpcEyeBone (object space)
                // gfEyeParams: frames, frame, the specular's distance fade (Sly 4 FUN_005be180: the object's view depth
                // x the LOD scale min(1, tan(fovY / 2) / tan(27.5 deg)) (FUN_00520850, DAT_010dd9e4) = d; 1 up to 3 m,
                // then saturate((6 - d) / 3): the Carmelita title card's eyes 1 (RSX capture), the arcade's far ones 0)
                float specular = 1.0f;
                {
                    const Mat4& V = ctx.view->view;
                    const float vz = V.at(2, 0) * world.at(0, 3) + V.at(2, 1) * world.at(1, 3) + V.at(2, 2) * world.at(2, 3) + V.at(2, 3);
                    const float p11 = ctx.view->hasProjection ? std::fabs(ctx.view->projection.at(1, 1))
                                                              : 1.0f / std::tan(ctx.view->fovY * 3.14159265f / 360.0f);
                    const float lodScale = p11 > 0 ? std::min(1.0f, (1.0f / p11) / std::tan(0.47996554f)) : 1.0f;
                    const float d = -vz * lodScale;
                    if (d > 3.0f) specular = std::clamp((6.0f - d) / 3.0f, 0.0f, 1.0f);
                }
                set4(dc.fc[3], w(0), w(2), specular, 0);
                static const bool dbgEye = std::getenv("BENTLEY_AGL_EYES") != nullptr;
                if (dbgEye) {
                    static std::set<std::string> seen;
                    if (seen.insert(in.name + m.src->name).second) {
                        std::fprintf(stderr, "eye %s %s words", in.name.c_str(), m.src->name.c_str());
                        for (size_t i = 0; i < 32; ++i) std::fprintf(stderr, " %zu:%g", i, w(i));
                        std::fprintf(stderr, "\n");
                    }
                }
                break;
            }
            // (a material without the eye words: the iris projected along the object's z onto the eye's bounding
            // sphere, lids open, lit towards the camera)
            const float r = std::max(p.sphere[3], 1e-3f), cx = p.sphere[0], cy = p.sphere[1];
            set4(dc.vc[4], 0.5f / r, 0, 0, 0.5f - 0.5f * cx / r);
            set4(dc.vc[5], 0, -0.5f / r, 0, 0.5f + 0.5f * cy / r);
            set4(dc.vc[6], 0, 0, 0, 0);
            set4(dc.vc[7], 0, 0, 0, 1);
            const auto toEye = normalize3({eyeObj[0] - p.sphere[0], eyeObj[1] - p.sphere[1], eyeObj[2] - p.sphere[2]});
            set4(dc.vc[8], toEye[0], toEye[1], toEye[2], 0);
            for (int k = 9; k <= 12; ++k) set4(dc.vc[k], 0, 0, 0, k == 12 ? 1.0f : 0.0f);
            set4(dc.vc[13], -1, 0, 0, 0);
            set4(dc.vc[14], 0, 0, 0, 0);
            set4(dc.vc[33], 1, 0, 0, 0), set4(dc.vc[34], 0, 1, 0, 0), set4(dc.vc[36], 1, 0, 0, 0), set4(dc.vc[37], 0, 1, 0, 0);
            set4(dc.fc[0], p.sphere[0], p.sphere[1], p.sphere[2], 1);   // gLocalSpcEyeBone
            set4(dc.fc[3], 1, 1, 0.3f, 0);                               // gfEyeParams: frames, frame, specular
            break;
        }
        case Family::SlyCharacter: case Family::SlyCharacterCollectible:
            // gvParams as SlyEnvMap's (the same program-class base, C8e6c70::vf08; RSX captures of the street and the
            // title, hp-glass): x / y / z the parameter words 0..2 only with a normal map, else 0; w = 1 when the
            // material has an environment map AND envMapBlendMode 2: the Paris cars' Mat_ParisCar*GlassA (env map,
            // mode 2) draw with (1, 8, 1, 1), their Main / Under (normal map, no env map, mode 2) with (1, 12, 4, 0),
            // the lights / tyres / beams (no maps) with 0. w = 1 lets the reflection replace the diffuse under the
            // diffuse alpha (c = diffuse (1 - a w) + env a); ours had 0, the windows' diffuse added under the reflection.
            if (m.normal) set4(dc.fc[0], m.params[0], m.params[1], m.params[2], 0);
            else set4(dc.fc[0], 0, 0, 0, 0);
            dc.fc[0][3] = m.env && m.src && m.src->envMapBlendMode == 2 ? 1.0f : 0.0f;
            break;
        case Family::SlyEnvMap: {
            // gvParams, set per draw by the program class C8e6c70::vf08 (0x48fd80, disassembled): x / y / z = the render
            // material's slots 0..2, which C8e6c90::vf04 (0x490fd0) writes from words 0..2 only when the material has a
            // normal map (after its texture is found, 0x4910e4 .. 0x4911a0, and only with 0xebd738 bit 7 clear), else
            // 0; w = 1.0 when the render material's +0x78 top nibble is 2, which vf04 sets from the MTLH's
            // envMapBlendMode (the definition's +0x4c, 0x3e6794): 2 -> 2, anything else -> 3. (vf04's own slot 3,
            // "4+ words and word 3 non-zero", is never uploaded.) The ship's Mat_SlyEnvMapSpaceship, the holograms and
            // the switch screens (envMapBlendMode 2): w 1, as RPCS3 captured; the crystals' Mat_SlyEnvTankBarrier and
            // the arcade's (3): 0.
            const float w = m.src && m.src->envMapBlendMode == 2 ? 1.0f : 0.0f;
            if (m.normal) set4(dc.fc[0], m.params[0], m.params[1], m.params[2], w);
            else set4(dc.fc[0], 0, 0, 0, w);
        }
            // gfBlendAlpha is register 1 here (x unused, y alpha scale, z: the vertex alpha masks the reflection)
            set4(dc.fc[1], 0, 1, fword(3, 0.0f) != 0.0f || (m.src && m.src->extra.size() > 3 && m.src->extra[3]) ? 1.0f : 0.0f, 0);
            break;
        case Family::SlyShrub:
            set4(dc.vc[4], in.colour[0], in.colour[1], in.colour[2], in.colour[3]);   // gvs_Color
            set4(dc.vc[5], in.world.at(0, 3), in.world.at(1, 3), in.world.at(2, 3), 1);   // gvs_Pos
            set4(dc.vc[6], 0, 0, 0, 0);   // gvs_Params1: the wind (amplitude 0: the rest pose)
            break;
        case Family::SlyCaustics:
            // gps_params (the program's vf08, 0x484e70): 1 / the material's parameters 2 and 3 (the caustics map's
            // frame size: Lightblink_C's 64 frames x 16)
            set4(dc.fc[0], 1.0f / (param(2, 0) != 0 ? param(2, 0) : 1.0f), 1.0f / (param(3, 0) != 0 ? param(3, 0) : 1.0f), 0, 0);
            break;
        case Family::SlyWater2: {
            const auto camDir = normalize3(inv.dir({-ctx.view->view.at(2, 0), -ctx.view->view.at(2, 1), -ctx.view->view.at(2, 2)}));
            set4(dc.vc[8], eyeObj[0], eyeObj[1], eyeObj[2], 1);
            set4(dc.vc[9], camDir[0], camDir[1], camDir[2], 0);
            set4(dc.vc[12], 0, 1, 0, 0);
            set4(dc.vc[33], 1, 1, 1, 1);
            set4(dc.vc[36], 0, 0, 0, -1e6f), set4(dc.vc[37], 0, 0, 0, 1);
            set4(dc.vc[40], 0.5f, 0, 0, 0);
            set4(dc.vc[41], 1, 0, 0, 0), set4(dc.vc[42], 0, 1, 0, 0), set4(dc.vc[43], 0, 0, 0, 0);
            set4(dc.vc[44], 1, 0, 0, 0), set4(dc.vc[45], 0, 1, 0, 0), set4(dc.vc[46], 0.5f, 0.5f, 0, 0);
            set4(dc.fc[0], 0.2f, 0.2f, 0, 0);
            set4(dc.fc[4], 1, 0, 0, 0);
            if (m.extendedWater) {
                // The v4 block stores two bump strengths, tilings and angles and a reflection intensity.
                set4(dc.fc[0], fword(2, 0.2f), fword(5, 0.2f), 0, 0);
                set4(dc.fc[2], eyeObj[0], eyeObj[1], eyeObj[2], 1);
                set4(dc.fc[4], fword(17, 1), 0, 0, 0);
                set4(dc.fc[5], m.normal ? 1.0f : 0.0f, 1, 0, 0);   // wake map present, extended water
                const auto& tint = m.src->diffuseColor;
                set4(dc.vc[33], tint[0] / 255.0f, tint[1] / 255.0f, tint[2] / 255.0f, tint[3] / 255.0f);

                const auto waterParam = [&](size_t i, float fallback) {
                    const float value = fword(i, fallback);
                    return std::isfinite(value) ? value : fallback;
                };
                set4(dc.vc[34], waterParam(12, 1), waterParam(13, 1), 0, 0);
                dc.fc[5][2] = waterParam(14, 1);  // scale the shared bump offset for the wake sample
                // Project a world-space Y displacement. Express camera depth and wave directions
                // in the mesh's coordinates so translated, rotated and scaled instances share the wave field.
                const Mat4 modelView = ctx.view->view * world;
                set4(dc.vc[9], -modelView.at(2, 0), -modelView.at(2, 1), -modelView.at(2, 2), 0);
                set4(dc.vc[35], ctx.viewProj.at(0, 1), ctx.viewProj.at(1, 1),
                     ctx.viewProj.at(2, 1), ctx.viewProj.at(3, 1));
                constexpr double cycle = 2 * std::numbers::pi;
                for (int layer = 0; layer < 2; ++layer) {
                    const float tiling = waterParam(6 + layer, 1);
                    const float radians = std::fmod(waterParam(8 + layer, 0), 360.0f) * (ape::kPi / 180.0f);
                    const float c = ape::FastCos(radians);
                    const float s = ape::FastSin(radians);
                    const double u = waterParam(layer * 3, 0);
                    const double v = waterParam(layer * 3 + 1, 0);
                    const int bumpRow = 41 + layer * 3;
                    set4(dc.vc[bumpRow], tiling * c, tiling * s, 0, 0);
                    set4(dc.vc[bumpRow + 1], -tiling * s, tiling * c, 0, 0);
                    set4(dc.vc[bumpRow + 2], float(std::fmod((c * u - s * v) * L.elapsedSeconds, 1.0)),
                         float(std::fmod((s * u + c * v) * L.elapsedSeconds, 1.0)), 0, 0);

                    const int waveWord = 25 + layer * 3;
                    const float wavelength = waterParam(waveWord + 1, 0);
                    const float waveNumber = wavelength > 0 ? float(cycle) / wavelength : 0;
                    const float number = std::isfinite(waveNumber) ? waveNumber : 0;
                    const float speed = waterParam(waveWord + 2, 0);
                    const float phase = float(std::fmod(number * double(speed) * L.elapsedSeconds, cycle));
                    const float amplitude = number > 0 ? waterParam(waveWord, 0) : 0;
                    const float distance = waterParam(31 + layer, layer == 0 ? 0.0f : 1.0f);
                    set4(dc.vc[36 + layer], number, amplitude, phase, distance);
                    const double length = std::hypot(u, v);
                    if (length > 0) {
                        for (int col = 0; col < 4; ++col)
                            dc.vc[38 + layer][col] = float((u * world.at(0, col) + v * world.at(2, col)) / length);
                    }
                }
                if (dc.vc[37][3] <= 0.0f) dc.vc[37][3] = 1.0f;
            }
            break;
        }
        case Family::SlyTextureWarp: {
            // the material's ten words (vf04 0x5d2160: 8 and 9 degrees -> radians) and the program's upload
            // (0x5d16a8 / 0x5d1348): gvIndirectMtx1 / 2 (c6-8 / c9-11) = a rotation by word 8 / 9 about z, its third
            // row the fractional part of that rotation x (word 0, word 1) / (word 3, word 4) x the game's clock;
            // gvBumpParams (fc1) = (word 2, word 5)
            const float t = float(std::fmod(L.elapsedSeconds, 4096.0));
            auto warp = [&](int row, float su, float sv, float degrees) {
                const float a = degrees * 0.017453292f, c = std::cos(a), s = std::sin(a);
                const float x = c * su * t - s * sv * t, y = s * su * t + c * sv * t;
                set4(dc.vc[row], c, s, 0, 0);
                set4(dc.vc[row + 1], -s, c, 0, 0);
                set4(dc.vc[row + 2], x - std::floor(x), y - std::floor(y), 0, 0);
            };
            warp(6, fword(0, 0), fword(1, 0), fword(8, 0));
            warp(9, fword(3, 0), fword(4, 0), fword(9, 0));
            set4(dc.fc[1], fword(2, 0), fword(5, 0), 0, 0);
            break;
        }
        case Family::SlyHeightFog: {
            // vf04 0x5c7e68: words 2 and 8 degrees -> radians; RPCS3's capture of Japan Rooftops' fog
            // sheet (ref/j7b c50 / c110, Mat_Roof_SlyHeightFog's 17 words) gives the program's upload:
            //   gvs_vWaveParams[i] = (2 pi / word 4 | 10, word 3 | 9, the wave number x word 5 | 11 x the clock)
            //   gvs_vWaveDir[i] = normalize(word 0, 0, word 1) | normalize(word 6, 0, word 7)
            //   gps_vIndirectMtx1 / 2 = rows (word 12 (c, s), word 13 (-s, c)) by word 2 / 8, the third row the
            //     fractional part of the rotation x (word 0, word 1) / (word 6, word 7) x the clock
            //   gps_vFogParams = (word 15, word 14, the ramp's lod, word 16); gps_vDepthParams the projection's
            //     (near, far, 1 / near, 1 / far - 1 / near)
            const float t = float(std::fmod(L.elapsedSeconds, 4096.0));
            const Mat4 vp = ctx.viewProj;
            for (int r = 0; r < 4; ++r) row(dc.vc[r], vp, r), row(dc.vc[6 + r], world, r);
            auto wave = [&](int reg, float length, float amplitude, float speed, float dx, float dz, int dirReg) {
                const float k = length != 0 ? 6.2831855f / length : 0.0f;
                set4(dc.vc[reg], k, amplitude, float(std::fmod(double(k) * speed * t, 6.283185307179586)), 0);
                const float l = std::sqrt(dx * dx + dz * dz);
                set4(dc.vc[dirReg], l > 0 ? dx / l : 1.0f, 0, l > 0 ? dz / l : 0.0f, 1);
            };
            wave(11, fword(4, 1), fword(3, 0), fword(5, 0), fword(0, 0), fword(1, 0), 13);
            wave(12, fword(10, 1), fword(9, 0), fword(11, 0), fword(6, 0), fword(7, 0), 14);
            auto indirect = [&](int reg, float su, float sv, float degrees) {
                const float a = degrees * 0.017453292f, c = std::cos(a), s = std::sin(a);
                const float x = c * su * t - s * sv * t, y = s * su * t + c * sv * t;
                set4(dc.vc[reg], fword(12, 1) * c, fword(12, 1) * s, 0, 0);
                set4(dc.vc[reg + 1], -fword(13, 1) * s, fword(13, 1) * c, 0, 0);
                set4(dc.vc[reg + 2], x - std::floor(x), y - std::floor(y), 0, 0);
            };
            indirect(20, fword(0, 0), fword(1, 0), fword(2, 0));
            indirect(23, fword(6, 0), fword(7, 0), fword(8, 0));
            const float n = ctx.view->nearZ, f = ctx.view->farZ;
            set4(dc.fc[0], 1.0f / n, 1.0f / f - 1.0f / n, n, f);
            float rampLod = 0;
            if (m.src && m.normal) {
                const auto ramp = L.textureByHash.find(m.src->normalMapHash);
                if (ramp != L.textureByHash.end()) {
                    // FUN_005c7290 applies an affine transform to the IEEE
                    // double representation, approximating distance^0.2.
                    const float dx = ctx.eye[0] - world.at(0, 3);
                    const float dy = ctx.eye[1] - world.at(1, 3);
                    const float dz = ctx.eye[2] - world.at(2, 3);
                    const double distance = std::max(1.0f, std::sqrt(std::fma(dz, dz, std::fma(dx, dx, dy * dy))));
                    constexpr double exponent = 0.2f;
                    constexpr double bias = double(std::bit_cast<int64_t>(1.0)) * (1.0 - exponent);
                    const double encoded = double(std::bit_cast<int64_t>(distance));
                    const auto result = int64_t(std::fma(encoded, exponent, bias));
                    const float lod = float(std::bit_cast<double>(result)) - 1.0f;
                    rampLod = std::clamp(lod, 0.0f, float(L.textures[size_t(ramp->second)].levels));
                }
            }
            set4(dc.fc[1], fword(15, 5.0f), fword(14, 0.5f), rampLod, fword(16, 0.2f));
            break;
        }
        case Family::SlyScreenWarp:
            // FUN_005cd770 puts the draw instance alpha into the warp vertex colour.
            set4(dc.vc[4], 1, 1, 1, in.colour[3]);
            set4(dc.fc[0], 0, 0, 0.05f, 1), set4(dc.fc[1], 0, 0, 0.05f, 1);
            break;
        default: break;
    }
    // fog (c32) and the fog colour (fragment c32, kept in fc6)
    // (the level's fog sets, STATIC_EnvProps; c32 = (start, 1 / (end - start), 0, maximum = the colour's alpha); fragment
    // c32 the colour. RPCS3's capture of Japan Rooftops (ref/j7b c50, 4828 draws, both sets on: set 0
    // 25..50, set 1 25..75, maximum 0.4): the sky queue (sort layer 0x28) takes set 0, every other draw set 1, and the
    // material's flag 0x04 turns the fog on: Mat_CloudMatte / FogMatte (0x0e) (25, 0.04, 0, 0.4), Mat_Roof_BackgroundMatte
    // (0x1a) (25, 0.04, 0, 0); the level's 0x1f materials (25, 0.02, 0, 0.4); the light volumes (Mat_JPa_MoonRaysA 0x0b),
    // the height fog (0x1b), the coals (0x0a) and the particles (25, 0.02, 0, 0). Ours fogged every material without
    // 0x04 by set 0: the additive light shafts were mixed towards the fog colour into flat green wedges. The Hackpack's
    // arcade (set 0 off, set 1 50..250) reads the same either way)
    {
        const bool sky = m.src && m.src->sortLayer == 0x28;
        const EnvProps::Fog& f = ctx.level->env.fog[sky ? 0 : 1];
        const bool fogged = m.src && (m.src->flags & 0x04);
        set4(dc.vc[32], f.start, 1.0f / std::max(f.end - f.start, 1e-3f), 0, f.enable && fogged && !ctx.hud ? f.colour[3] : 0.0f);
        set4(dc.fc[6], f.colour[0], f.colour[1], f.colour[2], f.colour[3]);
    }
    // fragment registers: gvParams (c0), gObjSpcEyePos (c1), gfBlendAlpha (c2: minimum alpha, alpha scale)
    // the RSX's fixed-function alpha test (material flag 0x20, reference 8, GREATER)
    set4(dc.fc[7], m.alphaTest ? 8.0f / 255.0f : -1.0f, 0, 0, 0);
    dc.info[0] = 0;
}

}  // namespace agl
