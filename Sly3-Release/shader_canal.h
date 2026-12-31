#pragma once

#include "regionids.h"
#include "scene.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>

namespace slyforge::packs {

// The water actors are physics sensors. The visible v_canal channel is drawn
// by several animated two-palette meshes belonging to ordinary scenery.
// Query the loaded materials, so a replacement PNG cannot change the probe.
inline float canalEyeHeight(const SCENE& scene, const glm::vec3& eye, bool lagoon=false) {
    // Both records use the disc's object numbering (PAL 150979/150980).
    const int channelTex = sly3::OidFromUsa(lagoon ? 96715 : 150971);
    const int channelBmp = sly3::OidFromUsa(lagoon ? 96716 : 150972);
    const int detailBmp = lagoon ? sly3::OidFromUsa(96717) : -1;
    const int surfaceGroup = lagoon ? sly3::OidFromUsa(153482) : -1;
    float best = 0.f, height = 0.f;
    for (const auto& entry : scene.aglobset) {
        if (lagoon && entry.oid != 1) continue;
        if (!entry.fTransform || !entry.pglobset || entry.irtgt >= 0 ||
            entry.fForeground || !(entry.gAlpha > 0.f)) continue;
        const auto& groups = entry.pglobset->aglob;
        for (size_t i = 0; i < std::min(groups.size(), entry.amatGlob.size()); ++i) {
            const GLOB& group = groups[i];
            if (i < entry.afVisible.size() ? !entry.afVisible[i] : group.fHidden) continue;
            if ((group.rp & 31) <= 1 || !group.abone.empty()) continue;
            const size_t j = !group.pgl && group.iglobTemplate >= 0 ? size_t(group.iglobTemplate) : i;
            if (j >= groups.size()) continue;
            const GLOB& mesh = groups[j];
            if (!mesh.pgl || !mesh.abone.empty()) continue;
            // v_ext also uses this material on raised pools. Select the actual
            // lagoon template under the bridge, independent of instance order.
            if (lagoon && ((group.rp & 31) != 10 || mesh.n0 != surfaceGroup)) continue;
            for (const auto& sub : mesh.asubglob) {
                if (!sub.pshd || sub.pshd->atex.empty()) continue;
                if (lagoon) {
                    const auto& layers = sub.pshd->atex;
                    const bool identified = std::any_of(layers.begin(), layers.end(), [&](const auto& layer) {
                        if (layer.oid != channelTex) return false;
                        for (const auto* bmp : layer.apbmp) {
                            if (!bmp) continue;
                            if ((bmp->id == channelBmp && bmp->dx == 128 && bmp->dy == 128) ||
                                (bmp->id == detailBmp && bmp->dx == 64 && bmp->dy == 64)) return true;
                        }
                        return false;
                    });
                    if (!identified) continue;
                } else {
                    if (!sub.psaa) continue;
                    const auto& tex = sub.pshd->atex.front();
                    if (tex.oid != channelTex || tex.apbmp.size() != 1) continue;
                    const auto* bmp = tex.apbmp.front();
                    if (!bmp || bmp->id != channelBmp || bmp->dx != 128 || bmp->dy != 128) continue;
                }
                const size_t first = sub.firstIndex;
                if (first > mesh.aindex.size() || sub.indexCount > mesh.aindex.size()-first) continue;
                const auto& mat = entry.amatGlob[i];
                auto world = [&](size_t id) {
                    return glm::vec3(mat * glm::vec4(mesh.avtx[id].pos, 1.f));
                };
                for (size_t k = first; k+2 < first+sub.indexCount; k += 3) {
                    const auto ia = mesh.aindex[k], ib = mesh.aindex[k+1], ic = mesh.aindex[k+2];
                    if (std::max({ia,ib,ic}) >= mesh.avtx.size()) continue;
                    const auto a = world(ia), b = world(ib), c = world(ic);
                    if (std::max({a.z,b.z,c.z}) - std::min({a.z,b.z,c.z}) > .5f) continue;
                    const auto cross = glm::cross(b-a,c-a);
                    const float area = std::abs(cross.z);
                    if (!(area > 1.f && area > .999f * glm::length(cross))) continue;
                    const auto delta = eye-(a+b+c)/3.f;
                    if (!(delta.z > .5f && std::isfinite(delta.z))) continue;
                    // Prefer a broad channel close to the camera. No geometry
                    // or level pointers are retained across draws or retries.
                    const float weight = area / (10000.f + glm::dot(delta,delta));
                    if (weight > best) { best = weight; height = delta.z; }
                }
            }
        }
    }
    static const bool trace = std::getenv("SLY3_WATER_TRACE") != nullptr;
    if (trace && !lagoon) {
        static thread_local int previous = -1;
        const int matched = height > 0.f ? channelTex : 0;
        if (matched != previous)
            std::fprintf(stderr,"canal: pair=%d/%d matched=%d eye=%.3f\n",
                         channelTex,channelBmp,matched != 0,double(height));
        previous = matched;
    }
    return height;
}

} // namespace slyforge::packs
