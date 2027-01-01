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
#include "po.h"
#include "pocket.h"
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
    {"FK$Xnpc_doctor_m", "Dr. M", 37, 0x43}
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
    std::array<Copy, 16> copies{};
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
    return actor && actor->Cid() == catalog[key].cid && !actor->paloParent && FLoGuard(actor)
        ? actor : nullptr;
}

LO* findSource(SW* world, int key)
{
    // Kept worlds have no active GUARD table. Inspect the class of the
    // unplaced model instead. A running level may only donate a proxy.
    for (auto* sw : {world, PswKeptWorld(catalog[key].world)}) {
        if (!sw) continue;
        for (const auto& group : sw->awe) {
            if (sw == world && !group.x60) continue;
            if (group.cloLoaded > 0 && std::string_view(group.achName,
                    strnlen(group.achName, sizeof group.achName)) == catalog[key].group)
                if (auto* p = model(group, key); p && !p->fInWorld) return p;
        }
    }
    return nullptr;
}

void isolate(LO* part)
{
    part->psidebag.reset();
    part->pframe.reset();
    part->iframe = -1;
    part->fRemoveAtStart = false;
    if (part->oidInstance != -1) {
        const auto old = part->oidInstance;
        part->oidInstance = -1;
        NoteOidInstanceChanged(g_psw, part, old);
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

// Use the same authored filters as a thrown guard's landing or a melee hit.
// A KO is delivered through the normal contact, animation and listener path.
uint32_t contact(SW* world, LO* player, GUARD* guard, float radius)
{
    ALO* actor = guard ? guard->palo : nullptr;
    if (!actor || actor == player || actor->paloParent || actor->fRemoved || !actor->fInWorld ||
        !FLoActive(actor) || guard->f330 || guard->n33C <= 0 || !actor->nAdd) return 0;
    int key = -1;
    for (const auto& copy : current(world).copies)
        if (copy.actor == actor) { key = copy.key; break; }
    if (key < 0 && actor->ichannel >= 0 && size_t(actor->ichannel) < world->awe.size()) {
        key = patrol(world->awe[size_t(actor->ichannel)]);
        // Do not treat authored boss encounters as ambient patrols.
        if (key >= 0 && catalog[key].cid >= 0x3E) return 0;
    }
    if (key < 0 || actor->Cid() != catalog[key].cid ||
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
        result.push_back({i,c.label,findSource(world,i),c.cid,c.world,c.cid >= 0x3E});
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
    if (!g_psw || !owner || PloPoCurrent(g_psw) != owner || !(glm::length(direction) > .01f)) return;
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
        const bool spawned = std::any_of(session.copies.begin(),session.copies.end(),
            [body](const Copy& copy) { return copy.actor == body; });
        if (!spawned && (body->ichannel < 0 || size_t(body->ichannel) >= world->awe.size() ||
            patrol(world->awe[body->ichannel]) < 0)) continue;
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
    if (!tmpl) return;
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
    if (!active(world) || key < 0 || size_t(key) >= std::size(catalog)) return false;
    LO* player = PloPoCurrent(world);
    if (!player || !player->fInWorld) return false;
    LO* source = findSource(world,key);
    if (!source) return false;
    glm::vec3 point;
    glm::mat3 facing;
    if (!placement(player, point, facing)) return false;

    auto& state = current(world);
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
    SetStepRotation(step, facing);
    SetStepPos(step, point - glm::vec3(step->vecBase) + glm::vec3(0, 0, 5));
    SetAloVelocityTo(guard->palo, glm::vec3(0));
    SetAloAngVelocityTo(guard->palo, glm::vec3(0));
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
    ResetGuard(actor, nullptr);
    if ((!PjobFind(guard, 0x9C) && catalog[key].cid < 0x3E) || guard->n33C <= 0 || !guard->palo->pglobset ||
        (std::string_view(catalog[key].group).find("_swarmer") != std::string_view::npos &&
         !guard_models::showBody(guard->palo))) {
        RemoveLo(world, actor);
        return false;
    }
    AddDetectorTarget(guard->pdet, player);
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
