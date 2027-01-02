#pragma once

// A small allowlist from the player's own regional worlds. Do not execute a
// donor job, take an existing mission actor or persist a temporary pad owner.
#include "debug_ride.h"
#include "debug_world_props.h"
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

#include <algorithm>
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
enum class Kind { Furniture, Containers, Street, Lighting, Nature, Doors, Structures, Decorations, Tools, Transport, Kitchenware, Signs, Count };
inline constexpr int kindCount = int(Kind::Count);
inline constexpr const char* kindNames[] = {
    "Furniture", "Containers", "Street props", "Lighting", "Nature", "Doors", "Structures", "Decorations", "Tools", "Transport", "Kitchenware", "Signs"
};
static_assert(sizeof(kindNames) / sizeof(*kindNames) == kindCount);
struct Model {
    const char* name;
    int world, oid, cid;
    float clearance;
    Kind kind = Kind::Transport;
    int body = 0;
};
inline constexpr Model models[] = {
    {"Boat",          15,  93589, 0x53, 180},
    {"Biplane",       15,  95691, 0x52, 350, Kind::Transport, 95867},
    {"RC car",        23,  38546, 0x55, 110},
    {"RC helicopter", kDebugChopperWorld, kDebugChopperUsa, CID_SO, 80, Kind::Transport, kDebugChopperBody},
    {"Wooden crate",  15,  18103, 0x6f, 60, Kind::Containers},
    {"Tool chest",    15, 100715, 0x6f, 80, Kind::Containers},
    {"Mug",           15, 104724, 0x6f, 30, Kind::Kitchenware},
    {"Street lamp",   15, 106629, CID_ALO, 70, Kind::Lighting},
    {"Rock",          23,  26376, 0x6f, 40, Kind::Nature},
    {"Vase",          23,  73984, 0x6f, 40, Kind::Decorations},
    {"Lantern",       23,  84109, CID_ALO, 70, Kind::Lighting},
    {"Banner pole",   23,  77634, CID_ALO, 180, Kind::Signs},
    {"Cart",          23,  69350, CID_ALO, 140, Kind::Transport},
    {"Fishing boat",  23,  87858, CID_ALO, 220, Kind::Transport},
    {"Barrel",        15,  19264, 0x6f, 105, Kind::Containers},
    {"Bench",         15, 110278, 0x6f, 165, Kind::Furniture},
    {"Cafe table",    15, 110229, 0x6f, 145, Kind::Furniture},
    {"Chair",         15,  59021, 0x6f, 85, Kind::Furniture},
    {"Potted plant",  15, 103063, 0x6f, 85, Kind::Nature},
    {"Firewood",      15, 110253, 0x6f, 85, Kind::Nature},
    {"Sofa",          15, 104878, 0x6f, 200, Kind::Furniture},
    {"Scarecrow",     15,  95023, 0x6f, 160, Kind::Decorations},
    {"Headstone",     23,  78188, 0x6f, 115, Kind::Street},
    {"Wooden fence",  23,  78208, 0x6f, 300, Kind::Street},
    {"Dragon statue", 23,  73864, CID_ALO, 350, Kind::Decorations},
    {"Sandwich board", 3, 155689, 0x6f, 90, Kind::Signs},
    {"Market cart",    3, 156150, 0x6f, 250, Kind::Transport},
    {"Chimney pipe",   3, 155249, 0x6f, 160, Kind::Structures},
    {"Planter",        3, 137526, 0x6f, 160, Kind::Nature},
    {"Antenna",        3,   5322, 0x6f, 120, Kind::Tools},
    {"Bottle",         8, 121980, 0x6f, 35, Kind::Kitchenware},
    {"Metal fence",    8, 124591, 0x6f, 300, Kind::Street},
    {"Fence post",    35,  30536, 0x6f, 35, Kind::Street},
    {"Pot",           31,  59187, 0x6f, 80, Kind::Kitchenware},
    {"Stool",         31,  44616, 0x6f, 60, Kind::Furniture},
    {"Tent",          31,  43885, 0x6f, 330, Kind::Structures},
    {"Warning sign",  31,  45499, 0x6f, 70, Kind::Signs},
    {"Keg rack",      31,  60697, 0x6f, 195, Kind::Furniture},
    {"Apartment door",        3, 137899, CID_ALO, 230, Kind::Doors},
    {"Divan",                 3, 137530, 0x6f, 200, Kind::Furniture},
    {"Police boat",           3, 150895, CID_ALO, 630, Kind::Transport},
    {"Police helicopter",     3, 140455, CID_ALO, 630, Kind::Transport},
    {"Valve",                 3, 158277, CID_ALO, 160, Kind::Tools},
    {"Keypad",                3, 159280, CID_ALO, 50, Kind::Tools},
    {"Ornate door",           3, 157848, CID_ALO, 250, Kind::Doors},
    {"Double apartment door", 3, 157849, CID_ALO, 360, Kind::Doors},
    {"Coffee roaster",        3, 137980, 0x6f, 260, Kind::Kitchenware},
    {"Venetian tree",         3, 153703, CID_ALO, 235, Kind::Nature},
    {"Round chimney",         3, 154592, 0x6f, 110, Kind::Structures},
    {"Opera doors",           3, 139550, CID_ALO, 390, Kind::Doors},
    {"Covered table",         3, 122240, 0x6f, 250, Kind::Furniture},
    {"Steering wheel",        3, 157548, 0x6f, 100, Kind::Tools},
    {"Skylight",              3, 156482, CID_ALO, 250, Kind::Structures},
    {"Cellar doors",          3, 139695, CID_ALO, 270, Kind::Doors},
    {"Tall chimney",          3, 154510, 0x6f, 260, Kind::Structures},
    {"Coffee display",        5, 148262, 0x6f, 340, Kind::Kitchenware},
    {"Coffee station",        5, 137914, 0x6f, 460, Kind::Kitchenware},
    {"Tablecloth",            5,  73950, 0x6f, 170, Kind::Decorations},
    {"Blueprint",             5, 148711, CID_ALO, 70, Kind::Decorations},
    {"Tar pipe",              6, 145604, 0x6f, 140, Kind::Structures},
    {"Cupid fountain",        6, 142514, 0x6f, 220, Kind::Street},
    {"Iron gate",             6, 140188, CID_ALO, 190, Kind::Doors},
    {"Office desk",           7, 137510, 0x6f, 270, Kind::Furniture},
    {"Glass bottle",          8, 121984, 0x6f, 60, Kind::Kitchenware},
    {"Wind pump",             8, 129513, CID_ALO, 180, Kind::Tools},
    {"Drill cart",            8, 132927, 0x6f, 460, Kind::Transport},
    {"Climbing tree",         8, 132673, CID_ALO, 200, Kind::Nature},
    {"Mine cart",             8, 119017, 0x6f, 230, Kind::Transport},
    {"Bar doors",             8, 120676, CID_ALO, 500, Kind::Doors},
    {"Oil drum",              8, 129474, 0x6f, 110, Kind::Containers},
    {"Cave door",             8, 118947, CID_ALO, 230, Kind::Doors},
    {"Brick chimney",         8, 129688, 0x6f, 230, Kind::Structures},
    {"Log bench",             8, 130720, 0x6f, 250, Kind::Furniture},
    {"Wrecked truck",         8, 121134, CID_ALO, 700, Kind::Transport},
    {"Factory chimney",       8, 129387, 0x6f, 90, Kind::Structures},
    {"Hangar doors",         15,  93661, CID_ALO, 450, Kind::Doors},
    {"Room door",            15, 113260, CID_ALO, 220, Kind::Doors},
    {"Hotel entrance",       15,  93202, CID_ALO, 490, Kind::Doors},
    {"Airship terminal",     15, 115431, CID_ALO, 260, Kind::Structures},
    {"Manhole cover",        15,  93579, CID_ALO, 160, Kind::Street},
    {"Dutch tree",           15, 111646, 0x6f, 300, Kind::Nature},
    {"Haystack",             15, 112085, 0x6f, 410, Kind::Nature},
    {"Stack of cans",        16, 105036, 0x6f, 90, Kind::Kitchenware},
    {"Bar stool",            16, 106690, 0x6f, 90, Kind::Furniture},
    {"Lobby table",          16, 105553, 0x6f, 170, Kind::Furniture},
    {"Hotel chair",          16, 103144, 0x6f, 130, Kind::Furniture},
    {"Luggage cart",         16, 104729, 0x6f, 150, Kind::Transport},
    {"House of cards",       16, 105065, 0x6f, 210, Kind::Decorations},
    {"Dresser",              16, 104801, 0x6f, 210, Kind::Furniture},
    {"Television",           16, 100610, 0x6f, 190, Kind::Decorations},
    {"Mountain door",        23,  68967, CID_ALO, 230, Kind::Doors},
    {"Hollow tree",          23,  83640, CID_ALO, 355, Kind::Nature},
    {"Double doors",         23,  71420, CID_ALO, 490, Kind::Doors},
    {"Palace doors",         23,  68607, CID_ALO, 510, Kind::Doors},
    {"Crypt",                23,  69323, 0x6f, 650, Kind::Structures},
    {"Firework bundle",      23,  88345, CID_ALO, 80, Kind::Tools},
    {"Van",                  23,  24136, CID_ALO, 420, Kind::Transport},
    {"Bamboo",               23,  80639, 0x6f, 425, Kind::Nature},
    {"Rickshaw",             23,  78121, 0x6f, 260, Kind::Transport},
    {"Temple bell",          23,  68959, CID_ALO, 395, Kind::Decorations},
    {"Powder keg",           23,  89112, CID_ALO, 320, Kind::Containers},
    {"Speed bump",           23,  89372, CID_ALO, 200, Kind::Street},
    {"Chest freezer",        23,  69333, CID_ALO, 400, Kind::Furniture},
    {"Hatch",                23,  69983, CID_ALO, 190, Kind::Doors},
    {"Tall headstone",       23,  78179, 0x6f, 190, Kind::Street},
    {"Square door",          23,  67878, CID_ALO, 240, Kind::Doors},
    {"Wooden post",          23,  73728, 0x6f, 70, Kind::Street},
    {"Gateway arch",         23,  84073, 0x6f, 680, Kind::Structures},
    {"Square table",         24,  76572, 0x6f, 160, Kind::Furniture},
    {"Square chair",         24,  73008, 0x6f, 150, Kind::Furniture},
    {"Pinwheel",             24,  84491, CID_ALO, 160, Kind::Decorations},
    {"Palace window",        28,  76465, 0x6f, 420, Kind::Structures},
    {"Weapon rack",          28,  76517, 0x6f, 300, Kind::Furniture},
    {"Pig statue",           28,  76592, 0x6f, 240, Kind::Decorations},
    {"Hall door",            29,  69969, CID_ALO, 240, Kind::Doors},
    {"Candle",               29,  72975, 0x6f, 120, Kind::Lighting},
    {"Room divider",         29,  73253, 0x6f, 260, Kind::Furniture},
    {"Paper door",           29,  69964, CID_ALO, 440, Kind::Doors},
    {"Banquet table",        29,  72944, 0x6f, 270, Kind::Furniture},
    {"Baboon statue",        29,  74057, 0x6f, 140, Kind::Decorations},
    {"Dragon head",          29,  73904, 0x6f, 170, Kind::Decorations},
    {"Palace fence",         29,  73797, 0x6f, 330, Kind::Street},
    {"Incense bowl",         30,  70909, 0x6f, 180, Kind::Decorations},
    {"Tall vase",            30,  71629, 0x6f, 150, Kind::Decorations},
    {"Plank table",          31,  60624, 0x6f, 230, Kind::Furniture},
    {"Palm tree",            31,  43691, 0x6f, 435, Kind::Nature},
    {"Small cannon",         31,  44912, CID_ALO, 110, Kind::Tools},
    {"Boiler chimney",       31,  59377, 0x6f, 140, Kind::Structures},
    {"Tavern table",         31,  59327, 0x6f, 280, Kind::Furniture},
    {"Fort stone",           31,  58711, 0x6f, 140, Kind::Nature},
    {"Ship cannon",          31,  57020, CID_ALO, 300, Kind::Tools},
    {"Stone spike",          31,  58699, 0x6f, 120, Kind::Nature},
    {"Boiler controls",      31,  59401, 0x6f, 100, Kind::Tools},
    {"Skull door",           31,  50488, CID_ALO, 300, Kind::Doors},
    {"Strongbox",            31,  64817, 0x6f, 140, Kind::Containers},
    {"Eye patch",            31,  50228, CID_ALO, 30, Kind::Decorations},
    {"Pirate hat",           31,  50279, CID_ALO, 70, Kind::Decorations},
    {"Treasure chest",       33,  52774, 0x6f, 150, Kind::Containers},
    {"Tiki torch",           34,  43833, 0x6f, 135, Kind::Lighting},
    {"Track switch",         35,  32065, CID_ALO, 140, Kind::Tools},
    {"Pump",                 35,  30949, CID_ALO, 410, Kind::Tools},
    {"Pebble",               35,  29798, 0x6f, 60, Kind::Nature},
    {"Bush",                 35,  29819, 0x6f, 200, Kind::Nature},
    {"Sea mushroom",         36,  27287, 0x6f, 180, Kind::Nature},
    {"Starfish",             36,  27272, CID_ALO, 260, Kind::Nature},
    {"Money bag",            38,  17076, 0x6f, 120, Kind::Containers}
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
        scenery::state = {};
        scenery::state.serial = world->serial;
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

inline std::vector<Entry> list(SW* world, bool vehicles, int category)
{
    using namespace detail;
    std::vector<Entry> rows;
    if (!sync(world)) return rows;
    for (int i = vehicles ? 0 : FirstProp; i < (vehicles ? FirstProp : total); ++i) {
        const auto& m = models[i];
        if (!vehicles && m.world * kindCount + int(m.kind) != category) continue;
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

// Only copies owned by the menu can use the live transform setters. Existing
// scenery must go through beginEdit and the render-only placement path.
inline bool editable(SW* world, ALO* p)
{
    if (!detail::sync(world) || !p) return false;
    if (scenery::state.editing == p)
        return p->nAdd == scenery::state.start.generation && scenery::safe(p);
    for (int i = detail::FirstProp; i < detail::total; ++i)
        for (auto* copy : detail::state.copies[i])
            if (copy == p) return p->fInWorld && !p->fRemoved && !p->paloParent && PxfPos(p) && PxfRot(p) && PxfObj(p);
    return false;
}

inline int changedCount(SW* world)
{
    return detail::sync(world) ? int(scenery::state.saved.size()) : 0;
}

inline int restoreWorld(SW* world)
{
    if (!detail::sync(world)) return 0;
    const int count = changedCount(world);
    scenery::state = {};
    scenery::state.serial = world->serial;
    return count;
}

inline const std::vector<Nearby>& nearby(SW* world)
{
    static const std::vector<Nearby> empty;
    if (!detail::sync(world) || !detail::available() || driving(world) || pending(world)) return empty;
    auto& s = scenery::state;
    // The menu redraws more than once per paused step. Only walk named
    // decoration groups once, and never search the active world's object pool.
    if (s.cached) return s.rows;
    LO* player = PloPoCurrent(world);
    if (!player || !player->fInWorld) return empty;
    const auto origin = PosLoWorld(player);
    s.rows.clear();
    for (const auto& group : world->awe) {
        const char* name = scenery::label(group);
        if (!name) continue;
        for (auto* object : group.aplo) {
            if (!object || object->Cid() != CID_ALO) continue;
            auto* p = static_cast<ALO*>(object);
            if (!scenery::safe(p) || !FAloDrawn(world,p)) continue;
            const auto it = s.saved.find(p);
            const bool changed = it != s.saved.end() && it->second.generation == p->nAdd;
            const auto pos = changed ? it->second.center : scenery::pivot(p);
            const float distance = glm::distance(origin,pos);
            if (distance <= 5000.f)
                s.rows.push_back({p,p->oid,int(std::round(distance)),changed,name,p->nAdd});
        }
    }
    std::stable_sort(s.rows.begin(),s.rows.end(),[](const Nearby& a, const Nearby& b) {
        return a.distance < b.distance;
    });
    s.cached = true;
    return s.rows;
}

inline bool beginEdit(SW* world, ALO* p)
{
    auto& s = scenery::state;
    if (!detail::sync(world) || !p || s.editing) return false;
    if (editable(world,p)) return true;
    const auto& rows = nearby(world);
    if (std::none_of(rows.begin(),rows.end(),[p](const Nearby& row) {
            return row.prop == p && row.generation == p->nAdd;
        }) ||
        !scenery::safe(p) || !FAloDrawn(world,p)) return false;
    s.editing = p;
    const auto it = s.saved.find(p);
    s.start = it != s.saved.end() && it->second.generation == p->nAdd
        ? it->second : scenery::Pose{p->nAdd,scenery::pivot(p)};
    s.draft = s.start;
    return true;
}

inline glm::vec3 editOrigin(ALO* p)
{
    return scenery::state.editing == p ? scenery::state.start.center : PosAloCenter(p);
}

inline bool moveEdit(ALO* p, const glm::vec3& center, float yaw)
{
    auto& s = scenery::state;
    if (!p || p != s.editing) return false;
    // The caller falls back to live setters only for a spawned copy.
    if (!g_psw || g_psw->serial != s.serial || !editable(g_psw,p) ||
        !std::isfinite(yaw) || !std::isfinite(glm::distance(center,s.start.center))) return true;
    const float c = std::cos(yaw), sn = std::sin(yaw);
    const glm::mat3 turn(c,sn,0,-sn,c,0,0,0,1);
    glm::mat4 delta(turn);
    delta[3] = glm::vec4(center - turn*s.start.center,1.f);
    s.draft.center = center;
    s.draft.delta = delta*s.start.delta;
    return true;
}

inline bool endEdit(SW* world, ALO* p, bool commit)
{
    auto& s = scenery::state;
    if (!p || p != s.editing) return false;
    if (commit && editable(world,p) && s.start.delta != s.draft.delta) {
        if (s.draft.delta == glm::mat4(1.f)) s.saved.erase(p);
        else s.saved[p] = s.draft;
    }
    // Neither cancel nor restore needs to touch a live object.
    s.editing = nullptr;
    s.cached = false;
    return true;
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
    scenery::state.cached = false;
    if (!enabled) {
        if (scenery::state.editing || !scenery::state.saved.empty()) restoreWorld(world);
        if (pending(world) || driving(world)) leave(world);
        if (count(world)) clear(world);
        return nullptr;
    }
    // The SW owns these objects until unload. A removal and subsequent
    // re-addition assigns a new generation even if the pointer is reused.
    std::erase_if(scenery::state.saved, [](const auto& row) {
        return row.first->nAdd != row.second.generation || !scenery::safe(row.first);
    });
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
