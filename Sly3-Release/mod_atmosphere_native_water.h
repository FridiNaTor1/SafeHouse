#pragma once

#include "mod_atmosphere.h"
#include "mod_shader_options.h"
#include "runtime/command_rights.h"
#include "runtime/game_host.h"
#include "runtime/library.h"
#include "runtime/port_arrival.h"
#include "runtime/world_map.h"
#include "disc.h"
#include "game/sly3.h"
#include "scene.h"
#include "lo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace slyforge::native_water {

// Only a verified, running guest with level.write can opt into this pass.
// Names refer to the current disc's level table, not a hardcoded mod ID.
struct Profile {
    std::string owner;
    Atmosphere local, replacement;
    bool ocean = false;
    float localWater = 0.f;
};

// Tint and rotate the user's current relative to the open-water palette.
// The map may be translated or edited without changing these regional looks.
inline void localStyle(Atmosphere& out, const std::string& code, float strength) {
    if (strength <= 0.f) return;
    struct Style { const char* level; glm::vec3 color; glm::vec2 drift; };
    static const Style styles[] = {
        {"p_ext", {.035f,.43f,.55f}, { .90f,-.41f}},
        {"v_ext", {.028f,.36f,.42f}, { .32f, .52f}},
        {"h_ext", {.105f,.32f,.33f}, { .26f,-.38f}},
        {"c_ext", {.085f,.42f,.35f}, { .71f, .49f}},
        {"o_ext", {.250f,.36f,.155f},{-.19f,-.44f}},
        {"m_ext", {.095f,.24f,.36f}, { .38f,1.08f}},
    };
    for (const auto& style : styles) if (code == style.level) {
        out.waterColor = glm::clamp(out.waterColor +
            strength * (style.color - glm::vec3(.03f, .39f, .51f)), 0.f, 1.f);
        const auto axis = glm::mix(glm::vec2(1.f,0.f), style.drift, strength);
        out.waterFlow = axis*out.waterFlow.x + glm::vec2(-axis.y,axis.x)*out.waterFlow.y;
        return;
    }
}

// Geometry group IDs from the local disc. The harbour and open sea
// differ by three, but the comparable lagoon groups differ by eight.
struct WaterGroups {
    int sea, harbour, harbourEdge, lagoon, dam, canalUpper, canalLower, creek, pond, river;
};
inline const WaterGroups& waterGroups() {
    static constexpr WaterGroups pal{56179,58260,58258,153490,109100,110177,110172,130136,130143,87847};
    static constexpr WaterGroups usa{56176,58257,58255,153482,109094,110171,110166,130130,130137,87841};
    return g_disc.Region() == DISCREGION::Usa ? usa : pal;
}

struct Layer {
    size_t slot, index;
    int group;
    glm::vec3 center, half;
    bool broad;
};

// Look up the water material, never arbitrary horizontal terrain. Atlas
// placements clone the groups but replace the object ID with the tile body.
inline void indexLayers(std::vector<Layer>& result, const SCENEGLOBSET& draw,
                        size_t slot, bool waterObject) {
    if (!draw.pglobset) return;
    const auto& ids = waterGroups();
    const auto& groups = draw.pglobset->aglob;
    for (size_t i = 0; i < groups.size(); ++i) {
        const auto& g = groups[i];
        if (g.rp != 3 && g.rp != 10) continue;
        // Open sea, harbour, island and lagoon. Separate detail layers
        // supply canal ripples, the two lock levels and local pools.
        const bool broad = g.n0 == ids.sea || g.n0 == ids.harbour || g.n0 == ids.harbourEdge || g.n0 == 13766 ||
                           g.n0 == 31492 || g.n0 == 31494 || g.n0 == 31496;
        if (!broad && !(waterObject && g.rp == 10) && g.n0 != ids.lagoon &&
            g.n0 != ids.dam && g.n0 != ids.canalUpper && g.n0 != ids.canalLower &&
            g.n0 != ids.creek && g.n0 != 30389 && g.n0 != ids.river) continue;
        const int ref = g.iglobTemplate;
        const auto& mesh = ref >= 0 && size_t(ref) < groups.size() ? groups[ref] : g;
        if (mesh.avtx.empty() || !mesh.abone.empty()) continue;
        auto lo = mesh.avtx.front().pos, hi = lo;
        for (const auto& v : mesh.avtx) {
            lo = glm::min(lo, v.pos);
            hi = glm::max(hi, v.pos);
        }
        result.push_back({slot, i, g.n0, (lo + hi) * .5f, (hi - lo) * .5f, broad});
    }
}

// Scenery is appended after the world's permanent placements and disappears
// at the end of the draw. Keep only indices and weak ownership across frames.
struct Catalog {
    unsigned serial = 0;
    size_t scanned = 0;
    std::weak_ptr<GLOBSET> first;
    std::vector<Layer> permanent;
    struct Tile {
        std::weak_ptr<GLOBSET> mesh;
        std::vector<Layer> layers;
    };
    std::vector<Tile> extra;

    void update(unsigned world, const SCENE& scene, const std::vector<ALO*>& objects) {
        const size_t count = std::min(objects.size(), scene.aglobset.size());
        if (world != serial || scanned > count ||
            (scanned && first.lock() != scene.aglobset.front().pglobset)) {
            permanent.clear();
            extra.clear();
            scanned = 0;
            serial = world;
        }
        if (!scanned && count) first = scene.aglobset.front().pglobset;
        if (scanned != count) extra.clear();
        for (; scanned < count; ++scanned) {
            auto* object = objects[scanned];
            indexLayers(permanent, scene.aglobset[scanned], scanned, object && object->Cid() == S3CID(0x59));
        }
        extra.resize(scene.aglobset.size() - count);
        for (size_t i = count; i < scene.aglobset.size(); ++i) {
            auto& item = extra[i - count];
            const auto& draw = scene.aglobset[i];
            if (item.mesh.lock() == draw.pglobset) continue;
            item.mesh = draw.pglobset;
            item.layers.clear();
            indexLayers(item.layers, draw, i, false);
        }
    }
};

struct Pass {
    std::array<Profile, sly3::CWORLD> worlds;
    struct Look {
        std::string owner;
        PostEffects effects;
    };
    std::vector<Look> looks;
    int previewRecord = -1;
    Catalog catalog;
    std::vector<std::pair<size_t,size_t>> hidden;
    int reported = -1;
    unsigned reportedSerial = 0;

    bool load(const std::array<Atmosphere, sly3::CWORLD>& levels, int preview) {
        bool any = false;
        previewRecord = preview;
        looks.clear();
        for (const auto& pkg : library::enabled) {
            if (!(pkg.commandRights & commands::LevelWrite) || !pkg.worldRead || pkg.settings.empty()) continue;
            auto value = [&](const std::string& key, float fallback, float low, float high) {
                for (const auto& [name, number] : pkg.settings)
                    if (name == key && std::isfinite(number)) return std::clamp(float(number), low, high);
                return fallback;
            };
            // A standalone look needs neither a water profile nor a custom
            // level. Keep the two owners separate to preserve both effects.
            PostEffects post;
            post.bloom = value("sf_bloom", 0, 0, 2);
            post.threshold = value("sf_bloom_threshold", .75f, 0, 1);
            post.radius = value("sf_bloom_radius", 6, 1, 16);
            post.knee = value("sf_bloom_knee", .15f, 0, .5f);
            post.exposure = value("sf_exposure", 0, -1, 1);
            post.contrast = value("sf_contrast", 1, .5f, 1.5f);
            post.saturation = value("sf_saturation", 1, 0, 2);
            post.warmth = value("sf_warmth", 0, -1, 1);
            post.vignette = value("sf_vignette", 0, 0, 1);
            post.rays = value("sf_rays", 0, 0, 2);
            post.occlusion = value("sf_occlusion", 0, 0, 2);
            post.indirect = value("sf_indirect", 0, 0, 2);
            if (post.enabled()) {
                looks.push_back({pkg.id, post});
                any = true;
            }
            const bool replace = value("sf_water_replace", 0, 0, 1) == 1;
            for (int i = 0; i < sly3::CWORLD; ++i) {
                if (i == preview) continue;
                const auto code = g_disc.SzWorldElf(i);
                if (code.empty()) continue;
                const bool ocean = replace && value("sf_ocean_" + code, 0, 0, 1) == 1;
                const bool surface = ocean || (replace && value("sf_water_" + code, 0, 0, 1) == 1);
                const float fog = value("sf_fog_" + code, 0, 0, 2);
                // Sky opt-in is scoped to the same outdoor records as the
                // water / fog profile. Never put a moon inside every interior.
                const bool sky = value("sf_sky_" + code, 0, 0, 1) == 1 ||
                    ((surface || fog > 0) && value("sf_sky", 0, 0, 1) == 1);
                if (!surface && !sky && fog <= 0) continue;
                auto& p = worlds[i];
                p.owner = pkg.id;
                p.local = levels[i];
                if (sky) {
                    auto& s = p.local;
                    s.sky = true;
                    s.skyMix = value("sf_sky_mix", .95f, 0, 1);
                    s.zenith = {.018f,.045f,.155f};
                    s.horizon = {.32f,.415f,.64f};
                    s.cloudCover = value("sf_clouds", .46f, 0, 1);
                    s.cloudDensity = value("sf_cloud_density", .57f, 0, 1);
                    s.cloudSpeed = value("sf_cloud_speed", .8f, -3, 3);
                    s.clouds = s.cloudCover > 0 && s.cloudDensity > 0;
                    s.moonYaw = value("sf_celestial_yaw", 135, 0, 360);
                    s.moonElevation = value("sf_celestial_elevation", 20, 0, 85);
                    s.moonLight = value("sf_moonlight", .55f, 0, 2);
                    s.moon = s.moonLight > 0;
                    s.moonSize = 5.f;
                }
                if (fog > 0) {
                    p.local.fog = true;
                    p.local.fogDensity = fog;
                }
                p.ocean = ocean;
                auto& out = p.replacement = p.local;
                out.water = surface;
                out.waterAreas.clear();
                out.waterColor = {value("sf_water_red", .02f, 0, 1), value("sf_water_green", .35f, 0, 1),
                                  value("sf_water_blue", .48f, 0, 1)};
                out.waterOpacity = value("sf_water_opacity", 1, 0, 1);
                out.waterFlow = {value("sf_water_flow_x", 22, -5000, 5000), value("sf_water_flow_y", 0, -5000, 5000)};
                out.waveHeight = value("sf_water_height", 9, 0, 250);
                out.waveLength = value("sf_water_length", 340, 30, 5000);
                out.waveSpeed = value("sf_water_speed", 1, -5, 5);
                out.waterReflection = value("sf_water_reflection", .42f, 0, 1);
                out.foam = value("sf_water_foam", .6f, 0, 1);
                p.localWater = value("sf_water_local_" + code, 0, 0, 100)*.01f;
                localStyle(out, code, p.localWater);
                any = true;
            }
        }
        return any;
    }

    // A real arrival suspends the guest while the player is ashore.
    // Carry only the verified map owner's ID across that unload.
    std::string voyage;
    void leaving(const SW* world) {
        if (port::ashore(world)) return;
        voyage.clear();
        for (const auto& pkg : library::enabled)
            if (GameHost::activePackage(pkg.id, true)) { voyage = pkg.id; break; }
    }

    Atmosphere frame;
    water::Coast coast;
    struct Mask {
        Pass& pass;
        SCENE& scene;
        ~Mask() {
            for (const auto& [slot,index] : pass.hidden) scene.aglobset[slot].afVisible[index] = 1;
            pass.hidden.clear();
        }
    };

    // Preserve the original material if the current backend cannot composite.
    static bool supported(const CAMERA& cam) {
        if (g_fMultiviewPass || cam.sEyeShift3 != 0 || cam.sNear <= 0 || !g_gl.FboScene()) return false;
        bool vulkan = false;
        if (cane::gl::ActiveBackend()) {
#ifdef CANE_VULKAN
            vulkan = CaneVk::Initialized();
#endif
            if (!vulkan) return false;
        }
        if (!atmosphere_detail::backendReady(vulkan)) return false;
        auto& gpu = atmosphere_detail::gpu;
        if (gpu.failed || g_gl.renderWidth <= 0 || g_gl.renderHeight <= 0) return false;
        if (gpu.program && gpu.width == g_gl.renderWidth && gpu.height == g_gl.renderHeight) return true;
        const atmosphere_detail::ScopedState state(vulkan);
        return gpu.allocate(g_gl.renderWidth, g_gl.renderHeight, vulkan);
    }

    const Atmosphere& prepare(int record, const Atmosphere& base, unsigned serial,
                              SCENE& scene, const std::vector<ALO*>& objects, const CAMERA& cam,
                              bool explicitProfile = false) {
        // A per-level profile is authoritative over global guest presets.
        // This includes deliberately disabled water, sky or colour grading.
        if (explicitProfile) {
            coast = {};
            return base;
        }
        const auto& local = prepareWater(record, base, serial, scene, objects, cam);
        if (looks.empty() || !shaderOptions.enabled || record == previewRecord) return local;
        // A single, bounded chain. Last active profile in approved load order
        // wins. During landing only the verified voyage owner may carry it.
        const auto* dock = port::berth(g_psw);
        for (auto it = looks.rbegin(); it != looks.rend(); ++it) {
            if (dock ? dock->record != record || it->owner != voyage : !GameHost::activePackage(it->owner)) continue;
            if (&local != &frame) frame = local;
            frame.post = playerPostEffects(it->effects);
            frame.post.traceQuality = shaderOptions.pathTracing;
            if (!frame.post.traceQuality) frame.post.indirect = 0.f;
            if (!frame.moon) frame.post.rays = 0.f;
            return frame;
        }
        return local;
    }

    const Atmosphere& prepareWater(int record, const Atmosphere& base, unsigned serial,
                                   SCENE& scene, const std::vector<ALO*>& objects, const CAMERA& cam) {
        coast = {};
        const auto* dock = port::berth(g_psw);
        if (dock && dock->passage.level[0] && dock->record == record) {
            // A linked cove borrows the hub's water alone. It never replaces
            // this mission's sky, lighting, fog or native inland water.
            const int hub = port::detail::trip.dock.record;
            if (hub < 0 || hub >= sly3::CWORLD || worlds[hub].owner.empty() ||
                worlds[hub].owner != voyage || cam.pos.z <= dock->centreLocal.z) return base;
            const auto& source = worlds[hub].replacement;
            if (!source.water || source.waterOpacity <= 0 || !supported(cam)) return base;
            frame = base;
            frame.water = true;
            frame.waterColor = source.waterColor;
            frame.waterOpacity = source.waterOpacity;
            frame.waterFlow = source.waterFlow;
            frame.waveHeight = source.waveHeight;
            frame.waveLength = source.waveLength;
            frame.waveSpeed = source.waveSpeed;
            frame.waterReflection = source.waterReflection;
            frame.foam = source.foam;
            auto start = glm::vec2(dock->passage.mouthX,dock->passage.mouthY)+dock->outward*float(dock->passage.cutStart);
            frame.waterAreas.insert(frame.waterAreas.begin(),
                                    WaterArea{glm::vec3(start, dock->centreLocal.z), glm::vec2(1.f)});
            coast.outward = dock->outward;
            return frame = applyShaderOptions(frame);
        }
        const auto& p = worlds[record];
        if (p.owner.empty()) return base;
        if (dock) {
            if (dock->record != record || p.owner != voyage) return base;
        } else if (!GameHost::activePackage(p.owner)) return base;
        auto& env = frame;
        env = applyShaderOptions(p.replacement);
        if (!env.water || env.waterOpacity <= 0 || !supported(cam))
            return frame = applyShaderOptions(p.local);
        if (p.ocean && !dock && GameHost::activePackage(p.owner, true)) {
            float blend = 0.f;
            const int nearby = commands::atlasApi::coastAt(cam.pos.x, cam.pos.y, blend);
            if (nearby >= 0 && nearby < sly3::CWORLD && worlds[nearby].owner == p.owner) {
                const auto& shore = worlds[nearby];
                if (shore.localWater > 0.f && shore.replacement.water) {
                    // The atlas borrows only the nearby water, never its mist or sky.
                    env.waterColor = glm::mix(env.waterColor, shore.replacement.waterColor, blend);
                    env.waterFlow = glm::mix(env.waterFlow, shore.replacement.waterFlow, blend);
                }
            }
        }
        catalog.update(serial, scene, objects);
        const auto& ids = waterGroups();
        auto& areas = env.waterAreas;
        bool haveSea = false, hasLock = false;
        float seaLevel = 0;
        // A lower basin behind a lock is not part of the continuous sea.
        // Derive the dry enclosure from the installed mesh after placement.
        std::vector<WaterArea> protectedBasins;
        std::vector<WaterArea> streamedCanals;
        auto inspect = [&](const Layer& layer, bool streamed) {
            auto& draw = scene.aglobset[layer.slot];
            const size_t i = layer.index;
            if (i >= draw.amatGlob.size() || i >= draw.afVisible.size() ||
                !draw.fTransform || draw.irtgt >= 0) return;
            const auto& m = draw.amatGlob[i];
            const glm::vec3 center(m * glm::vec4(layer.center, 1.f));
            const glm::vec3 half = glm::abs(glm::vec3(m[0]))*layer.half.x +
                                   glm::abs(glm::vec3(m[1]))*layer.half.y +
                                   glm::abs(glm::vec3(m[2]))*layer.half.z;
            if (!(half.x > 0 && half.y > 0 && std::isfinite(glm::dot(center, center)))) return;
            // The dam encloses low ground. Its masonry, unlike the canal's
            // bounding box, stops short of the open entrance to the lock.
            if (layer.group == ids.dam) {
                if (p.ocean && streamed) protectedBasins.push_back({center,glm::vec2(half)});
                if (!streamed) hasLock = true;
                return;
            }
            const bool canal = layer.group == ids.canalUpper || layer.group == ids.canalLower;
            if (p.ocean) {
                if (streamed && !layer.broad) {
                    // The atlas retains the two opaque Holland canal meshes.
                    // Collect their transformed levels before cutting the sea.
                    // Other ponds keep their original material and outline.
                    if (canal && !dock && draw.afVisible[i] && cam.pos.z > center.z &&
                        streamedCanals.size() < MaxWaterAreas) {
                        const int hub = g_disc.IworldFromName("h_ext");
                        if (hub >= 0 && hub < sly3::CWORLD && worlds[hub].owner == p.owner &&
                            worlds[hub].replacement.water)
                            streamedCanals.push_back({center, glm::vec2(half)});
                    }
                    return;
                }
                // Coast tiles have their own transforms and, sometimes, a
                // deeply buried second sea. Only the host sets the sea level.
                if (!streamed && layer.broad && !haveSea) {
                    haveSea = true;
                    seaLevel = center.z;
                }
            } else {
                if (streamed || !draw.afVisible[i] || cam.pos.z <= center.z) return;
                // At the Outback berth this terrain overlay spans the dry
                // landing as well as the beach. Keep its original footprint.
                // The harbour sea and the three lower pools are independent.
                if (dock && layer.group == ids.creek) return;
                const WaterArea area{center, glm::vec2(half)};
                // The lock and its upper canal overlap in XY. Keep their
                // opaque depth as a pixel-accurate mask for the new material.
                if (canal) {
                    coast.depthMargin = .12f;
                    areas.push_back(area);
                    return;
                }
                if (layer.group == ids.creek || layer.group == ids.pond) coast.depthMargin = 18.f;
                if (layer.group != ids.river && layer.group != 30389 && layer.group != ids.lagoon) {
                    // One lake can consist of dozens of coplanar tiles.
                    auto it = std::find_if(areas.begin(), areas.end(), [&](const WaterArea& other) {
                        auto gap = glm::abs(glm::vec2(other.center - center)) - other.halfSize - area.halfSize;
                        return std::abs(other.center.z - center.z) < 1.f && gap.x <= 1.f && gap.y <= 1.f;
                    });
                    if (it == areas.end()) areas.push_back(area);
                    else {
                        auto lo = glm::min(glm::vec2(it->center) - it->halfSize, glm::vec2(center) - area.halfSize);
                        auto hi = glm::max(glm::vec2(it->center) + it->halfSize, glm::vec2(center) + area.halfSize);
                        *it = {{(lo + hi)*.5f, center.z}, (hi - lo)*.5f};
                    }
                }
            }
            if (draw.afVisible[i]) hidden.emplace_back(layer.slot, i);
        };
        for (const auto& layer : catalog.permanent) inspect(layer, false);
        if (p.ocean) {
            for (const auto& tile : catalog.extra)
                for (const auto& layer : tile.layers) inspect(layer, true);
            if (dock) { seaLevel = dock->centreLocal.z; haveSea = true; }
            if (haveSea && cam.pos.z > seaLevel) {
                // The moving bounds cover the complete downward ray range.
                // Wave phase still derives from world XY, including far ports.
                const float extent = std::max(1e6f, (cam.pos.z - seaLevel)*2e4f);
                areas.push_back({{cam.pos.x, cam.pos.y, seaLevel}, glm::vec2(extent)});
                // Partition instead of superimposing the ocean on the
                // inner polder. The canal's own irregular outline, islands
                // and lower floor remain visible on both render backends.
                for(const auto& basin : protectedBasins) {
                    std::vector<WaterArea> parts;
                    for(const auto& a:areas) {
                        auto lo=glm::vec2(a.center)-a.halfSize;
                        auto hi=glm::vec2(a.center)+a.halfSize;
                        auto u=glm::max(lo,glm::vec2(basin.center)-basin.halfSize);
                        auto v=glm::min(hi,glm::vec2(basin.center)+basin.halfSize);
                        if(u.x>=v.x || u.y>=v.y){parts.push_back(a);continue;}
                        auto emit=[&](glm::vec2 l,glm::vec2 h) {
                            if(h.x>l.x && h.y>l.y)
                                parts.push_back({glm::vec3((l+h)*.5f,seaLevel),(h-l)*.5f});
                        };
                        emit(lo,{u.x,hi.y});
                        emit({v.x,lo.y},hi);
                        emit({u.x,lo.y},{v.x,u.y});
                        emit({u.x,v.y},{v.x,hi.y});
                    }
                    areas.swap(parts);
                    if(areas.size()>MaxWaterAreas) break;
                }
                // Keep the sea unmasked. Only the canal rectangles appended
                // after the cut must match a real surface in the depth buffer.
                if (!protectedBasins.empty() && !streamedCanals.empty() &&
                    areas.size() + streamedCanals.size() <= MaxWaterAreas) {
                    coast.depthFrom = int(areas.size());
                    coast.depthMargin = .12f;
                    areas.insert(areas.end(), streamedCanals.begin(), streamedCanals.end());
                }
            }
        } else if (dock && cam.pos.z > dock->centreLocal.z) {
            // The outside sea follows the moored hull. Its boundary faces
            // away from the city, preserving inland pools at their own Z.
            coast.outward = dock->outward;
            const auto start = hasLock ? glm::vec2(dock->centreLocal)
                                       : glm::vec2(dock->shoreLocal) + coast.outward * 225.f;
            areas.insert(areas.begin(), WaterArea{glm::vec3(start, dock->centreLocal.z), glm::vec2(1.f)});
        }
        if (record != reported || reportedSerial != serial) {
            std::printf("studio: guest water %s world=%d surfaces=%zu native=%zu", p.owner.c_str(), record,
                        areas.size(), hidden.size());
            for (const auto& area : areas) std::printf(" z=%.1f", area.center.z);
            std::puts("");
            reported = record;
            reportedSerial = serial;
        }
        if (areas.empty() || areas.size() > MaxWaterAreas) {
            hidden.clear();
            coast = {};
            return frame = applyShaderOptions(p.local);
        }
        for (const auto& [slot,index] : hidden) scene.aglobset[slot].afVisible[index] = 0;
        return frame;
    }
};
} // namespace slyforge::native_water
