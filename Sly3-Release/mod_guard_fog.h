#pragma once

#include "guard.h"
#include "scene.h"
#include "shd.h"
#include "mod_atmosphere.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace slyforge {
namespace guard_fog {

// The flashlight switch controls these two nested projected volumes (s1414,
// aicarm3.cpp). Other guard volumes include shadows and must not emit light.
constexpr int outerBeam = 8697, innerBeam = 8699;
struct Projection {
    size_t slot, index;
    glm::vec3 extent;  // +X reach and the Y/Z radii of the native light patch
};

struct BeamIndex {
    size_t scanned = 0;
    std::weak_ptr<GLOBSET> first;
    std::vector<Projection> projections;
    struct Lamp { size_t slot, index; };
    std::vector<Lamp> lamps;

    // CAddNewAlosToScene appends clones. Index only the new placements and
    // forget indices on world reload, even if the scene storage was reused.
    void update(const SCENE& scene, size_t count) {
        if (scanned && (count < scanned || first.lock() != scene.aglobset.front().pglobset)) {
            projections.clear();
            lamps.clear();
            scanned = 0;
        }
        if (!scanned && count) first = scene.aglobset.front().pglobset;
        for (; scanned < count; ++scanned) {
            const auto& set = scene.aglobset[scanned].pglobset;
            if (!set) continue;
            const auto& meshes = set->aglob;
            for (size_t i = 0; i < meshes.size(); ++i) {
                const auto& group = meshes[i];
                // Carmelita's lamp, or the Outback patrol weapon's plain
                // lens. The latter shares its group number with the lit
                // barrel and its shadow. A mount alone never enables light.
                if (group.n0 == 8620 || (group.n0 == 46619 && group.rp == 4 &&
                    std::any_of(group.asubglob.begin(), group.asubglob.end(), [](const auto& sub) {
                        return sub.pshd && sub.pshd->shdk == SHDK2_Plain;
                    })))
                    lamps.push_back({scanned, i});
                if (group.n0 != outerBeam && group.n0 != innerBeam) continue;
                const int ref = group.iglobTemplate;
                const auto& mesh = ref >= 0 && size_t(ref) < meshes.size() ? meshes[ref] : group;
                if (mesh.rp != 13 || mesh.avtx.empty() ||
                    std::none_of(mesh.asubglob.begin(), mesh.asubglob.end(), [](const auto& sub) {
                        return sub.pshd && sub.pshd->shdk == SHDK2_Volume;
                    })) continue;
                glm::vec3 lo = mesh.avtx.front().pos, hi = lo;
                for (const auto& v : mesh.avtx) {
                    lo = glm::min(lo, v.pos);
                    hi = glm::max(hi, v.pos);
                }
                projections.push_back({scanned, i, {hi.x, (hi.y-lo.y)*.5f, (hi.z-lo.z)*.5f}});
            }
        }
    }

    glm::vec3 origin(const SCENE& scene, const std::vector<ALO*>& objects,
                     const ALO* guard, const glm::vec3& projection) const {
        for (const auto& lamp : lamps) {
            if (objects[lamp.slot] != guard) continue;
            const auto& group = scene.aglobset[lamp.slot];
            const size_t i = lamp.index;
            if (group.fTransform && group.irtgt < 0 && group.pglobset && i < group.pglobset->aglob.size() &&
                i < group.amatGlob.size() && i < group.afVisible.size() && group.afVisible[i])
                return glm::vec3(group.amatGlob[i] * glm::vec4(group.pglobset->aglob[i].posCenter, 1.f));
        }
        // Some rigs only expose the origin of the projection itself.
        return projection;
    }
};

inline bool fitBeam(const glm::mat4& world, const Projection& beam,
                    const glm::vec3& origin, FogCone& cone) {
    // The projected patch is wider than long. Its animated local +X points
    // down the beam, while its long Y axis spans the ground across the beam.
    const glm::vec3 base(world[3]);
    const glm::vec3 end = base + glm::vec3(world[0])*beam.extent.x;
    const glm::vec3 axis = end - origin;
    const float length = glm::length(axis);
    // Circular cross-section with the same area as the scaled elliptical patch.
    const float radius2 = beam.extent.y * beam.extent.z *
                          glm::length(glm::cross(glm::vec3(world[1]), glm::vec3(world[2])));
    if (!(length > 0.f && radius2 > 0.f) || !std::isfinite(length + radius2)) return false;
    cone = {origin, length, axis / length, length / std::sqrt(length*length + radius2)};
    return true;
}
} // namespace guard_fog

inline int collectGuardFog(const SCENE& scene, const std::vector<ALO*>& objects,
                           const glm::vec3& eye, FogCone (&out)[4]) {
    const auto& active = ApguardActive();
    if (active.empty()) return 0;
    static guard_fog::BeamIndex index;
    index.update(scene, std::min(scene.aglobset.size(), objects.size()));
    static const bool trace = std::getenv("SLY3_FOG_TRACE") != nullptr;
    static unsigned samples = 0;
    float scores[4]{};
    int used = 0;
    size_t previous = scene.aglobset.size();
    for (const auto& beam : index.projections) {
        if (beam.slot == previous) continue;  // two visible layers, one flashlight
        const auto& group = scene.aglobset[beam.slot];
        const size_t i = beam.index;
        if (!group.pglobset || !group.fTransform || group.irtgt >= 0 || group.gAlpha <= 0.f ||
            i >= group.amatGlob.size() || i >= group.afVisible.size() || !group.afVisible[i]) continue;
        auto* owner = objects[beam.slot];
        if (!owner || !owner->fInWorld) continue;
        const GUARD* guard = nullptr;
        while (owner && !(guard = PguardFromLo(owner))) owner = owner->paloParent;
        if (!owner || !owner->fInWorld || std::find(active.begin(), active.end(), guard) == active.end()) continue;
        FogCone cone{};
        const auto& world = group.amatGlob[i];
        const auto origin = index.origin(scene, objects, owner, glm::vec3(world[3]));
        if (!guard_fog::fitBeam(world, beam, origin, cone)) continue;
        previous = beam.slot;
        if (trace && samples++ < 24)
            std::printf("studio: fog beam guard=%d oid=%d glob=%zu at=%.1f,%.1f,%.1f length=%.1f dir=%.3f,%.3f,%.3f cos=%.3f\n",
                        owner->oid, group.oid, i, cone.origin.x, cone.origin.y, cone.origin.z,
                        cone.range, cone.direction.x, cone.direction.y, cone.direction.z, cone.cosHalfAngle);
        const auto delta = cone.origin + cone.direction*(.5f*cone.range) - eye;
        const float score = glm::dot(delta, delta);
        int at = used;
        while (at && scores[at-1] > score) --at;
        if (at == 4) continue;
        for (int j = std::min(used, 3); j > at; --j) {
            scores[j] = scores[j-1];
            out[j] = out[j-1];
        }
        scores[at] = score;
        out[at] = cone;
        used = std::min(used+1, 4);
    }
    return used;
}
} // namespace slyforge
