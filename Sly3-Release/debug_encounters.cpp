// Native patrol controls. Use the world's own templates and real AI jobs. No changes
// to the proxy pools, global AI pause flag or campaign entries are persisted.
#include "debug_encounters.h"
#include "debug_ordnance.h"
#include "regionids.h"
#include "projectile.h"
#include "debug_ride.h"
#include "clock.h"
#include "damage.h"
#include "activate.h"
#include "ai.h"
#include "aijobs.h"
#include "aipursuit.h"
#include "airide3.h"
#include "alo.h"
#include "brx.h"
#include "bsp.h"
#include "cls.h"
#include "cm.h"
#include "detect.h"
#include "game/sly3.h"
#include "guard.h"
#include "guard_models.h"
#include "navlink.h"
#include "pccharacter.h"
#include "physworld.h"
#include "pickup.h"
#include "po.h"
#include "pocket.h"
#include "sm.h"
#include "so.h"
#include "step.h"
#include "sw.h"
#include "vtnative.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string_view>

const std::vector<SOE*>& ApsoeOccluders();  // spawner.cpp

namespace debug_encounters {
namespace {
// The generic guard class also contains bosses, quest actors and civilians.
// The group names survive PAL / USA renumbering. Bosses are opt-in copies.
struct Patrol {
    const char* group;
    const char* label;
    int world;
    int cid = sly3::CID_GUARD;
    bool boss = cid >= 0x3E;
};
constexpr Patrol catalog[] = {
    {"FK$Xdoberman_guard", "Doberman", 3},
    {"FK$Xecto_swarmer", "Light patrol", 3},
    {"FK$Xendo_swarmer", "Heavy patrol", 3},
    {"FK$Xnpc_ape", "Ape", 9},
    {"FK$Xnpc_kangaroo", "Kangaroo", 8},
    {"FK$Xnpc_dingo", "Dingo", 8},
    {"FK$Xnpc_bunny_swarmer", "Rabbit", 15},
    {"FK$Xnpc_pig_swarmer", "Pig", 15},
    {"FK$Xnpc_ram_guard", "Ram", 15},
    {"FK$Xnpc_tiger_guard", "Tiger", 23},
    {"FK$Xnpc_monkey_swarmer", "Monkey", 23},
    {"FK$Xsquat_swarmer", "Patrol guard", 23},
    {"FK$Xnpc_hound_guard", "Hound", 31},
    {"FK$Xnpc_elephant_guard", "Elephant", 37},
    {"FK$Xnpc_gator_crab", "Crab", 37},
    {"FK$Xnpc_wolf", "Wolf", 15, 0x3D},
    {"FK$Xnpc_hopping_vampire", "Vampire", 23, 0x3D},
    {"FK$Xnpc_croc", "Crocodile", 34},
    {"FK$Xnpc_small_dragon", "Dragon", 23},
    {"FK$Xnpc_belgium", "Belgium", 16},
    {"FK$Xnpc_iceland", "Iceland", 16},
    {"FK$Xv_lion_boss", "Octavio", 3, 0x3E},
    {"FK$Xnpc_baron", "Black Baron", 15, 0x3F},
    {"FK$Xmuggshot", "Muggshot", 16, 0x40},
    {"FK$Xnpc_prince", "General Tsao", 23, 0x41},
    {"FK$Xnpc_le_fwee", "Captain LeFwee", 31, 0x42},
    {"FK$Xnpc_doctor_m", "Dr. M", 37, 0x43},
    // Both crocodiles use OID 46839, but the Outback model has its own setup.
    {"FK$Xo_croc", "Outback crocodile", 8},
    {"FK$Xo_scorpion", "Scorpion", 9},
    // The flashback enemy is a GUARD, distinct from the playable Panda King.
    {"FK$Xflashback_panda_king", "Panda King (flashback)", 25, sly3::CID_GUARD, true}
};

struct Copy {
    LO* actor = nullptr;
    int key = -1;
};
struct Shot {
    ALO* model = nullptr;
    Weapon kind = Weapon::Plane;
};
struct Order {
    ALO* owner = nullptr;
    Weapon kind = Weapon::Plane;
    glm::vec3 direction{};
    int count = 0;
};
struct Session {
    Order order;
    std::array<Shot, 32> shots{};
    uint32_t serial = 0;
    bool stopped = false;
    int pending = -1;
    LO* requester = nullptr;
    // The scene owns the objects until the next level. Reuse inactive actors
    // of the same kind and bound total allocations even if a model fails.
    // Keep the 16-actor live limit, but let the player try every distinct
    // template without needing a level change after 16 different knockouts.
    static constexpr size_t liveLimit = 16;
    std::array<Copy, std::size(catalog) + liveLimit - 1> copies{};
    size_t count = 0;
};
Session session;

bool active(SW* world)
{
    return world && world == g_psw;
}

Session& current(SW* world)
{
    if (world->serial != session.serial) {
        session = {};
        session.serial = world->serial;
    }
    return session;
}

int patrol(const WE& group)
{
    const std::string_view name(group.achName, strnlen(group.achName, sizeof group.achName));
    for (size_t i = 0; i < std::size(catalog); ++i)
        if (name == catalog[i].group) return int(i);
    return -1;
}

// Do not clone a mission placement with its instance bindings, script, pocket
// or rider. The level editor uses the first model of each streaming group too.
LO* model(const WE& group, int key)
{
    if (group.cloLoaded < 1 || group.aplo.empty()) return nullptr;
    LO* actor = group.aplo.front();
    return actor && actor->Cid() == catalog[key].cid && !actor->paloParent &&
        !actor->ploCloneOf && !actor->iclone && FLoGuard(actor)
        ? actor : nullptr;
}

LO* findSource(SW* world, int key)
{
    // Kept worlds have no active GUARD table. Inspect the class of the
    // unplaced model instead. A running level may only donate a proxy.
    for (auto* sw : {PswKeptWorld(catalog[key].world), world}) {
        if (!sw) continue;
        for (const auto& group : sw->awe) {
            if (sw == world && (!group.x60 || group.x5C || catalog[key].boss)) continue;
            if (group.cloLoaded > 0 && std::string_view(group.achName,
                    strnlen(group.achName, sizeof group.achName)) == catalog[key].group)
                if (auto* p = model(group, key); p && !p->fInWorld &&
                    (sw != world || (p->fRemoved && p->oidInstance == -1 && !PproxyOfInstance(p)))) return p;
        }
    }
    return nullptr;
}

void isolate(LO* part)
{
    part->psidebag.reset();
    part->pframe.reset();
    part->iframe = -1;
    // Guard effects (KO birds, smoke, muzzle flashes) start hidden. Let
    // StartLoadedLo honour their removal until an animation shows them.
    // Keep the existing ammunition and root activation rules.
    if (!part->paloParent || !FLoGuard(PloRoot(part))) part->fRemoveAtStart = false;
    // Keep these local aliases for knockout animation events 7 and 8.
    if (part->paloParent && FLoGuard(part->paloParent) && guard_models::dazeEffect(part)) return;
    if (part->oidInstance != -1) {
        const auto old = part->oidInstance;
        part->oidInstance = -1;
        NoteOidInstanceChanged(g_psw, part, old);
    }
}

// Mission scripts normally register a boss's attacks. The debug copy runs
// without those scripts, so JOBPURSUE can chase forever with an empty list.
// Keep explicit loadouts (Muggshot, flashback Panda King) and only recover
// enabled actions on this copy. PactionSelect still owns range and cooldown.
void bindBossActions(GUARD* guard)
{
    if (!guard->aploEDC.empty()) return;
    ALO* actor = guard->palo;
    for (LO* child : actor->aploChild) {
        if (child->Cid() != S3CID(0x78) || child->paloParent != actor || !child->ploCloneOf) continue;
        const auto* action = PactionOf(child, guard);
        if (!action || !action->fA8) continue;
        const auto& kind = action->kinde;
        const LO* clip = kind.k == 2 && kind.pk2 ? kind.pk2->paseg : kind.plo;
        // A numeric OID can also resolve to another actor on the current map.
        if (!clip || kind.k < 0 || !FLoInParentChain(clip, actor)) continue;
        if (guard->aploEDC.empty()) guard->aoidEB8.clear();
        guard->aoidEB8.push_back(child->oid);
        guard->aploEDC.push_back(child);
        if (guard->aploEDC.size() == 8) break; // FnAddGuardAction's limit
    }
}

// Cast down onto solid floor in the camera's forward arc, on this storey.
// Never teleport to the player when no nearby floor is available.
bool placement(LO* player, glm::vec3& point, glm::mat3& facing)
{
    glm::vec3 forward(g_cm.mat[0].x, g_cm.mat[0].y, 0.f);
    if (!(glm::length(forward) > 0.01f)) forward = glm::vec3(1,0,0);
    forward = glm::normalize(forward);
    const glm::vec3 up(0,0,1), left = glm::cross(up, forward);
    const glm::vec3 origin = PosLoWorld(player);
    if (!std::isfinite(origin.x + origin.y + origin.z + forward.x + forward.y)) return false;
    const auto& occluders = ApsoeOccluders();
    for (float distance : {375.f, 245.f, 525.f})
        for (float offset : {0.f, 0.65f, -0.65f, 1.25f, -1.25f}) {
            const glm::vec3 dir = forward * std::cos(offset) + left * std::sin(offset);
            point = origin + dir * distance;
            if (!FDropOnGround(&point, 90.f, -250.f, false)) continue;
            LSG line;
            if (PsoeHitTestLineObjects(0, origin + up * 45.f, point + up * 90.f, occluders, &line) ||
                PsoeHitTestLineObjects(0, point + up * 5.f, point + up * 180.f, occluders, &line)) continue;
            bool clear = true;
            for (const GUARD* other : ApguardActive())
                if (other && other->palo && other->palo->fInWorld && glm::length(PosAi(other->palo) - point) < 190.f) {
                    clear = false;
                    break;
                }
            if (!clear) continue;
            facing = glm::mat3(-dir, glm::cross(up, -dir), up);
            return true;
        }
    return false;
}

// A model name alone cannot distinguish a story actor from a street patrol.
// A mission can take over a spawner's proxy and issue its own command list.
bool ambient(SW* world, GUARD* guard)
{
    auto* actor = guard->palo;
    if (actor->Cid() != sly3::CID_GUARD || guard->n1000 != 1 || !PproxyOfInstance(actor) ||
        actor->ichannel < 0 || size_t(actor->ichannel) >= world->awe.size()) return false;
    const auto& group = world->awe[size_t(actor->ichannel)];
    const int key = patrol(group);
    if (!group.x60 || key < 0 || catalog[key].boss || catalog[key].cid != actor->Cid()) return false;
    const auto* reaction = static_cast<JOBREACT*>(PjobFind(guard, 0x9C));
    if (!reaction || reaction->msg.k == 5) return false;
    const auto* script = static_cast<JOBSCRIPT*>(PjobFind(guard, 0xA9));
    return !script || script->pcmdlist == guard->pcmdlistPatrol || script->pcmdlist == guard->pcmdlistHome;
}

// Use the same authored filters as a thrown guard's landing or a melee hit.
// A KO is delivered through the normal contact, animation and listener path.
uint32_t contact(SW* world, LO* player, GUARD* guard, float radius)
{
    ALO* actor = guard ? guard->palo : nullptr;
    if (!actor || actor == player || actor->paloParent || actor->fRemoved || !actor->fInWorld ||
        !FLoActive(actor) || guard->f330 || guard->n33C <= 0 || !actor->nAdd) return 0;
    const auto& copies = current(world).copies;
    const bool own = std::any_of(copies.begin(), copies.end(),
        [actor](const Copy& copy) { return copy.actor == actor; });
    if ((!own && !ambient(world, guard)) ||
        !(glm::length(PosAi(actor) - PosLoWorld(player)) <= radius) ||
        PloGuardRider3(guard) || KGuardRelation3(guard, player) < 2) return 0;
    for (uint32_t kind : {0x40000u, 0x20000u, 0x200u})
        if (GrfAloXpBytes(actor, kind) & 0x3A) return kind;
    return 0;
}

int area(SW* world, float meters, bool apply)
{
    if (!active(world) || !std::isfinite(meters) || meters <= 0.f) return 0;
    LO* player = PloPoCurrent(world);
    if (!player || !player->fInWorld) return 0;
    const float radius = std::min(meters, 100.f) * 100.f;
    struct Target { ALO* actor; uint64_t generation; };
    std::vector<Target> targets;
    int count = 0;
    for (GUARD* guard : ApguardActive())
        if (contact(world, player, guard, radius)) {
            if (apply) targets.push_back({guard->palo, guard->palo->nAdd});
            else ++count;
        }
    // Contacts can run a mission callback and recycle another guard's row.
    const auto serial = world->serial;
    for (const auto& t : targets) {
        if (!active(world) || world->serial != serial || PloPoCurrent(world) != player || !player->fInWorld) break;
        if (t.actor->nAdd != t.generation) continue;
        auto* guard = PguardFromLo(t.actor);
        const uint32_t kind = contact(world, player, guard, radius);
        if (!kind) continue;
        CTMSG hit{};
        hit.ploSender = player;
        hit.ploReceiver = t.actor;
        hit.grfFilter = kind;
        hit.nKill3 = 1;
        hit.nState = 50;
        hit.pos = PosAi(t.actor);
        hit.vec = hit.pos - PosLoWorld(player);
        if (PaloAcceptContact(&hit) == t.actor && active(world) && world->serial == serial &&
            (t.actor->nAdd != t.generation || !t.actor->fInWorld || guard->n33C == 0)) ++count;
    }
    return count;
}
} // namespace

std::vector<Guard> guards(SW* world)
{
    std::vector<Guard> result;
    if (!active(world)) return result;
    for (int i = 0; i < int(std::size(catalog)); ++i) {
        const auto& c = catalog[i];
        result.push_back({i,c.label,findSource(world,i),c.cid,c.world,c.boss,c.group});
    }
    return result;
}

bool needsGroup(int record, const std::string& name)
{
    for (const auto& row : catalog)
        if (record == row.world && name == row.group) return true;
    return false;
}

void preview(SW* world, int key)
{
    if (!active(world) || size_t(key) >= std::size(catalog) || findSource(world,key)) return;
    const int record = catalog[key].world;
    if (!FPcKeptWorldsLoading() && PckwsKeptWorld(record) == PCKWS_None) RequestPcCastWorld(record);
    if (FPcKeptWorldsLoading()) PumpPcKeptWorlds(world);
}

const char* request(SW* world, int key)
{
    if (!active(world) || size_t(key) >= std::size(catalog)) return "Not available";
    auto& state = current(world);
    state.pending = -1;
    if (findSource(world,key)) return spawn(world,key) ? "Spawned" : "Not available";
    const auto status = PckwsKeptWorld(catalog[key].world);
    if (status == PCKWS_Ready || status == PCKWS_Failed) return "Not available";
    state.pending = key;
    state.requester = PloPoCurrent(world);
    if (!FPcKeptWorldsLoading()) RequestPcCastWorld(catalog[key].world);
    return "Loading";
}

void fire(ALO* owner, Weapon weapon, glm::vec3 direction, int count)
{
    const float length = glm::length(direction);
    if (!g_psw || !owner || PloPoCurrent(g_psw) != owner || !std::isfinite(length) || length <= .01f) return;
    // Preserve the displacement to a locked target until the shot is placed.
    current(g_psw).order = {owner, weapon, direction, std::clamp(count,1,4)};
}

void blast(ALO* source, glm::vec3 center, float radius)
{
    if (!source || !g_psw || !(radius > 0)) return;
    auto* world = g_psw;
    const auto serial = world->serial;
    const auto guards = ApguardActive();
    for (auto* g : guards) {
        if (g_psw != world || world->serial != serial) return;
        auto* body = g ? g->palo : nullptr;
        if (!body || body == source || body == PloPoCurrent(world) || !body->fInWorld || !FLoActive(body) ||
            g->n33C <= 0 || PloGuardRider3(g) || body->Cid() != sly3::CID_GUARD) continue;
        if (!spawnedGuard(body) && !ambient(world, g)) continue;
        const auto point = PosAi(body);
        if (glm::length(point-center) > radius) continue;
        LSG hit;
        if (PsoeHitTestLineObjects(0,center,point,ApsoeOccluders(),&hit)) continue;
        for (auto kind : {0x40000u,0x20000u,0x200u}) {
            if (!(GrfAloXpBytes(body,kind) & 0x3A)) continue;
            CTMSG msg{};
            msg.ploSender = source;
            msg.ploReceiver = body;
            msg.grfFilter = kind;
            msg.nKill3 = 1;
            msg.nState = 50;
            msg.pos = point;
            msg.vec = point-center;
            PaloAcceptContact(&msg);
            break;
        }
    }
}

static void launch(SW* world, Session& state, Order order)
{
    auto* owner = order.owner;
    if (!owner || PloPoCurrent(world) != owner || !owner->fInWorld) return;
    const bool plane = order.kind == Weapon::Plane;
    const bool rocket = order.kind == Weapon::Firework;
    auto* tmpl = rocket ? sly3::debugprops::pandaRocket(sly3::debugprops::landWorld) :
        PloKeptFind(plane ? 15 : 23, sly3::OidFromUsa(plane ? 37428 : 38587), S3CID(0x4F));
    if (rocket && !tmpl) tmpl = sly3::debugprops::pandaRocket(sly3::debugprops::alternateLand);
    if (!tmpl) {
        // A vehicle can be ready before its isolated ammunition group. Ask
        // for the original source once, and never fire a stale input later.
        int record = plane ? 15 : sly3::debugprops::landWorld;
        if (rocket && (PckwsKeptWorld(record) == PCKWS_Ready || PckwsKeptWorld(record) == PCKWS_Failed))
            record = sly3::debugprops::alternateLand;
        if (PckwsKeptWorld(record) == PCKWS_None) RequestPcCastWorld(record);
        return;
    }
    using AimMissile = void (*)(ALO*, LO*, const glm::vec3&);
    const auto aim = rocket ? PfnVt<AimMissile>(tmpl, 78) : nullptr;
    if (rocket && !aim) return;
    constexpr float rocketSpeed = 2600.f, rocketLifetime = 3.f;
    const auto dir = glm::normalize(order.direction);
    bool created = false;
    for (int i=0; i<order.count; ++i) {
        Shot* slot = nullptr;
        for (auto& s : state.shots) {
            if (!s.model && !slot) slot = &s;
            if (s.model && s.kind == order.kind && !s.model->fInWorld) { slot = &s; break; }
        }
        if (!slot) break;
        if (!slot->model) {
            slot->model = dynamic_cast<ALO*>(PloPcCloneIntoWorld(world,tmpl,false,nullptr,isolate));
            if (!slot->model) break;
            slot->kind = order.kind;
            created = true;
        }
        auto* shot = slot->model;
        auto left = glm::cross(glm::vec3(0,0,1),dir);
        if (glm::length(left) < .001f) left = glm::vec3(0,1,0);
        else left = glm::normalize(left);
        const auto up = glm::cross(dir,left);
        const float spread = (float(i)-.5f*(order.count-1));
        const auto origin = PosAloCenter(owner);
        const auto start = origin + dir*(plane ? 235.f : rocket ? 92.f : 65.f)
                         + up*(rocket ? 55.f : plane ? 0.f : 15.f) + left*(spread*16.f);
        LSG hit;
        if (PsoeHitTestLineObjects(0,origin,start,ApsoeOccluders(),&hit)) break;
        if (auto* fn = PvNativeVt(shot,26)) reinterpret_cast<void(*)(LO*,LO*)>(fn)(shot,nullptr);
        AddLo(world,shot);
        SetAloCnstrLin(shot,0);
        SetAloCnstrAng(shot,0);
        SetAloPos(shot,start);
        SetAloRotation(shot,glm::mat3(dir,left,up));
        SetAloVelocityTo(shot,dir*(plane ? 30000.f : rocket ? rocketSpeed : 5000.f));
        SetAloAngVelocityTo(shot,glm::vec3(0));
        SetProjectileLauncher(shot,owner);
        SetProjectileFilter(shot,0x40000u);
        if (!rocket) {
            // The RC mission round is controller-only and relies on its
            // mission handler. Allow direct impacts, not a 2 m explosion.
            shot->SetField3(0,0x130,0);
            shot->SetField3(0,0x144,0);
            const float contactRadius = 10.f;
            uint32_t radiusBits;
            std::memcpy(&radiusBits,&contactRadius,sizeof radiusBits);
            shot->SetField3(0,0x13C,radiusBits);
            shot->SetField3(0,0x140,radiusBits);
            // h_ext has the AI round (37428), not the player's 95692.
            // Use the player's 25 damage and the standard 10 for RC.
            shot->SetField3(0,0x1D4,plane ? 25 : 10);
            shot->SetField3(0,0x1D8,0);
        }
        if (aim) {
            // Same missile slot as the native launcher. A free shot supplies
            // a unit camera vector, a lock supplies target minus owner.
            const auto point = glm::length(order.direction) > 1.01f
                ? PosLoWorld(owner) + order.direction : start + dir * (rocketSpeed * rocketLifetime);
            aim(shot, nullptr, point);
        }
        ExpireProjectileIn(shot,rocket ? rocketLifetime : 1.4f);
        CheckLoRootNow(world,shot);
    }
    if (created) RequestPcSceneRebuild();
}

const char* step(SW* world, bool enabled)
{
    if (!active(world)) return nullptr;
    auto& state = current(world);
    const auto order = state.order;
    state.order = {};
    if (enabled && order.owner) launch(world,state,order);
    if (state.pending < 0) return nullptr;
    if (!enabled || PloPoCurrent(world) != state.requester) {
        state.pending = -1;
        return nullptr;
    }
    if (FPcKeptWorldsLoading()) return nullptr;
    return request(world, state.pending);
}

bool spawn(SW* world, int key)
{
    return spawn(world, key, nullptr);
}

bool spawnedGuard(const LO* actor)
{
    if (!actor || !g_psw || session.serial != g_psw->serial) return false;
    for (const auto& copy : session.copies)
        if (copy.actor == actor)
            return !catalog[copy.key].boss && actor->Cid() == sly3::CID_GUARD && actor->fInWorld && !actor->fRemoved;
    return false;
}

bool spawn(SW* world, int key, LO** outActor)
{
    if (outActor) *outActor = nullptr;
    if (!active(world) || key < 0 || size_t(key) >= std::size(catalog)) return false;
    if (outActor && (catalog[key].boss || catalog[key].cid != sly3::CID_GUARD)) return false;
    LO* player = PloPoCurrent(world);
    if (!player || !player->fInWorld) return false;
    LO* source = findSource(world,key);
    if (!source) return false;
    glm::vec3 point;
    glm::mat3 facing;
    if (!placement(player, point, facing)) return false;

    auto& state = current(world);
    if (std::count_if(state.copies.begin(), state.copies.end(),
            [](const Copy& copy) { return copy.actor && copy.actor->fInWorld; }) >= int(Session::liveLimit))
        return false;
    Copy* slot = nullptr;
    for (auto& copy : state.copies)
        if (copy.key == key && copy.actor && copy.actor->fRemoved && !copy.actor->fInWorld) {
            slot = &copy;
            break;
        }
    if (!slot) {
        if (state.count >= state.copies.size()) return false;
        const auto first = world->aploAll.size();
        slot = &state.copies[state.count++];
        auto* actor = PloPcCloneIntoWorld(world, source, false, nullptr, isolate);
        auto* guard = actor ? PguardFromLo(actor) : nullptr;
        if (!guard || !guard->pdet || !PstepFromLo(actor)) return false;
        if (!guard_models::bindCopy(world, first, guard->palo, static_cast<ALO*>(source), isolate)) return false;
        for (size_t i = first; i < world->aploAll.size(); ++i)
            PostLoadDebugClonePhys(world->aploAll[i].get());
        *slot = {actor, key};
        RequestPcSceneRebuild();
    } else {
        // Use the native proxy release hook to reset the previous knockout,
        // AI orders and inventory. Only our private copies enter this pool.
        const auto fn = reinterpret_cast<void (*)(LO*, LO*)>(PvNativeVt(slot->actor, 27));
        if (!fn) return false;
        fn(slot->actor, nullptr);
    }

    auto* actor = slot->actor;
    auto* guard = PguardFromLo(actor);
    auto* step = PstepFromLo(actor);
    if (!guard || !guard->pdet || !step) return false;
    // A streaming template might currently be carrying a mission key.
    // Let ResetGuard fill only the clone's own pocket with ordinary loot.
    PocketOf(actor) = POCKET{};
    actor->SetField(0, 0x490, 0);
    if (guard->plo494 && PloRoot(guard->plo494) != actor) guard->plo494 = nullptr;
    // ResetGuard removes the object at +0xFEC. A cross-world lookup can
    // match an unrelated mission object in the active level by number.
    if (guard->ploFEC && PloRoot(guard->ploFEC) != actor) guard->ploFEC = nullptr;
    SetStepRotation(step, facing);
    SetStepPos(step, point - glm::vec3(step->vecBase) + glm::vec3(0, 0, 5));
    SetAloVelocityTo(guard->palo, glm::vec3(0));
    SetAloAngVelocityTo(guard->palo, glm::vec3(0));
    guard_models::resetDebugDaze(world, guard->palo);
    SetLoSt(world, actor, 1);
    AddLo(world, actor);
    CheckLoRootNow(world, actor);
    if (!actor->fInWorld || !FLoActive(actor)) {
        RemoveLo(world, actor);
        return false;
    }
    guard->pcmdlistPatrol = nullptr;
    guard->n1000 = 1;
    ClearGuardRegions(actor);
    if (catalog[key].boss) bindBossActions(guard);
    ResetGuard(actor, nullptr);
    if (!PjobFind(guard, 0x9C) || guard->n33C <= 0 || !guard->palo->pglobset ||
        (std::string_view(catalog[key].group).find("_swarmer") != std::string_view::npos &&
         !guard_models::showBody(guard->palo))) {
        RemoveLo(world, actor);
        return false;
    }
    if (outActor) {
        // ResetGuard already inserted the local players.
        guard->pdet->ae.clear();
        *outActor = actor;
    } else AddDetectorTarget(guard->pdet, player);
    return true;
}

int nearby(SW* world, float meters) { return area(world, meters, false); }
int defeat(SW* world, float meters) { return area(world, meters, true); }
bool paused() { return g_psw && session.serial == g_psw->serial && session.stopped; }
void pause(bool value)
{
    if (g_psw) current(g_psw).stopped = value;
    else session = {};
}

void onRetry(SW* world)
{
    if (!active(world) || session.serial != world->serial) return;
    session.stopped = false;
    session.pending = -1;
    session.order = {};
    for (auto& s : session.shots)
        if (s.model && s.model->fInWorld) RemoveLo(world,s.model);
    // The world retains these allocations through a checkpoint restart.
    // Retire only our actors and leave the private slots available for reuse.
    for (const Copy& copy : session.copies)
        if (copy.actor && copy.actor->fInWorld) RemoveLo(world, copy.actor);
}
} // namespace debug_encounters
