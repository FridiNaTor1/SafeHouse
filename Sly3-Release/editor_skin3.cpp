#if defined(_WIN32) && SLY3_EDITOR
// Read-only weight inspector for existing Studio previews. No window, project,
// gameplay, GLB writer or texture decoding. All mappings are actor-local.
#include "game/sly3.h"
#include "animfind.h"
#include "cls.h"
#include "disc.h"
#include "glob.h"
#include "outfit3.h"
#include "region.h"
#include "scene.h"
#include "scenesw.h"
#include "sw.h"
#include "worldaccess.h"
#include "../platform/platform.h"
#include <algorithm>
#include <bit>
#include <filesystem>
#include <map>
#include <string_view>
#include <unordered_map>

bool FResolveWorld(const std::string&, FK&, int&, std::string&);

namespace {
namespace fs = std::filesystem;
constexpr std::uint16_t missing = 0xffff;

void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}
int decimal(std::string_view text) {
    check(!text.empty() && text.size() <= 9, "Invalid integer argument.");
    int v = 0;
    for (char c : text) {
        check(c >= '0' && c <= '9', "Expected an unsigned decimal integer.");
        v = 10 * v + int(c - '0');
    }
    return v;
}

struct Corner {
    // The existing GLB position is a correspondence check only.
    float xyz[3];
    std::uint16_t joints[4] = {missing, missing, missing, missing};
    std::uint8_t weights[4] = {};
};
static_assert(std::endian::native == std::endian::little && sizeof(Corner) == 24);
using Primitive = std::vector<Corner>;
using Bindings = std::vector<Primitive>;

void save(const fs::path& output, const ALO& actor, const Bindings& bindings) {
    check(!bindings.empty() && bindings.size() <= 4096, "Invalid primitive count.");
    const auto header = std::array<std::uint32_t, 5>{0x31424653, std::uint32_t(actor.oid),
        std::uint32_t(actor.Cid()), std::uint32_t(actor.axf.size()), std::uint32_t(bindings.size())};
    FILE* fp = _wfopen(output.c_str(), L"wbx");
    check(fp != nullptr, "Cannot create binding output.");
    bool ok = std::fwrite(header.data(), sizeof(header), 1, fp) == 1;
    for (const auto& primitive : bindings) {
        const auto count = std::uint32_t(primitive.size());
        ok = ok && std::fwrite(&count, sizeof(count), 1, fp) == 1 &&
             std::fwrite(primitive.data(), sizeof(Corner), count, fp) == count;
    }
    check(!std::fclose(fp) && ok, "Incomplete binding output.");
}

// Match editor_model3.cpp's character-only body choice, including the direct
// child body fallback. Accessory objects are not merged into the body.
std::size_t body_entry(const ALO& actor, const SCENE& scene, const std::vector<ALO*>& objects) {
    std::size_t best = 0, selected = objects.size();
    for (std::size_t i = 0; i < objects.size() && i < scene.aglobset.size(); ++i) {
        const auto* part = objects[i];
        const auto& placed = scene.aglobset[i];
        if (!part || !placed.pglobset || (part != &actor && part->paloParent != &actor)) continue;
        std::size_t count = 0;
        for (const auto& g : placed.pglobset->aglob)
            if (g.meshk == MESHK_Strips && !g.fNoMesh) count += g.aindex.size();
        if (!count || (part != &actor && count <= best)) continue;
        best = count;
        selected = i;
        if (part == &actor) break;
    }
    check(selected != objects.size(), "No source body.");
    return selected;
}

Bindings inspect(ALO& actor, ALO* part, const SCENEGLOBSET& placed) {
    check(!actor.axf.empty() && actor.axf.size() <= 512 && placed.pglobset, "Invalid body joint count.");
    const auto origin = MatWorldOfAlo(&actor);
    check(std::abs(glm::determinant(origin)) >= 1e-6f, "Invalid body origin.");
    const auto local = glm::inverse(origin);
    std::unordered_map<const XF*, std::uint16_t> ordinals;
    for (std::size_t i = 0; i < actor.axf.size(); ++i)
        if (actor.axf[i]) ordinals.emplace(actor.axf[i].get(), std::uint16_t(i));
    const auto joint = [&](const XF* xf) {
        // A rigid attachment inherits its nearest body ancestor while its
        // own local records stay at rest (alo.cpp UpdateXfWorld). Only an
        // actual reference chain into this exact actor can establish that.
        for (unsigned depth = 0; xf && depth < 512; ++depth) {
            if (const auto it = ordinals.find(xf); it != ordinals.end()) return it->second;
            xf = xf->pxfRef;
        }
        return missing;
    };
    const auto& globs = placed.pglobset->aglob;
    bool visibleSkin = false;
    std::size_t visible = 0;
    std::map<int32_t, std::size_t> variants;
    for (std::size_t i = 0; i < globs.size() && i < placed.afVisible.size(); ++i) {
        const auto& g = globs[i];
        if (g.meshk != MESHK_Strips || g.fNoMesh || g.aindex.empty()) continue;
        if (placed.afVisible[i]) {
            visible += g.aindex.size();
            visibleSkin |= !g.abone.empty();
        } else variants[g.n0] += g.aindex.size();
    }
    const auto variant = std::max_element(variants.begin(), variants.end(),
        [](auto a, auto b) { return a.second < b.second; });
    const bool fallback = !visibleSkin && variant != variants.end() && variant->second > visible;
    const std::vector<glm::mat4> empty;
    Bindings result;
    std::size_t total = 0, mapped = 0;
    for (std::size_t i = 0; i < globs.size() && i < placed.amatGlob.size() && i < placed.afVisible.size(); ++i) {
        const auto& g = globs[i];
        if (!placed.afVisible[i] && !(fallback && g.n0 == variant->first)) continue;
        const std::size_t source = g.iglobTemplate >= 0 && std::size_t(g.iglobTemplate) < globs.size()
            ? std::size_t(g.iglobTemplate) : i;
        const auto& geometry = globs[source];
        if (geometry.meshk != MESHK_Strips || geometry.fNoMesh) continue;
        const auto& bones = i < placed.aamatBone.size() ? placed.aamatBone[i] : empty;
        // scenesw.cpp uses a template palette only when this instance has no palette.
        const auto paletteIndex = g.abone.empty() ? source : i;
        // The editor can build the rest scene without initializing animation.
        // Resolve the original bone table as BindAloBones would, independently
        // of any cached matrices, which are only for verifying GLB positions.
        const auto& rows = globs[paletteIndex].abone;
        std::vector<std::uint16_t> palette(rows.size(), missing);
        for (std::size_t b = 0; b < rows.size(); ++b) {
            const auto& row = rows[b];
            ALO* owner = row.oid == actor.oid ? &actor :
                dynamic_cast<ALO*>(PloFindSwNearest(part, row.oid));
            if (owner) palette[b] = joint(PxfFindAlo(owner, row.ibone));
        }
        const auto* rigid = i < placed.apxfOwner.size() ? placed.apxfOwner[i] : nullptr;
        // As in PlaceGlobsetRange, an ownerless rigid group is placed by
        // the first transform record of the object carrying that group.
        if (!rigid && !part->axf.empty()) rigid = part->axf.front().get();
        const auto owner = joint(rigid);
        for (const auto& sub : geometry.asubglob) {
            if (!sub.indexCount || sub.indexCount % 3 || sub.firstIndex > geometry.aindex.size() ||
                sub.indexCount > geometry.aindex.size() - sub.firstIndex) continue;
            total += sub.indexCount;
            check(total <= 98304 && result.size() < 4096, "Preview exceeds binding limits.");
            Primitive primitive;
            for (std::size_t j = sub.firstIndex; j < std::size_t(sub.firstIndex) + sub.indexCount; j += 3) {
                std::array<Corner, 3> face{};
                std::array<glm::vec3, 3> positions;
                for (std::size_t k = 0; k < 3; ++k) {
                    const auto vi = geometry.aindex[j + k];
                    check(vi < geometry.avtx.size(), "Invalid source vertex index.");
                    const auto& v = geometry.avtx[vi];
                    auto& corner = face[k];
                    glm::mat4 skin(0);
                    unsigned weight = 0, authored = 0;
                    for (int q = 0; q < 4; ++q) {
                        if (v.abone[q] < palette.size()) authored += v.aw[q];
                        if (!v.aw[q] || v.abone[q] >= bones.size()) continue;
                        weight += v.aw[q];
                        skin += static_cast<float>(v.aw[q]) * bones[v.abone[q]];
                    }
                    if (authored) {
                        // Normalize including unbound influences, retaining the static
                        // remainder. Never transfer their share to another joint.
                        unsigned sum = 0, prev = 0;
                        for (int q = 0; q < 4; ++q) {
                            if (!v.aw[q] || v.abone[q] >= palette.size()) continue;
                            sum += v.aw[q];
                            const unsigned fraction = (255u * sum + authored / 2) / authored;
                            if (palette[v.abone[q]] != missing && fraction > prev) {
                                corner.joints[q] = palette[v.abone[q]];
                                corner.weights[q] = std::uint8_t(fraction - prev);
                            }
                            prev = fraction;
                        }
                    } else if (owner != missing) {
                        corner.joints[0] = owner;
                        corner.weights[0] = 255;
                    }
                    const auto matrix = local * (weight ? skin / static_cast<float>(weight) : placed.amatGlob[i]);
                    const auto p = glm::vec3(matrix * glm::vec4(v.pos, 1));
                    const auto xyz = glm::vec3(p.x, p.z, -p.y) / 100.0f;
                    positions[k] = xyz;
                    for (int axis = 0; axis < 3; ++axis) corner.xyz[axis] = xyz[axis];
                }
                const auto area = glm::length(glm::cross(positions[1] - positions[0], positions[2] - positions[0]));
                if (!std::isfinite(area) || area <= 0.00000001f) continue;
                for (const auto& corner : face) {
                    if (std::ranges::any_of(corner.weights, [](auto v) { return v > 0; })) ++mapped;
                    primitive.push_back(corner);
                }
            }
            if (!primitive.empty()) result.push_back(std::move(primitive));
        }
    }
    check(mapped > 0, "No body joint corresponds to this preview.");
    return result;
}

void read(const fs::path& data, int world, int group, int oid, int cid, const fs::path& output, int outfit) {
    check(data.is_absolute() && fs::is_directory(data) && fs::is_regular_file(data / "installation.json"),
          "Expected a local game installation.");
    check(output.is_absolute() && output.extension() == ".sfb" && !fs::exists(output), "Expected a new .sfb file.");
    check(oid > 0 && cid >= 0x33 && cid <= 0x43 && world <= 1024, "Invalid character selection.");
    cane::userOverride = output.parent_path();
    cane::cacheOverride = output.parent_path();
    cane::dataOverride = data;
    g_disc.SetModsDirectory("");
    g_disc.SetModPackages(false, {});
    std::string error;
    if (!g_disc.FOpen(cane::utf8(data), error)) throw std::runtime_error(error);
    InitLanguage();
    InitClasses();
    FK fk;
    int filter = 0;
    if (!FResolveWorld(std::to_string(world), fk, filter, error)) throw std::runtime_error(error);
    auto sw = std::make_unique<SW>();
    sw->filter = filter;
    g_nFilterCur = world;
    std::size_t loaded = 0, size = 0;
    check(FLoadWorldFile(sw.get(), fk, "", &loaded, &size), "Could not read world.");
    SCENE scene;
    std::vector<ALO*> objects;
    CBuildSceneFromSw(sw.get(), scene, &objects);
    ALO* actor = nullptr;
    for (const auto& item : sw->aploAll) {
        if (item->paloParent || item->igrp != group || item->oid != oid || int(item->Cid()) != cid) continue;
        auto* candidate = dynamic_cast<ALO*>(item.get());
        if (!candidate || candidate->axf.empty()) continue;
        actor = candidate;
        if (glm::length(glm::vec3(MatWorldOfAlo(actor)[3])) > 1.0f) break;
    }
    check(actor != nullptr, "Actor is absent in this group.");
    if (outfit) {
        SCENEGLOBSET pose;
        check(FBuildOutfitPose3(actor, outfit, pose), "Outfit is unavailable.");
        save(output, *actor, inspect(*actor, actor, pose));
    } else {
        const auto selected = body_entry(*actor, scene, objects);
        save(output, *actor, inspect(*actor, objects[selected], scene.aglobset[selected]));
    }
}
} // namespace

int RunEditorSkinReader(int argc, char** argv) {
    try {
        const auto args = cane::arguments(argc, argv);
        check(args.size() == 7 || args.size() == 8,
              "Usage: --editor-skin-read <data-dir> <world> <group> <oid> <cid> <output.sfb> [outfit]");
        read(cane::path(args[1]), decimal(args[2]), decimal(args[3]), decimal(args[4]),
             decimal(args[5]), cane::path(args[6]), args.size() == 8 ? decimal(args[7]) : 0);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Editor skin reader: %s\n", e.what());
        return 2;
    }
}
#endif
