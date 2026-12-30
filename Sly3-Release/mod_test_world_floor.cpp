#include "mod_test_world.h"
#include "mod_test_object.h"
#include "mod_test_water.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "level_floor.h"
#endif
#include "runtime/scene_api_box.h"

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
constexpr int kHalfSize = kModTestFloorHalfSize;
const SW* s_floorWorld = nullptr;
uint32_t s_floorSerial = 0;
constexpr int kTileSize = 800;
constexpr float kDepth = 80.0f;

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
#ifdef SLY_RUNTIME_BEHAVIOR
ALO* CreateDesignedLevel(SW* world)
{
    using namespace level_floor;
    OID oid = 0x7fff0000;
    auto newBody = [&] {
        while (PloFindSwObjectByOid(world, oid)) ++oid;
        auto* body = static_cast<ALO*>(PloNew(S3CID(0x30), world, nullptr, oid++, -1));
        if (body) InitAloPhys(body);
        return body;
    };
    ALO* first = nullptr;
    for (int y = 0; y < side; y += block)
        for (int x = 0; x < side; x += block) {
            ALO* body = nullptr;
            bool failed = false;
            spans(x, y, [&](glm::vec3 low, glm::vec3 high) {
                if (failed) return;
                if (!body) {
                    body = newBody();
                    if (!body) { failed = true; return; }
                    body->asoe.reserve(block * block);
                }
                slyforge::commands::sceneApi::buildBox(body->asoe.emplace_back(), low, high);
            });
            if (failed) return nullptr;
            if (!body) continue;
            // Publish only after every SOE has its final address.
            LoadAloPhysEntries(body);
            body->pglobset = model(body, x, y);
            SetLoVisible(world, body, true);
            if (FLoActive(body)) OnAloEnterWorldPhys(body);
            SetLoSt(world, body, 1);
            CheckLoRootNow(world, body);
            if (!first) first = body;
        }
    // A genuinely empty level is valid. The loader expects a non-null
    // handle, so return an inert owner without a mesh or physical entries.
    return first ? first : newBody();
}
#endif

} // namespace

bool FModTestFloor(const SW* world)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (level_design::active() || slyforge::requestedObjectMode == slyforge::behavior::ObjectWater) return false;
#endif
    return FModTestWorld(world) && world->serial == s_floorSerial && world == s_floorWorld;
}

ALO* CreateModTestWorldFloor(SW* world)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (level_design::active()) return CreateDesignedLevel(world);
#endif
    OID oid = 0x7fff0000;
    while (PloFindSwObjectByOid(world, oid)) ++oid;
    auto* floor = static_cast<ALO*>(PloNew(S3CID(0x30), world, nullptr, oid, -1));
    InitAloPhys(floor);
    SOE& entry = floor->asoe.emplace_back();
    slyforge::commands::sceneApi::buildBox(entry, {-kHalfSize, -kHalfSize, -kDepth}, {kHalfSize, kHalfSize, 0});
    LoadAloPhysEntries(floor);
    floor->pglobset = BuildFloorModel(floor);
    SetLoVisible(world, floor, true);
    if (FLoActive(floor)) OnAloEnterWorldPhys(floor);
    SetLoSt(world, floor, 1);
    CheckLoRootNow(world, floor);
    s_floorWorld = world;
    s_floorSerial = world->serial;
    return floor;
}
} // namespace sly3
