#include "mod_test_world.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "level_design.h"
#endif

#include "activate.h"
#include "cm.h"
#include "cls.h"
#include "disc.h"
#include "game/ship3.h"
#include "game/sly3.h"
#include "game/scptgame3.h"
#include "player3.h"
#include "po.h"
#include "step.h"
#include "sw.h"
#include "transition.h"
#include "update.h"

#include <cmath>
#include <cstdio>

namespace sly3
{
namespace
{
const SW* s_world = nullptr;
uint32_t s_serial = 0;
int s_shipOid = 0;
int s_patrolOid = 0;
bool s_traffic = false;

bool StartSeaTrial(SW* world)
{
    // Both editions use this root in p_boat_hero. A proxy with a similar
    // name or a copy from the two-player duel must never take the helm.
    constexpr int hero = 44092;
    const int oid = s_shipOid ? s_shipOid : hero;
    LO* ship = nullptr;
    for (LO* candidate : AploOfOid(world, oid))
    {
        if (candidate->oid != oid || candidate->oidInstance != oid || !FShip3(candidate) || candidate->paloParent) continue;
        if (ship) return false;
        ship = candidate;
    }
    LO* player = PloSly3(world);
    if (!ship || !player) {
        std::fprintf(stderr, "mod sea: no playable ship %d or player in p_at_sea\n", oid);
        return false;
    }
    ResetScripts3();
    ClearDeferredSpliceEvents();
    if (ship->fRemoved) AddLo(world, ship);
    if (!ship->fInWorld) return false;
    SetShipOwner3(ship, player);
    EnablePo(world, ship, 1);
    if (PloPoCurrent(world) != ship || NShipMode3(ship) != 2) return false;
    if (!SetSeaTrialTraffic3(ship, s_traffic, s_patrolOid))
    {
        std::fprintf(stderr, "mod sea: cannot start native patrol for requested ship %d\n", s_patrolOid);
        return false;
    }
    s_world = world;
    s_serial = world->serial;
    std::printf("mod sea: p_at_sea ship=%d owner=%d mode=%d ai=%s\n",
                ship->oid, player->oid, NShipMode3(ship), s_traffic ? "on" : "off");
    return true;
}
}

void ConfigureModSeaTest(int shipOid, bool traffic, int patrolOid)
{
    s_shipOid = shipOid;
    s_traffic = traffic;
    s_patrolOid = patrolOid;
}

bool StartModTestWorld(SW* world)
{
    if (world && g_transition.iwrecCur == g_disc.IworldFromName("p_at_sea")) return StartSeaTrial(world);
    LO* player = PloSly3(world);
    if (!player) return false;
    STEP* step = PstepFromLo(player);
    if (!step) return false;

    ResetScripts3();
    ClearDeferredSpliceEvents();
    LO* root = PloRoot(player);
    std::vector<LO*> remove;
    // Pause and gadget pages are world objects too. Keep the installation's
    // own UI in its original state while removing level geometry and actors.
    for (const auto& entry : world->aploAll)
        if (entry.get() != root && !entry->paloParent && entry->fInWorld
            && !FCidDerivedFrom(entry->Cid(), S3CID(0x7E)))
            remove.push_back(entry.get());
    for (LO* object : remove) RemoveLo(world, object);

    if (!CreateModTestWorldFloor(world)) return false;
    if (player->fRemoved) AddLo(world, player);
    SetStepRotation(step, glm::mat3(1.0f));
    glm::vec3 spawn(0, 0, 100);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (level_design::active()) spawn = level_design::spawn();
#endif
    SetStepPos(step, spawn);
    EnablePo(world, player, 1);
    g_cm.fCut = 2;
    g_cm.radCutPan = -1.5707963f;
    g_cm.radCutTilt = 0.1974f + std::atan(-0.25f * g_cm.yScreenRange);
    s_world = world;
    s_serial = world->serial;
    std::printf("mod test world: Sly %d and native test floor ready\n", player->oid);
    return true;
}

bool FModTestWorld(const SW* world)
{
    return world && world == s_world && world->serial == s_serial;
}
}
