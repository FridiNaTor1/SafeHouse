#pragma once

// A small allowlist from the player's own regional worlds. Do not execute a
// donor job, take an existing mission actor or persist a temporary pad owner.
#include "debug_ride.h"
#include "activate.h"
#include "actor.h"
#include "breakable.h"
#include "brx.h"
#include "bsp.h"
#include "cm.h"
#include "game/sly3.h"
#include "pccharacter.h"
#include "pcloader.h"
#include "pcrc.h"
#include "po.h"
#include "regionids.h"
#include "so.h"
#include "step.h"
#include "worldaccess.h"

#include <array>
#include <cmath>
#include <vector>

namespace sly3::debugprops
{
struct Entry {
    int id;
    const char* name;
    LO* preview;
    bool active;
    int world, oid, previewOid;
};

namespace detail {
enum { Boat, Plane, Car, Helicopter, FirstProp };
struct Model {
    const char* name;
    int world, oid, cid;
    float clearance;
    int body = 0;
};
inline constexpr Model models[] = {
    {"Boat",          15,  93589, 0x53, 180},
    {"Biplane",       15,  95691, 0x52, 350, 95867},
    {"RC car",        23,  38546, 0x55, 110},
    {"RC helicopter", kDebugChopperWorld, kDebugChopperUsa, CID_SO, 80, kDebugChopperBody},
    {"Wooden crate",  15,  18103, 0x6f, 60},
    {"Tool chest",    15, 100715, 0x6f, 80},
    {"Mug",           15, 104724, 0x6f, 30},
    {"Street lamp",   15, 106629, CID_ALO, 70},
    {"Rock",          23,  26376, 0x6f, 40},
    {"Vase",          23,  73984, 0x6f, 40},
    {"Lantern",       23,  84109, CID_ALO, 70},
    {"Banner",        23,  77637, CID_ALO, 70},
    {"Cart",          23,  69350, CID_ALO, 140},
    {"Fishing boat",  23,  87858, CID_ALO, 220}
};
inline constexpr int total = int(sizeof(models) / sizeof(models[0]));
struct State {
    uint32_t serial = 0;
    int waiting = -1;
    ALO* justPlaced = nullptr;
    LO* requester = nullptr;
    bool startingRc = false;
    // The SW owns all copies. Reuse inactive slots instead of growing its
    // object list on every click or removing something the player is holding.
    std::array<std::array<ALO*, 3>, total> copies{};
};
inline State state;

inline bool sync(SW* world)
{
    if (!world || world != g_psw) return false;
    if (state.serial != world->serial) {
        state = {};
        state.serial = world->serial;
        ride = {};
    }
    return true;
}

// The current player may be handed over: on foot, in the world, no scene or film.
inline bool available()
{
    return FCanDebugHandoff3() && !sceneRunning();
}

inline bool valid(int id) { return id >= 0 && id < total; }
inline bool active(int id)
{
    if (id == Helicopter) return FPcRcActive() && !FPcRcPending();
    for (auto* p : state.copies[id]) if (p && p->fInWorld) return true;
    return false;
}

inline LO* modelIn(SW* source, int oid, int cid)
{
    if (source)
        for (auto* p : AploOfOid(source, oid))
            if (p && p->oid == oid && p->Cid() == cid && !p->ploCloneOf) return p;
    return nullptr;
}

inline void detach(LO* part)
{
    part->pframe.reset();
    part->psidebag.reset();
    part->iframe = -1;
    if (!part->paloParent || part->oid == OidFromUsa(95867) || part->oid == OidFromUsa(35547))
        part->fRemoveAtStart = false;
}

inline ALO* take(SW* world, int id)
{
    const auto& m = models[id];
    auto& pool = state.copies[id];
    for (int i = 0; i < (id < FirstProp ? 1 : int(pool.size())); ++i) {
        auto*& p = pool[i];
        if (!p) {
            LO* source = modelIn(PswKeptWorld(m.world), OidFromUsa(m.oid), m.cid);
            // (the biplane belongs to a group object of its level: copied on its own)
            if (!source) return nullptr;
            p = dynamic_cast<ALO*>(PloPcCloneIntoWorld(world, source, false, nullptr, detach));
            if (!p) return nullptr;
            if (id == Plane) {
                // Three competing liveries live under the multi-plane root.
                // Keep one airframe and its propeller when no mission script runs.
                for (auto* child : p->aploOwned) if (child) {
                    if (child->oid == OidFromUsa(95753) || child->oid == OidFromUsa(95823))
                        RemoveLo(world, child);
                    else if (child->oid == OidFromUsa(m.body) || child->oid == OidFromUsa(35547)) {
                        if (child->fRemoved) AddLo(world, child);
                        SetLoVisible(world, child, true);
                    }
                }
            }
            RequestPcSceneRebuild();
        }
        if (!p->fInWorld && !p->paloParent) return p;
    }
    return nullptr;
}

// Use the active world's collision, never the objects in the preview library.
// A shore is fine for the player, but the rowboat needs open water underneath.
inline bool placement(int id, ALO* player, glm::vec3& position, glm::mat3& rotation)
{
    const auto origin = PosAloCenter(player);
    auto* step = PstepFromLo(player);
    const auto axis = MatWorldOfAlo(player)[0];
    const auto yaw = step ? RadStepHeading(step) : std::atan2(axis.y, axis.x);
    const glm::vec3 up(0,0,1), f(std::cos(yaw),std::sin(yaw),0);
    rotation = glm::mat3(f, glm::cross(up,f), up);
    const float radius = models[id].clearance;
    std::vector<SOE*> solid, water;
    for (const auto* box : g_physw.apoxa) {
        if (!box || !box->pso || !box->pso->fInWorld || (box->grf & 4)) continue;
        if (!(box->grf & 1) && (origin.x < box->posMin.x - 1800 || origin.x > box->posMax.x + 1800 ||
            origin.y < box->posMin.y - 1800 || origin.y > box->posMax.y + 1800)) continue;
        for (auto* piece : box->apsoe) {
            ALO* a = piece ? piece->palo : nullptr;
            if (!a || !a->fInWorld || piece->f50 || PactorFromLo(a)) continue;
            if (FCidDerivedFrom(a->Cid(), S3CID(0x59))) water.push_back(piece);
            else if (!piece->f48 && !FCidDerivedFrom(a->Cid(), S3CID(0x4f))) solid.push_back(piece);
        }
    }
    LSG hit{};
    auto blocked = [&](glm::vec3 a, glm::vec3 b) {
        return !solid.empty() && PsoeHitTestLineObjects(0, a, b, solid, &hit);
    };
    if (id == Plane) {
        // Start above the takeoff point with room for the first turn.
        for (float height : {800.f, 1400.f, 400.f}) {
            position = origin + height * up;
            if (!blocked(origin + 60.f*up, position + 120.f*up) &&
                !blocked(position - radius * rotation[1], position + radius * rotation[1]) &&
                !blocked(position, position + 1600.f*f)) return true;
        }
        return false;
    }
    const auto eye = origin + 100.f*up;
    for (float range : {radius + 120.f, radius * 2 + 180.f, radius * 3 + 240.f}) {
        for (const auto direction : {f, rotation[1], -rotation[1], -f}) {
            const auto center = origin + range * direction;
            const auto a = center + 140.f*up, b = center - (id == Boat ? 1300.f : 320.f)*up;
            const bool floor = blocked(a,b);
            LSG surface{};
            const bool wet = !water.empty() && PsoeHitTestLineObjects(0,a,b,water,&surface) &&
                             (!floor || surface.pos0.z > hit.pos0.z + 5.f);
            if (id == Boat ? !wet : wet || !floor || hit.plane0.z < .65f) continue;
            const auto point = id == Boat ? surface.pos0 : hit.pos0;
            if (!std::isfinite(point.z)) continue;
            const auto probe = point + 60.f * up;
            if (blocked(eye, probe) || blocked(probe - radius * f, probe + radius * f) ||
                blocked(probe - radius * rotation[1], probe + radius * rotation[1])) continue;
            bool occupied = false;
            for (int i = FirstProp; i < total; ++i)
                for (auto* copy : state.copies[i])
                    if (copy && copy->fInWorld && glm::length(PosAloCenter(copy)-point) < radius + models[i].clearance)
                        occupied = true;
            if (occupied) continue;
            position = point + (id == Car ? 85.f : id == Boat ? 14.f : 1.f)*up;
            return true;
        }
    }
    return false;
}
} // namespace detail

inline void requestPreview(SW* world, int id)
{
    if (!detail::sync(world) || !detail::valid(id)) return;
    const int source = detail::models[id].world;
    if (PckwsKeptWorld(source) == PCKWS_None) RequestPcCastWorld(source);
}

inline std::vector<Entry> list(SW* world, bool vehicles)
{
    using namespace detail;
    std::vector<Entry> rows;
    if (!sync(world)) return rows;
    for (int i = vehicles ? 0 : FirstProp; i < (vehicles ? FirstProp : total); ++i) {
        const auto& m = models[i];
        const int oid = OidFromUsa(m.oid);
        const int previewOid = m.body ? OidFromUsa(m.body) : oid;
        const int cid = m.body ? CID_ALO : m.cid;
        LO* preview = modelIn(PswKeptWorld(m.world), previewOid, cid);
        if (!preview) preview = modelIn(world, previewOid, cid);
        if (!preview && active(i)) preview = state.copies[i][0];
        rows.push_back({i, m.name, preview, active(i), m.world, oid, previewOid});
    }
    return rows;
}

inline bool pending(SW* world)
{
    return detail::sync(world) && (detail::state.waiting >= 0 || FPcRcPending());
}

inline bool driving(SW* world)
{
    return detail::sync(world) && (ride.vehicle || FPcRcActive());
}

inline int count(SW* world)
{
    using namespace detail;
    if (!sync(world)) return 0;
    int n = 0;
    for (int i = FirstProp; i < total; ++i)
        for (auto* p : state.copies[i]) if (p && p->fInWorld) ++n;
    return n;
}

inline bool leave(SW* world)
{
    using namespace detail;
    if (!sync(world)) return false;
    state.waiting = -1;
    state.requester = nullptr;
    state.startingRc = false;
    if (FPcRcActive()) RequestPcRc(world, false);
    if (!ride.vehicle) return !FPcRcActive();
    LO* vehicle = ride.vehicle;
    if (PloPoCurrent(world) == vehicle) {
        if (!ride.pilot || !ride.pilot->fInWorld || !FDebugHandoff3(world, ride.pilot)) return false;
        CutCm(&g_cm);
    }
    if (vehicle == state.copies[Plane][0]) endFlight(vehicle);
    if (vehicle == state.copies[Boat][0]) endRowing(vehicle);
    if (!vehicle->fRemoved) RemoveLo(world, vehicle);
    ride = {};
    return true;
}

// Only debug-created copies can be moved. Mission objects, riders and
// picked-up props remain under the control of their owning scripts.
inline bool editable(SW* world, ALO* p)
{
    if (!detail::sync(world) || !p) return false;
    for (int i = detail::FirstProp; i < detail::total; ++i)
        for (auto* copy : detail::state.copies[i])
            if (copy == p) return p->fInWorld && !p->fRemoved && !p->paloParent && PxfPos(p) && PxfRot(p) && PxfObj(p);
    return false;
}

inline const char* clear(SW* world)
{
    using namespace detail;
    if (!sync(world)) return "Not available";
    state.justPlaced = nullptr;
    if (state.waiting >= FirstProp) {
        state.waiting = -1;
        state.requester = nullptr;
    }
    for (int i = FirstProp; i < total; ++i)
        for (auto* p : state.copies[i])
            if (p && !p->fRemoved && !p->paloParent) RemoveLo(world, p);
    return "Removed";
}

inline const char* spawn(SW* world, int id)
{
    using namespace detail;
    if (!sync(world) || !valid(id)) return "Not available";
    if (id < FirstProp && active(id)) return leave(world) ? "Removed" : "Not available";
    if (driving(world)) return "Return to your character first";
    if (pending(world)) return "Loading";
    auto* pilot = dynamic_cast<ALO*>(PloPoCurrent(world));
    if (!pilot || !pilot->fInWorld || !available() ||
        !FIsLoDerivedFrom(pilot, CID_PLAYER) || NPoEnabled(pilot) != 1) return "Not available";
    if (id >= FirstProp && count(world) >= 12) return "No room";
    const auto& m = models[id];
    requestPreview(world, id);
    const auto source = PckwsKeptWorld(m.world);
    if (source == PCKWS_Failed) return "Not available";
    if (source != PCKWS_Ready || id == Helicopter) {
        state.waiting = id;
        state.requester = pilot;
        if (source == PCKWS_Ready) {
            state.startingRc = true;
            RequestPcRc(world, true);
        }
        return "Loading";
    }
    glm::vec3 pos;
    glm::mat3 rot;
    if (!placement(id, pilot, pos, rot)) return id == Boat ? "Nearby water required" : "No room";
    if (!modelIn(PswKeptWorld(m.world), OidFromUsa(m.oid), m.cid)) return "Not available";
    ALO* copy = take(world, id);
    if (!copy) return id < FirstProp ? "Not available" : "No room";
    if (id < FirstProp && NPoEnabled(copy) < 0 && CpoRegistered() >= 16) return "No room";
    if (m.cid == 0x6f) ResetBreakable(copy);
    SetAloRotation(copy, rot);
    SetAloPos(copy, pos);
    SetAloVelocityTo(copy, glm::vec3(0));
    SetAloAngVelocityTo(copy, glm::vec3(0));
    AddLo(world, copy);
    SetLoVisible(world, copy, true);
    CheckLoRootNow(world, PloRoot(copy));
    if (!copy->fInWorld) {
        RemoveLo(world, copy);
        return "Not available";
    }
    if (id >= FirstProp) {
        state.justPlaced = copy;
        return "Spawned";
    }
    ride = {world->serial, copy, pilot};
    if (id == Plane) beginFlight(copy);
    else if (id == Boat) beginRowing(copy);
    else beginDriving(copy);
    if (!FDebugHandoff3(world,copy)) {
        leave(world);
        return "Not available";
    }
    WakeAlo(copy);
    CutCm(&g_cm);
    return "Spawned";
}

inline const char* step(SW* world, bool enabled)
{
    using namespace detail;
    if (!sync(world)) return nullptr;
    if (!enabled) {
        if (pending(world) || driving(world)) leave(world);
        if (count(world)) clear(world);
        return nullptr;
    }
    if (ride.vehicle && (PloPoCurrent(world) != ride.vehicle || !ride.vehicle->fInWorld ||
        (NSoHealthMax3(ride.vehicle) > 0 && NSoHealth3(ride.vehicle) <= 0)))
        return leave(world) ? "Removed" : nullptr;
    if (state.waiting < 0) return nullptr;
    if (state.startingRc) {
        if (FPcRcPending() && PloPoCurrent(world) == state.requester && available()) return nullptr;
        state.waiting = -1;
        state.requester = nullptr;
        state.startingRc = false;
        if (FPcRcPending()) RequestPcRc(world, false);
        return FPcRcActive() ? "Spawned" : "Not available";
    }
    const int id = state.waiting;
    const bool ready = PloPoCurrent(world) == state.requester && available();
    if (ready && PckwsKeptWorld(models[id].world) == PCKWS_Loading) return nullptr;
    state.waiting = -1;
    state.requester = nullptr;
    return ready ? spawn(world, id) : "Not available";
}
} // namespace sly3::debugprops
