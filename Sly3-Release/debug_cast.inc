// Included from debugmenu.cpp. The menu owns rendering and input. This module
// owns only the temporary single-player handoff and its world-local actors.
#include "debug_cast.h"
#include "debug_ride.h"
#include "aicarm3.h"
#include "airide3.h"
#include "alo.h"
#include "game/cond3.h"
#include "game/guru3.h"
#include "gang.h"
#include "guard.h"
#include "guard_models.h"
#include "objmethod.h"
#include "physworld.h"
#include "sm.h"
#include "splitscreen3.h"
#include <array>
#include <iterator>

namespace debugcast
{
namespace detail
{
constexpr int count = int(std::size(roles));
constexpr int back = -1, cancel = -2;
constexpr int diver = 0x57;
constexpr int swimmerWorld = 36;

struct Session
{
    SW* world = nullptr;
    uint32_t serial = 0;
    std::array<LO*, count> copies{};
    LO* original = nullptr;
    LO* guest = nullptr;
    int pending = -1;
    LO* waitingOn = nullptr;
    float fov = 1.0f, target = 1.0f, nearClip = 100.0f;
};
Session& session(SW* world)
{
    static Session s;
    if (s.world != world || (world && s.serial != world->serial))
    {
        importedPanda = nullptr;
        pandaMarkers = {};
        borrowedGuru = nullptr;
        s = Session{};
        s.world = world;
        if (world) s.serial = world->serial;
    }
    return s;
}

bool playable(const LO* p)
{
    return p && (FIsLoDerivedFrom(p, sly3::CID_PLAYER) ||
                 p->Cid() == sly3::CID_CARMELITA || p->Cid() == diver);
}

bool canHandOff(SW* world, LO* current)
{
    return world && current && current->fInWorld && !current->fRemoved && !current->fSpareNs &&
           FCanDebugHandoff3() && g_transition.wipes == WIPES_Idle && !FSkipCutFastForward() &&
           !split3::FActive() && !FPcRcActive() && !sly3::debugprops::sceneRunning();
}

bool riding(const Session& s, LO* current)
{
    if (!s.guest || s.guest->Cid() != sly3::CID_GURU || !s.guest->fInWorld || !current) return false;
    // The guard owns the pad during JOBRIDE3. For scripted ride links and
    // the frame before the guard takes over, the Guru still has it himself.
    if (s.guest != current)
        return sly3::PloLinkRider3(PloRideLink3(PguardFromLo(current))) == s.guest;
    auto* guru = sly3::PguruFromLo(s.guest);
    return guru && guru->ploRide;
}

bool canSwitch(SW* world, LO* current)
{
    if (!canHandOff(world, current)) return false;
    if (current->Cid() == sly3::CID_GURU)
        if (auto* guru = sly3::PguruFromLo(current); guru && guru->ploRide) return false;
    // Keep ownership of the safe house, hacking boards, cutscenes and other
    // scripted interfaces intact. A parked vehicle can be resumed where it was.
    const bool vehicle = current->Cid() >= 0x53 && current->Cid() <= 0x58;
    return (playable(current) || vehicle) &&
           (NPoEnabled(current) == 1 || IPlayerCarm3(current) == 0);
}

LO* local(Session& s, int index, LO* current)
{
    const Role& r = roles[index];
    if (current && current->Cid() == r.cid) return current;
    if (s.original && s.original->Cid() == r.cid) return s.original;
    if (s.copies[index]) return s.copies[index];
    // A dormant King can lack the mission proxies that launch his rockets.
    // The isolated copy has a verified projectile group and uses the native
    // charge events. Keep the Guru's ride state off campaign actors too.
    if (r.cid == sly3::CID_PANDA_KING || r.cid == sly3::CID_GURU) return nullptr;
    // Use a dormant campaign actor if available. A live companion may own a
    // scripted path or dialogue, so never take it out of the quest.
    for (LO* p : s.world->mpcidaplo[r.cid])
        if (p && p->oid == r.oid && !p->paloParent && !p->fSpareNs && !p->ploCloneOf &&
            p->iclone == 0 && p->fRemoved && !p->fInWorld)
            return p;
    return nullptr;
}

LO* donor(int record, const Role& r)
{
    SW* source = PswKeptWorld(record);
    if (!source) return nullptr;
    // A filtered source may contain the King but lack his projectile group.
    if (r.cid == sly3::CID_PANDA_KING && !sly3::debugprops::pandaRocket(record)) return nullptr;
    for (LO* p : source->mpcidaplo[r.cid])
        if (p && p->oid == r.oid && !p->paloParent && !p->ploCloneOf && p->iclone == 0)
            return p;
    return nullptr;
}

int recordFor(const Role& r)
{
    // m_ext contains torso-only entries for several characters. c_ext has
    // all seven complete land actors, including the Panda King's ammunition.
    const int first = r.cid == diver ? swimmerWorld : sly3::debugprops::landWorld;
    // An earlier tool may already hold a filtered read of the same file.
    // The alternate source is only needed if that read lacks this role.
    const auto status = PckwsKeptWorld(first);
    if (status == PCKWS_Failed || (status == PCKWS_Ready && !donor(first, r)))
        return r.cid == diver ? 33 : (r.cid == sly3::CID_CARMELITA ? 29 : sly3::debugprops::alternateLand);
    return first;
}

void prepare(LO* p)
{
    // Do not run mission code on the destination map. Its object numbers can
    // mean something completely different there. Native player input remains.
    p->pframe.reset();
    p->psidebag.reset();
    if (p->Cid() == diver)
    {
        // Use the native swimmer's free mode. Partner, camera, projectiles
        // and mission meters refer to objects outside his own subtree.
        std::erase_if(p->aopt, [](const OPT& option) {
            return option.eopid >= 1919 && option.eopid <= 1929;
        });
    }
}

void importMarkers(SW* world, int record)
{
    // The marker proxy's instance rows only exist in the source world.
    // Allocate up to the native four locks when the player is imported,
    // never while the actor update is iterating the world's targets.
    auto* library = PswKeptWorld(record);
    if (!library) return;
    for (const auto& group : library->awe)
    {
        if (group.cloLoaded != 1 || group.aplo.empty() || group.StrName() != "FK$Xpanda_king_target") continue;
        LO* marker = group.aplo.front();
        if (!marker || marker->paloParent || !FIsLoDerivedFrom(marker, sly3::CID_ALO)) continue;
        for (auto& copy : pandaMarkers)
            copy = PloPcCloneIntoWorld(world, marker, false, nullptr, prepare);
        break;
    }
}

// The BRX loader removes animation definitions from the scene as it binds
// their named slots. PloCloneLo intentionally skips those children, so
// guard_models::bindCopy can only restore the slots that got real copies.
// As in InitSlyCopy3, share the missing clips and state machines from the
// kept template. Their playback instances target the new actor's own XFs.
// Never share a live model, proxy, mission object or controller.
void bindCastAnimations(ALO* actor, const ALO* source)
{
    for (const auto& [slot, part] : source->apart)
    {
        if (!dynamic_cast<ASEG*>(part) && !dynamic_cast<SM*>(part)) continue;
        auto found = std::find_if(actor->apart.begin(), actor->apart.end(),
            [&](const auto& entry) { return entry.first == slot; });
        if (found == actor->apart.end()) actor->apart.emplace_back(slot, part);
        else if (!found->second) found->second = part;
    }
}

LO* importActor(Session& s, int index, LO* source, int record)
{
    SW* const world = s.world;
    const auto first = world->aploAll.size();
    LO* root = PloPcCloneIntoWorld(world, source, false, nullptr, prepare);
    if (!root || !guard_models::bindCopy(world, first, static_cast<ALO*>(root),
            static_cast<ALO*>(source), prepare)) return nullptr;
    if (FIsLoDerivedFrom(root, sly3::CID_PLAYER))
        bindCastAnimations(static_cast<ALO*>(root), static_cast<ALO*>(source));
    const auto end = world->aploAll.size();
    for (size_t i = first; i < end; ++i)
        PostLoadDebugClonePhys(world->aploAll[i].get());
    struct StartScope
    {
        explicit StartScope(LO* p) { startingPlayer = p; }
        ~StartScope() { startingPlayer = nullptr; }
    } scope(root);
    switch (root->Cid())
    {
    case sly3::CID_JT: InitSlyCopy3(root); break;
    case sly3::CID_BENTLEY:
    case sly3::CID_MURRAY: InitGangMember3(root); break;
    case sly3::CID_GURU:
    case sly3::CID_PENELOPE:
    case sly3::CID_PANDA_KING:
        sly3::InitGuruMember3(root);
        if (std::getenv("SLY2N_DEBUGMENUPRINT"))
            if (const auto* p = sly3::PguruFromLo(root))
                std::printf("debug3: cast %d idle %d walk %d run %d charge %d\n", root->oid,
                    p->psmIdle ? p->psmIdle->oid : -1, int(p->gaitWalk.pbl != nullptr),
                    int(p->gaitRun.pbl != nullptr), p->apasegFw[0] ? p->apasegFw[0]->oid : -1);
        break;
    case sly3::CID_CARMELITA: ResetGuard(root, nullptr); break;
    default: break; // StartLoadedLo already initialized the diver.
    }
    if (FIsLoDerivedFrom(root, sly3::CID_PLAYER))
        ShowAloGlobs(static_cast<ALO*>(root), 0x306, (g_grfGame3 & 2) != 0);
    if (root->Cid() == sly3::CID_PANDA_KING)
    {
        // The donor's HUD references are level-local object numbers. A
        // matching number in the loaded world need not even be a HUD item.
        if (auto* king = sly3::PguruFromLo(root))
        {
            king->ploFwCount = king->ploFwGlow = nullptr;
            king->ploMarkerTmpl = nullptr;
        }
        importMarkers(world, record);
        importedPanda = root;
        pandaSerial = world->serial;
    }
    s.copies[index] = root;
    RequestPcSceneRebuild();
    return root;
}

void clearPending(Session& s)
{
    s.pending = -1;
    s.waitingOn = nullptr;
}

void release(Session& s)
{
    borrowedGuru = nullptr;
    s.guest = nullptr;
    s.original = nullptr;
    clearPending(s);
}

void cancelFireworks(LO* player)
{
    if (!player || player != importedPanda) return;
    // The native disable action also releases the targeting markers and
    // retracts the charge animation. Do not fire a salvo on reselection.
    if (auto* king = sly3::PguruFromLo(player); king && king->stateFw != -1)
        if (const auto disable = PfnObjectMethod(0x110810)) disable(player, {});
}

std::string change(Session& s, LO* current, LO* next)
{
    clearPending(s);
    if (!next) return "Character unavailable";
    if (next == current) return {};
    if (!PpadctlOfSo3(next) && CpoRegistered() >= 16) return "Controller slots full";
    SW* world = s.world;
    const bool returning = next == s.original;
    const bool added = next->fRemoved;
    if (added && !returning && next->Cid() == sly3::CID_CARMELITA)
        guard_models::resetDebugDaze(world, static_cast<ALO*>(next));
    if (added) AddLo(world, next);
    if (!next->fInWorld)
    {
        if (added) RemoveLo(world, next);
        return "Character unavailable";
    }
    // Return to a parked vehicle in place. All pedestrian changes match
    // the current location, using the character's own feet and collision.
    if (playable(next)) TeleportActor(next, current);
    if (!FDebugHandoff3(world, next))
    {
        FDebugHandoff3(world, current);
        if (added) RemoveLo(world, next);
        return "Character unavailable";
    }
    if (IdefPcCharPuppet() >= 0 || IdefPcCharPuppetWanted() >= 0)
        RequestPcCharPuppet(world, -1);
    cancelFireworks(current);
    if (playable(current)) RemoveLo(world, current);
    if (FIsLoDerivedFrom(next, sly3::CID_PLAYER))
        if (void* slot = PvNativeVt(next, 88))
            reinterpret_cast<void (*)(LO*, int)>(slot)(next, 0);
    if (current->Cid() == diver && s.guest == current)
    {
        SetCmFov(&g_cm, s.fov);
        SetCmFovTarget(&g_cm, s.target);
        SetCmNearClip(&g_cm, s.nearClip);
    }
    if (next->Cid() == diver)
    {
        s.fov = g_cm.radFOV;
        s.target = g_cm.radFOVTarget;
        s.nearClip = g_cm.sNearClip;
    }
    CutCm(&g_cm);
    if (returning)
    {
        release(s);
        return "Player restored";
    }
    if (!s.original) s.original = current;
    s.guest = next;
    borrowedGuru = next->Cid() == sly3::CID_GURU ? next : nullptr;
    guruSerial = world->serial;
    for (const auto& r : roles)
        if (next->Cid() == r.cid) return r.name;
    return {};
}
} // namespace detail

std::vector<Entry> list(SW* world)
{
    using namespace detail;
    std::vector<Entry> result;
    if (!world) return result;
    auto& s = session(world);
    LO* current = PloPoCurrent(world);
    const bool ready = canSwitch(world, current);
    if (s.pending >= 0)
        result.push_back({cancel, "Cancel switch", "Back", roles[s.pending].name, current, true});
    const bool mounted = riding(s, current);
    if (s.original && (s.guest == current || mounted))
        result.push_back({back, "Return to player", "Back", "Resume the original character", s.original,
                          ready || (mounted && canHandOff(world, current))});
    for (int i = 0; i < count; ++i)
    {
        const auto& r = roles[i];
        LO* actor = local(s, i, current);
        const int record = actor ? -1 : recordFor(r);
        LO* preview = actor ? actor : donor(record, r);
        const auto state = actor ? PCKWS_Ready : PckwsKeptWorld(record);
        const bool available = ready && (preview || state == PCKWS_Loading || state == PCKWS_None);
        const bool active = actor && actor == current;
        const char* value = active ? "Current" : !available ? "Unavailable" :
                            s.pending == i || state == PCKWS_Loading ? "Loading" : preview ? "Ready" : "Load";
        result.push_back({i, r.name, value, ready ? r.action : "Resume single-player gameplay",
                          preview, available && !active && s.pending != i});
    }
    return result;
}

void requestPreview(SW* world, int index)
{
    using namespace detail;
    if (!world || index < 0 || index >= count || g_transition.fPending) return;
    auto& s = session(world);
    if (local(s, index, PloPoCurrent(world))) return;
    const int record = recordFor(roles[index]);
    if (PckwsKeptWorld(record) == PCKWS_None && !FPcKeptWorldsLoading()) RequestPcCastWorld(record);
    if (FPcKeptWorldsLoading()) PumpPcKeptWorlds(world);
}

std::string select(SW* world, int index)
{
    using namespace detail;
    if (!world) return "Character unavailable";
    auto& s = session(world);
    clearPending(s);
    if (index == cancel) return {};
    LO* current = PloPoCurrent(world);
    if (index == back && s.original && riding(s, current) && canHandOff(world, current))
    {
        sly3::GuruJumpOff3(s.guest);
        current = PloPoCurrent(world);
        if (current != s.guest || riding(s, current)) return "Character unavailable";
    }
    if (!canSwitch(world, current)) return "Resume single-player gameplay";
    if (index == back && s.original && s.guest == current) return change(s, current, s.original);
    if (index < 0 || index >= count) return "Character unavailable";
    if (LO* actor = local(s, index, current)) return change(s, current, actor);
    const auto& role = roles[index];
    const int record = recordFor(role);
    if (LO* source = donor(record, role))
        return change(s, current, importActor(s, index, source, record));
    const auto state = PckwsKeptWorld(record);
    if (state == PCKWS_Ready || state == PCKWS_Failed) return "Character unavailable";
    if (state == PCKWS_None && !FPcKeptWorldsLoading()) RequestPcCastWorld(record);
    s.pending = index;
    s.waitingOn = current;
    return "Loading";
}

std::string step(SW* world, bool debugEnabled)
{
    using namespace detail;
    auto& s = session(world);
    if (!world || (!s.guest && s.pending < 0)) return {};
    LO* current = PloPoCurrent(world);
    if (!debugEnabled || s.waitingOn != current || !canSwitch(world, current)) clearPending(s);
    if (g_transition.fPending || FPcRcActive() || !FCanDebugHandoff3()) return {};
    if (riding(s, current))
    {
        if (!debugEnabled && canHandOff(world, current)) sly3::GuruJumpOff3(s.guest);
        return {};
    }
    if (s.guest && s.guest != current)
    {
        // A mission reclaimed the controller. Never override its choice.
        cancelFireworks(s.guest);
        if (s.guest->fInWorld && NPoEnabled(s.guest) != 1 &&
            std::find(s.copies.begin(), s.copies.end(), s.guest) != s.copies.end())
            RemoveLo(world, s.guest);
        release(s);
        return {};
    }
    if (!debugEnabled && s.original && current == s.guest && canSwitch(world, current))
        return change(s, current, s.original);
    if (s.pending < 0 || FPcKeptWorldsLoading()) return {};
    return select(world, s.pending);
}
} // namespace debugcast
