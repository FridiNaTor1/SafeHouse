// Included after debug_cast.inc. Use the native rider and reaction 19 on a
// private patrol copy. In particular, never search the mission for a host.
#include "debug_encounters.h"
#include "debug_props.h"
#include "aipursuit.h"
#include "animfind.h"
#include <string_view>

namespace debug_guardplay
{
bool eligible(const debug_encounters::Guard& row)
{
    // Both editions have a rider link and guard actions in these groups.
    // Other members of the same class include civilians and scripted actors.
    static constexpr std::string_view groups[] = {
        "FK$Xdoberman_guard", "FK$Xecto_swarmer", "FK$Xendo_swarmer",
        "FK$Xnpc_kangaroo", "FK$Xnpc_dingo", "FK$Xnpc_bunny_swarmer",
        "FK$Xnpc_pig_swarmer", "FK$Xnpc_ram_guard", "FK$Xnpc_tiger_guard",
        "FK$Xnpc_monkey_swarmer", "FK$Xsquat_swarmer", "FK$Xnpc_hound_guard",
        "FK$Xnpc_elephant_guard", "FK$Xnpc_gator_crab"
    };
    return row.cid == sly3::CID_GUARD && !row.boss && row.group &&
           std::find(std::begin(groups),std::end(groups),row.group) != std::end(groups);
}

namespace detail
{
constexpr int guruIndex = 3;
static_assert(debugcast::detail::roles[guruIndex].cid == sly3::CID_GURU);
struct Ride
{
    SW* world = nullptr;
    uint32_t serial = 0;
    int key = -1;
    LO* previous = nullptr;
    LO* guru = nullptr;
    LO* body = nullptr;
    uint64_t generation = 0;
    int oldMode = 0;
    int oldAttack = -1;
};

Ride& session(SW* world)
{
    static Ride ride;
    if (ride.world != world || !world || world->serial != ride.serial) ride = {};
    return ride;
}

// Standard patrols usually have no dedicated Square action. Use one of
// their own resolved attacks, preferring a close strike over a ranged shot.
LO* attack(GUARD* guard)
{
    LO* body = guard->palo;
    auto action = [&](LO* p) -> ACTIONOBJ* {
        if (!p || p->Cid() != 0x8E || PloRoot(p) != body ||
            PloFindSwNearest(body,p->oid) != p) return nullptr;
        auto* a = PactionOf(p,guard);
        if (a && a->kinde.k < 0 && a->kinde.oid > 0) ResolveKinde(&a->kinde,guard);
        return a && a->kinde.k >= 0 ? a : nullptr;
    };
    const int oid = GuardField3(guard,0x11D0,-1);
    if (oid > 0)
        if (auto* a = action(PloFindSwNearest(body,oid))) return a->plo;
    ACTIONOBJ* best = nullptr;
    auto consider = [&](LO* p) {
        if (auto* a = action(p); a && a->fA8 &&
            (!best || a->r50.y < best->r50.y)) best = a;
    };
    for (auto* p : guard->aploEDC) consider(p);
    // The mission can normally populate the action list after spawn. That
    // script never runs on our copy, but its own action objects are present.
    if (!best) for (auto* p : body->aploOwned) consider(p);
    return best ? best->plo : nullptr;
}

std::string finish(Ride& r)
{
    SW* world = r.world;
    if (!r.body || r.generation != r.body->nAdd) { r = {}; return {}; }
    // Triangle, a hit and the character menu can all have dismounted us
    // already. Do not detach a different rider or reclaim a scripted pad.
    LO* current = PloPoCurrent(world);
    auto* guru = sly3::PguruFromLo(r.guru);
    if (guru && guru->ploRide == r.body)
    {
        if (current == r.body || current == r.guru) sly3::GuruJumpOff3(r.guru);
        else
        {
            // A script has taken the controller. Release() would enable the
            // Guru again and steal it back. Detach just our own pair before
            // the normal state transition unparents the rider.
            if (auto* guard = PguardFromLo(r.body))
                if (auto* job = dynamic_cast<JOBRIDE3*>(PjobFind(guard,CID_JOBRIDE3));
                    job && job->ploRider == r.guru)
                {
                    job->ploRider = nullptr;
                    if (NPoEnabled(r.body) == 1) EnablePo(world,r.body,0);
                    r.body->SetField3(0,0x130,0xFFFFFFFFu);
                    if (guard->watchA.cOff3 > 0 && --guard->watchA.cOff3 == 0) guard->watchA.fOn = 1;
                }
            sly3::SetGuruState3(guru,0);
        }
        current = PloPoCurrent(world);
        if (guru->ploRide == r.body) return "Character unavailable";
    }
    if (current == r.body) return "Character unavailable";
    r.body->SetField(0,0x11CC,r.oldMode);
    r.body->SetField(0,0x11D0,r.oldAttack);
    if (debug_encounters::spawnedGuard(r.body))
    {
        RemoveLo(world,r.body);
        ParkDebugGuardPad3(r.body);
    }
    const Ride old = r;
    r = {};
    if (current != old.guru || old.guru == old.previous) return {};
    auto& cast = debugcast::detail::session(world);
    if (!debugcast::detail::canSwitch(world,current)) return "Resume single-player gameplay";
    return debugcast::detail::change(cast,current,old.previous);
}

std::string mount(Ride& r)
{
    auto* world = r.world;
    auto& cast = debugcast::detail::session(world);
    auto cancel = [&r](const char* reason) -> std::string { r = {}; return reason; };
    if (PloPoCurrent(world) != r.previous || !debugcast::detail::canSwitch(world,r.previous) ||
        cast.pending >= 0 || sly3::debugprops::pending(world) || sly3::debugprops::driving(world))
        return cancel("Resume single-player gameplay");
    // Load both sources before moving a single player. Cancel and failed
    // reads therefore need no compensating character or camera change.
    const auto rows = debug_encounters::guards(world);
    const auto it = std::find_if(rows.begin(),rows.end(),[&](const auto& g) { return g.key == r.key; });
    if (it == rows.end() || !eligible(*it)) return cancel("Not available");
    if (!it->preview)
    {
        const auto state = PckwsKeptWorld(it->world);
        if (state == PCKWS_Ready || state == PCKWS_Failed) return cancel("Not available");
        debug_encounters::preview(world,r.key);
        return {};
    }
    auto* local = debugcast::detail::local(cast,guruIndex,r.previous);
    if (!local)
    {
        const auto& role = debugcast::detail::roles[guruIndex];
        const int record = debugcast::detail::recordFor(role);
        if (!debugcast::detail::donor(record,role))
        {
            const auto state = PckwsKeptWorld(record);
            if (state == PCKWS_Ready || state == PCKWS_Failed) return cancel("Character unavailable");
            debugcast::requestPreview(world,guruIndex);
            return {};
        }
    }
    LO* body = nullptr;
    if (!debug_encounters::spawn(world,r.key,&body)) return cancel("Not available");
    auto reject = [&](const char* reason) {
        if (debug_encounters::spawnedGuard(body)) RemoveLo(world,body);
        return cancel(reason);
    };
    auto* guard = PguardFromLo(body);
    auto* link = PloRideLink3(guard);
    if (!debug_encounters::spawnedGuard(body) || !link || PloRoot(link) != body ||
        link->Cid() != 0x7A || sly3::PloLinkRider3(link)) return reject("Not available");
    auto* reaction = dynamic_cast<JOBREACT*>(PjobFind(guard,0x9C));
    auto* strike = attack(guard);
    if (!reaction || !strike) return reject("Not available");
    if (CpoRegistered() + int(!PpadctlOfSo3(body)) + int(!PpadctlOfSo3(local)) > 16)
        return reject("Controller slots full");
    if (local != r.previous) debugcast::select(world,guruIndex);
    LO* rider = PloPoCurrent(world);
    if (!rider || rider->Cid() != sly3::CID_GURU) return reject("Character unavailable");
    r.guru = rider;
    r.body = body;
    r.generation = body->nAdd;
    r.oldMode = GuardField3(guard,0x11CC);
    r.oldAttack = GuardField3(guard,0x11D0,-1);
    // Mode 2 stands at neutral and uses the native run when the stick moves.
    body->SetField(0,0x11CC,2);
    body->SetField(0,0x11D0,strike->oid);
    // A direct host is supported by PloRideGuard3. Passing the body avoids
    // the global link lookup when several clones share the same link OID.
    sly3::ArriveRideLink3(PactorFromLo(rider),body);
    if (PloGuardRider3(guard) == rider)
    {
        AIMSG ride{};
        ride.k = 19;
        reaction->React(ride);
        if (PloPoCurrent(world) == body && NPoEnabled(body) == 1) return it->name;
    }
    finish(r);
    return "Character unavailable";
}
} // namespace detail

bool active(SW* world) { return detail::session(world).key >= 0; }

std::string status(SW* world, int key)
{
    const auto& r = detail::session(world);
    if (r.key != key) return {};
    return r.body ? "Current" : "Loading";
}

std::string select(SW* world, int key)
{
    if (!world || world != g_psw || key < -1) return "Not available";
    auto& r = detail::session(world);
    if (key == -1)
    {
        if (r.body && !debugcast::detail::canHandOff(world,PloPoCurrent(world)))
            return "Resume single-player gameplay";
        return detail::finish(r);
    }
    if (r.key >= 0) return "Return to your character first";
    r = {world,world->serial,key,PloPoCurrent(world)};
    auto msg = detail::mount(r);
    return msg.empty() ? "Loading" : msg;
}

std::string step(SW* world, bool enabled)
{
    auto& r = detail::session(world);
    if (r.key < 0 || world != g_psw) return {};
    if (!r.body) return enabled ? detail::mount(r) : detail::finish(r);
    if (!FCanDebugHandoff3() || g_transition.wipes != WIPES_Idle) return {};
    if (enabled && PloPoCurrent(world) == r.body && debug_encounters::spawnedGuard(r.body) &&
        r.body->nAdd == r.generation && PloGuardRider3(PguardFromLo(r.body)) == r.guru) return {};
    return detail::finish(r);
}
} // namespace debug_guardplay
