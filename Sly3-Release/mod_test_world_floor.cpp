#include "mod_test_world.h"
#include "mod_test_object.h"
#include "mod_test_water.h"

#include "activate.h"
#include "brx.h"
#include "bsp.h"
#include "game/sly3.h"
#include "glob.h"
#include "lo.h"
#include "shd.h"
#include "so.h"
#include "sw.h"

#include <algorithm>
#include <array>

namespace sly3
{
namespace
{
constexpr int kHalfSize = 24000;
constexpr int kTileSize = 800;
constexpr float kDepth = 80.0f;

void BuildFloorCollision(SOE& entry)
{
    constexpr float side = kHalfSize;
    GEOM& geom = entry.geomLocal;
    geom.apos = {{-side, -side, 0}, {side, -side, 0}, {side, side, 0}, {-side, side, 0},
                 {-side, -side, -kDepth}, {side, -side, -kDepth}, {side, side, -kDepth}, {-side, side, -kDepth}};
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
    entry.sRadius = glm::length(glm::vec3(side, side, kDepth));
    entry.geomWorld = geom;
}

std::shared_ptr<GLOBSET> BuildFloorModel(ALO* floor)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (slyforge::requestedObjectMode == slyforge::behavior::ObjectWater)
        return BuildTestSea(floor);
#endif
    static SHD shader = [] {
        SHD result;
        SHDPASS pass;
        pass.test = 0x50000;
        pass.fTextured = false;
        pass.fBlend = false;
        result.apass.push_back(pass);
        result.cregs = 1;
        return result;
    }();

    auto model = std::make_shared<GLOBSET>();
    model->palo = floor;
    GLOB& glob = model->aglob.emplace_back();
    glob.rp3 = 2;
    glob.rp = Rp2FromRp3(glob.rp3);
    glob.rtck = -1;
    glob.uFog = 1.0f;
    glob.sMRD = 1e10f;
    glob.fDraw = true;
    glob.sRadius = model->sRadius = glm::length(glm::vec2(kHalfSize));

    constexpr int tileSize = kTileSize;
    constexpr int rowSize = kHalfSize * 2 / tileSize;
    static_assert((kHalfSize * 2) % tileSize == 0);
    glob.avtx.reserve(rowSize * rowSize * 4);
    glob.aindex.reserve(rowSize * rowSize * 6);
    for (int row = 0; row < rowSize; ++row)
        for (int column = 0; column < rowSize; ++column)
        {
            const float x = float(column * tileSize - kHalfSize);
            const float y = float(row * tileSize - kHalfSize);
            const uint32_t color = (row + column) % 2 == 0 ? 0x80666059u : 0x80716b63u;
            const auto first = uint32_t(glob.avtx.size());
            const glm::vec3 corners[]{{x, y, 0}, {x + tileSize, y, 0},
                                      {x + tileSize, y + tileSize, 0}, {x, y + tileSize, 0}};
            for (const glm::vec3& corner : corners)
            {
                VTXGLOB& vertex = glob.avtx.emplace_back();
                vertex.pos = corner;
                vertex.normal = {0, 0, 1};
                vertex.rgbaA = vertex.rgbaB = vertex.rgbaSrc = color;
            }
            glob.aindex.insert(glob.aindex.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
        }
    SUBGLOB& surface = glob.asubglob.emplace_back();
    surface.pshd = &shader;
    surface.cvtx = uint32_t(glob.avtx.size());
    surface.indexCount = uint32_t(glob.aindex.size());
    return model;
}
} // namespace

ALO* CreateModTestWorldFloor(SW* world)
{
    OID oid = 0x7fff0000;
    while (PloFindSwObjectByOid(world, oid)) ++oid;
    auto* floor = static_cast<ALO*>(PloNew(S3CID(0x30), world, nullptr, oid, -1));
    InitAloPhys(floor);
    SOE& entry = floor->asoe.emplace_back();
    BuildFloorCollision(entry);
    LoadAloPhysEntries(floor);
    floor->pglobset = BuildFloorModel(floor);
    SetLoVisible(world, floor, true);
    if (FLoActive(floor)) OnAloEnterWorldPhys(floor);
    SetLoSt(world, floor, 1);
    CheckLoRootNow(world, floor);
    return floor;
}
} // namespace sly3
