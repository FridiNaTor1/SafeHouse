#pragma once
#include "../bsp.h"
#include "../lo.h"
#include <algorithm>
#include <array>

namespace slyforge::commands::sceneApi {
// The same convex BSP, opposite surface links and narrow-phase capacities
// as the Test World floor. The destination must be a fresh, detached SOE.
inline void buildBox(SOE& entry, glm::vec3 low, glm::vec3 high)
{
    GEOM& geom = entry.geomLocal;
    geom.apos = {{low.x, low.y, high.z}, {high.x, low.y, high.z},
                 {high.x, high.y, high.z}, {low.x, high.y, high.z},
                 {low.x, low.y, low.z}, {high.x, low.y, low.z},
                 {high.x, high.y, low.z}, {low.x, high.y, low.z}};

    constexpr std::array<std::array<uint16_t, 4>, 6> faces{{
        {0, 1, 2, 3}, {7, 6, 5, 4}, {4, 5, 1, 0}, {5, 6, 2, 1}, {6, 7, 3, 2}, {7, 4, 0, 3}
    }};

    geom.asurf.resize(faces.size());
    geom.aedge.reserve(faces.size() * faces.front().size());
    for (int face = 0; face < int(faces.size()); ++face)
    {
        const auto& corners = faces[face];
        const glm::vec3& origin = geom.apos[corners[0]];
        SURF& surf = geom.asurf[face];
        surf.normal = glm::normalize(glm::cross(geom.apos[corners[1]] - origin, geom.apos[corners[2]] - origin));
        surf.gDot = glm::dot(surf.normal, origin);
        surf.ipos0 = corners[0];
        surf.iedgeFirst = int(geom.aedge.size());
        for (int i = 0; i < int(corners.size()); ++i)
        {
            EDGE edge;
            edge.ipos0 = corners[i];
            edge.ipos1 = corners[(i + 1) % corners.size()];
            edge.isurf = uint16_t(face);
            if (i + 1 < int(corners.size())) edge.iedgeNextInSurf = int(geom.aedge.size()) + 1;
            geom.aedge.push_back(edge);
        }
        // A convex box is the intersection of its planes' inside half spaces.
        const int next = face + 1 < int(faces.size()) ? face + 1 : IBSP_NONE;
        entry.bsp.abspn.push_back({face, next, IBSP_NONE});
    }
    for (int i = 0; i < int(geom.aedge.size()); ++i)
    {
        EDGE& edge = geom.aedge[i];
        const auto neighbor = std::find_if(geom.aedge.begin(), geom.aedge.end(), [&](const EDGE& candidate) {
            return candidate.ipos0 == edge.ipos1 && candidate.ipos1 == edge.ipos0;
        });
        edge.isurfOther = neighbor->isurf;
        SURF& other = geom.asurf[neighbor->isurf];
        edge.iedgeNextOfOther = other.iedgeOfOthers;
        other.iedgeOfOthers = i;
    }
    entry.bsp.c = uint32_t(entry.bsp.abspn.size());
    entry.bsp.x4 = entry.bsp.c; // The narrow phase uses this capacity for nodes retained when it prunes the BSP.
    entry.bsp.x8 = entry.bsp.c; // The camera uses this node limit for its separate collision queries.
    entry.sRadius = glm::length(glm::max(glm::abs(low), glm::abs(high)));
    entry.geomWorld = geom;
}
} // namespace slyforge::commands::sceneApi
