// Native patrol controls. Use the world's own templates and real AI jobs. No changes
// to the proxy pools, global AI pause flag or campaign entries are persisted.
#include "debug_encounters.h"
#include "activate.h"
#include "ai.h"
#include "aijobs.h"
#include "airide3.h"
#include "alo.h"
#include "brx.h"
#include "cls.h"
#include "cm.h"
#include "detect.h"
#include "game/sly3.h"
#include "guard.h"
#include "guard_models.h"
#include "navlink.h"
#include "pccharacter.h"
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
// The group names survive PAL / USA renumbering. Only patrols belong here.
struct Patrol {
    const char* group;
    const char* label;
    int cid = sly3::CID_GUARD;
};
constexpr Patrol catalog[] = {
    {"FK$Xdoberman_guard", "Doberman"},
    {"FK$Xecto_swarmer", "Light patrol"},
    {"FK$Xendo_swarmer", "Heavy patrol"},
    {"FK$Xnpc_ape", "Ape"},
    {"FK$Xnpc_kangaroo", "Kangaroo"},
    {"FK$Xnpc_dingo", "Dingo"},
    {"FK$Xnpc_bunny_swarmer", "Rabbit"},
    {"FK$Xnpc_pig_swarmer", "Pig"},
    {"FK$Xnpc_ram_guard", "Ram"},
    {"FK$Xnpc_tiger_guard", "Tiger"},
    {"FK$Xnpc_monkey_swarmer", "Monkey"},
    {"FK$Xsquat_swarmer", "Patrol guard"},
    {"FK$Xnpc_hound_guard", "Hound"},
    {"FK$Xnpc_elephant_guard", "Elephant"},
    {"FK$Xnpc_gator_crab", "Crab"},
    {"FK$Xnpc_wolf", "Wolf", 0x3D},
    {"FK$Xnpc_hopping_vampire", "Vampire", 0x3D}
};

struct Copy {
    LO* actor = nullptr;
    int key = -1;
};
struct Session {
    uint32_t serial = 0;
    bool stopped = false;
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
    if (!group.x60 || group.cloLoaded != 1 || group.aplo.empty()) return nullptr;
    LO* actor = group.aplo.front();
    return actor && actor->Cid() == catalog[key].cid && !actor->paloParent && PguardFromLo(actor)
        ? actor : nullptr;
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
        !FLoActive(actor) || guard->f330 || guard->n33C <= 0 || !actor->nAdd ||
        actor->ichannel < 0 || size_t(actor->ichannel) >= world->awe.size()) return 0;
    const int key = patrol(world->awe[size_t(actor->ichannel)]);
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
    for (const auto& group : world->awe) {
        if (!group.x60) continue;
        const int key = patrol(group);
        if (key < 0) continue;
        if (LO* actor = model(group, key))
            result.push_back({key, catalog[key].label, actor, actor->Cid()});
    }
    std::sort(result.begin(), result.end(), [](const Guard& a, const Guard& b) { return a.key < b.key; });
    return result;
}

bool spawn(SW* world, int key)
{
    if (!active(world) || key < 0 || size_t(key) >= std::size(catalog)) return false;
    LO* player = PloPoCurrent(world);
    if (!player || !player->fInWorld) return false;
    LO* source = nullptr;
    for (const auto& group : world->awe)
        if (patrol(group) == key && (source = model(group, key))) break;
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
        slot = &state.copies[state.count++];
        auto* actor = PloPcCloneIntoWorld(world, source, false, nullptr, isolate);
        auto* guard = actor ? PguardFromLo(actor) : nullptr;
        if (!guard || !guard->pdet || !PstepFromLo(actor)) return false;
        if (std::string_view(catalog[key].group) == "FK$Xecto_swarmer" &&
            !guard_models::ownSkeleton(world, guard->palo, static_cast<ALO*>(source), isolate)) return false;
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
    if (!PjobFind(guard, 0x9C) || guard->n33C <= 0 || !guard->palo->pglobset ||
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
    // The world retains these allocations through a checkpoint restart.
    // Retire only our actors and leave the private slots available for reuse.
    for (const Copy& copy : session.copies)
        if (copy.actor && copy.actor->fInWorld) RemoveLo(world, copy.actor);
}
} // namespace debug_encounters
