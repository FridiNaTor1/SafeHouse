// Shared Sly 3 vehicle host. Resolve a registered package by ID and execute
// approved guest actions against the active world. Keep per-vehicle policy in
// the project's WASM module and retain the original v1 playtest path.
#include "vehicle_host.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "activate.h"
#include "actor.h"
#include "aipassword3.h"
#include "binoc3.h"
#include "bsp.h"
#include "clock.h"
#include "cm.h"
#include "dance.h"
#include "disc.h"
#include "frontend.h"
#include "game/scptgame3.h"
#include "game/sly3.h"
#include "game/treasuremap3.h"
#include "gauge3.h"
#include "hudwidget.h"
#include "joy.h"
#include "menu.h"
#include "mod_test_world.h"
#include "mod_vehicle_appearance.h"
#include "mod_vehicle_driver.h"
#include "mod_vehicle_headlights.h"
#include "mod_vehicle_menu.h"
#include "mod_vehicle_ragdoll.h"
#include "mod_vehicle_scale.h"
#include "pcloader.h"
#include "pcinput.h"
#include "player3.h"
#include "po.h"
#include "shop.h"
#include "skipcut.h"
#include "so.h"
#include "sound.h"
#include "step.h"
#include "sw.h"
#include "transition.h"
#include "vehicle.h"
#include "worldaccess.h"
#include "xfphys.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "debugmenu.h"
#include "modloader.h"
#include "runtime/behavior_bridge.h"
#include "runtime/dispatch_status.h"
#include "runtime/spatial_api.h"
#include "runtime/vehicle_api.h"
#include "mod_test_object.h"
#include "splitscreen3.h"
#include <cstring>
#include <map>
#include "region.h"
extern int g_iframeHarness; // Set before UpdateSw for each simulation step.
#endif

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>

namespace sly3
{
namespace
{
// Defaults preserve original packages that predate the optional Interaction fields.
struct Approach {
    float reachCm = 43.f, speed = .55f, seconds = 2.f;
};
struct SpawnPlaytest
{
    ModVehicleSpawnSource source;
    ModVehicleSpawnSize size;
    int sourceRecord = -1;
    uint32_t worldSerial = 0;
    LO* car = nullptr;
    LO* previous = nullptr;
    LO* approaching = nullptr;
    glm::vec3 boardingPosition{0};
    Approach approach;
    float doorUntil = 0;
    float sinkUntil = 0;
    float sinkSpeed = 0;
    bool doorAllowed = false;
    float parkingNoticeUntil = 0;
    bool exiting = false;
    bool playingExit = false;
    bool walkingToDoor = false;
    bool pending = false;
    bool failed = false;
#ifdef SLY_RUNTIME_BEHAVIOR
    std::optional<GuestDriveControls> controls;
    unsigned controlFrame = 0;
    bool checkExitClearance = false;
#endif
};

SpawnPlaytest s_spawn;
#ifdef SLY_RUNTIME_BEHAVIOR
struct Garage {
    uint32_t serial{};
    // Only the active instance may be in the world. The others are hidden
    // world-owned clones, reused so switching never leaks a clone per click.
    std::map<std::string, std::pair<LO*, ModVehicleSpawnSize>> stored;
};
Garage garage;

bool ActivateVehicle(SW* world, const std::string& id)
{
    if (!world || garage.serial != world->serial || !garage.stored.contains(id)) return false;
    if (s_spawn.source.id == id) return true;
    if (s_spawn.previous || s_spawn.approaching || s_spawn.pending ||
        (s_spawn.car && s_spawn.car->fInWorld)) return false;
    SpawnPlaytest next;
    if (!ReadGuestVehicle(id, next.source)) return false;
    next.sourceRecord = g_disc.IworldFromName(next.source.world);
    if (next.sourceRecord <= 0) return false;
    next.worldSerial = world->serial;
    auto& [car, size] = garage.stored.at(id);
    next.car = car;
    next.size = size;
    if (auto old = garage.stored.find(s_spawn.source.id); old != garage.stored.end())
        old->second = {s_spawn.car, s_spawn.size};
    s_spawn = std::move(next);
    return true;
}

namespace behavior = slyforge::behavior;
bool UsesGuestInteraction()
{
    return s_spawn.source.addon && behavior::Scope::extended(behavior::Vehicle, s_spawn.source.id);
}
#endif
constexpr float kDoorReach = 145.0f;
constexpr float kDoorHeight = 155.0f;

const char* VehicleInputBlockReason(SW* world, LO* player, bool checkRecovery = true)
{
    if (g_transition.fPending || g_transition.wipes != WIPES_Idle || g_fMoviePlaying || FMoviesQueued())
        return "a movie or world transition";
    if (FDialogPlaying(-1)) return "dialogue";
    if (FCutsceneActive() || FDanceActive()) return "a scripted scene";
    if (FPcMenuMode() || FTitleShown() || FMenuShown() || FShopShown() || FGadgetMenuShown()
        || FJobHelpShown() || FNoticeShown3()) return "a game menu";
    if (!(g_grfjoyt & 2) || !player || !player->fInWorld || !FPadHasPlayer3(world) || FPlayerSeatPaused3(0))
        return "the game owns player input";
#ifdef SLY_RUNTIME_BEHAVIOR
    if (checkRecovery && occupant::Player(world) == player) return "driver recovery";
#else
    (void)checkRecovery;
#endif
    if (player == s_spawn.car) return s_spawn.previous ? nullptr : "no on-foot player";
    const auto* actor = PactorFromLo(player);
    if (!actor || actor->nSubDF4 >= 0 || PloPasswordGuard3(player) || PloMapHolder3() == player || NBinocMode3(player) >= 0)
        return "no on-foot player";
    return nullptr;
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool CanDrive(SW* world, const std::string& id)
{
    auto* car = s_spawn.car;
    if (!world || world != g_psw || !car || world->serial != garage.serial ||
        id != s_spawn.source.id || !garage.stored.contains(id) || !UsesGuestInteraction() ||
        !FModVehicleDriverActive(world, car) || s_spawn.failed || s_spawn.pending ||
        s_spawn.approaching || s_spawn.exiting || s_spawn.playingExit || s_spawn.sinkUntil > 0 ||
        FModVehicleEntering(world, car) || !(g_clock.dt > 0) || !g_transition.fWorldDataLoaded ||
        FDebugMenuOpen() || FSkipCutFastForward() || split3::FActive() ||
        FModVehicleMenuOpen() || slyforge::ModLoader::uiModal() || VehicleInputBlockReason(world, car))
        return false;
    const auto* controller = Pvehicle(car);
    const auto* pad = PpadctlOfSo3(car);
    return controller && controller->rc.mode == 1 && NSoHealth3(controller->owner) > 0 &&
        NPoEnabled(car) == 1 && pad && pad->nControl == 1;
}
#endif

bool FloorNear(const SW* world, const glm::vec3& point, glm::vec3& floor, bool requireSupport = false)
{
    if (!world) return false;
    std::vector<SOE*> geometry;
    std::vector<SOE*> waters;
    for (auto* attachment : g_physw.apoxa)
    {
        if (!attachment || point.x < attachment->posMin.x || point.x > attachment->posMax.x
            || point.y < attachment->posMin.y || point.y > attachment->posMax.y) continue;
        for (auto* piece : attachment->apsoe)
        {
            ALO* solid = piece ? piece->palo : nullptr;
            if (!solid || !solid->fInWorld || FLoInParentChain(solid, s_spawn.car) || PactorFromLo(solid)
                || FIsRcCar3(solid)) continue;
            // WATER and PROJECTILE have distinct region-independent class
            // mappings. Never let a water surface act as a solid doorstep.
            if (FCidDerivedFrom(solid->Cid(), S3CID(0x59))) waters.push_back(piece);
            else if (!piece->f48 && !FCidDerivedFrom(solid->Cid(), S3CID(0x4f))) geometry.push_back(piece);
        }
    }
    LSG hit{};
    const auto a = point + glm::vec3(0, 0, 125);
    const auto b = point - glm::vec3(0, 0, 300);
    if (geometry.empty() || !PsoeHitTestLineObjects(0, a, b, geometry, &hit)) return false;
    if (requireSupport && !(hit.t0 > 0 && hit.plane0.z >= .75f)) return false;
    floor = hit.pos0;
    LSG water{};
    const bool flooded = !waters.empty() && PsoeHitTestLineObjects(0, a, b, waters, &water)
        && water.pos0.z > floor.z + 5.0f;
    return !flooded && std::isfinite(floor.z);
}

glm::vec3 DriverDoor(ALO* car)
{
    glm::mat4 mount;
    if (FModVehicleMountTransform(s_spawn.source, car, "driver_entry", mount))
        return glm::vec3(mount[3]);
    return glm::vec3(MatWorldOfAlo(car) * glm::vec4(0, -103.0f, 20.0f, 1));
}

bool AtDriverDoor(LO* player)
{
    if (!player || !player->fInWorld || !PactorFromLo(player)) return false;
#ifdef SLY_RUNTIME_BEHAVIOR
    // Rendering reads the last accepted decision. Only simulation dispatches WASM.
    if (UsesGuestInteraction()) return s_spawn.doorAllowed;
#endif
    const auto door = DriverDoor(static_cast<ALO*>(s_spawn.car));
    const auto delta = door - PosAloCenter(static_cast<ALO*>(player));
    return glm::length(glm::vec2(delta)) <= kDoorReach && std::abs(delta.z) <= kDoorHeight;
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool QueryInteraction(LO* current, const std::string& id, bool& allowMenu, GarageOption& option)
{
    behavior::VehicleFrame input{};
    input.header = {behavior::Vehicle, behavior::Interaction};
    const bool owner = id == s_spawn.source.id;
    if (owner && s_spawn.car && s_spawn.car->fInWorld)
    {
        input.health = NSoHealth3(s_spawn.car);
        auto* body = static_cast<ALO*>(s_spawn.car);
        input.velocityX = VecConvertXfs(nullptr, PxfRot(body), VelAloPos(body)).x;
        if (s_spawn.previous && current == s_spawn.car) input.flags = behavior::Driving;
        else if (!s_spawn.previous && PactorFromLo(current))
        {
            const auto delta = DriverDoor(static_cast<ALO*>(s_spawn.car)) - PosAloCenter(static_cast<ALO*>(current));
            input.flags = behavior::Parked;
            input.interactionFeatures = behavior::SupportsApproach;
            input.doorDistanceCm = glm::length(glm::vec2(delta));
            input.doorHeightCm = std::abs(delta.z);
        }
    }
    behavior::VehicleResult result{};
    if (!behavior::run(id, 0.f, input, result)) return false;
    allowMenu = (result.action & behavior::AllowMenu) != 0;
    if (behavior::Scope::menuEnabled(behavior::Vehicle, id)) {
        input.header.phase = behavior::MenuLayout;
        input.language = LangText();
        if (FModVehicleMenuOpen() && FocusedGuestVehicle() == id) input.flags |= behavior::MenuOpen;
        option.custom = true;
        if (!behavior::Scope::call(id, 0.f, input, option.policy) || !behavior::valid(input, option.policy))
            return false;
        if (owner && !FModVehicleMenuOpen()) ApplyGuestMenu(option.policy);
    }
    if (!owner) return true;
    if (!s_spawn.approaching) {
        s_spawn.approach = (result.action & behavior::DefineApproach)
            ? Approach{result.handleReachCm, result.approachSpeed, result.approachSeconds} : Approach{};
    }
    s_spawn.doorAllowed = (result.action & behavior::AllowDoor) != 0;
    return true;
}

bool PollGarage(LO* current, bool& allowMenu)
{
    // Do not run every installed vehicle in the normal driving path. Query
    // the other owners only while opening or browsing the shared menu.
    constexpr auto chord = BTN_L3 | BTN_R3;
    const bool browse = !s_spawn.previous && !s_spawn.approaching && !s_spawn.pending
        && (FModVehicleMenuOpen() || (g_joy.grfbtn & chord) == chord);
    GarageOption own;
    if (UsesGuestInteraction() && !QueryInteraction(current, s_spawn.source.id, allowMenu, own)) return false;
    if (!browse) return true;
    const bool parked = s_spawn.car && s_spawn.car->fInWorld;
    std::vector<GarageOption> choices;
    for (auto& card : slyforge::ModLoader::vehicleGallery()) {
        if (!garage.stored.contains(card.key)) continue;
        GarageOption item;
        bool allowed = true;
        if (card.key == s_spawn.source.id) {
            item = std::move(own);
            item.parked = parked;
            item.displayName = s_spawn.source.displayName;
            allowed = allowMenu;
        } else {
            ModVehicleSpawnSource source;
            if (!ReadGuestVehicle(card.key, source)) continue;
            item.displayName = source.displayName;
            if (behavior::Scope::extended(behavior::Vehicle, card.key) &&
                !QueryInteraction(current, card.key, allowed, item)) {
                if (card.key == FocusedGuestVehicle()) return false;
                continue;
            }
        }
        if (!allowed || (item.custom && !item.policy.count)) continue;
        item.card = std::move(card);
        choices.push_back(std::move(item));
    }
    if (choices.empty() && !FModVehicleMenuOpen()) {
        // A zero-row policy keeps ownership of the opening chord.
        return true;
    }
    allowMenu = ApplyGuestGarage(std::move(choices), s_spawn.source.id, parked, current);
    return allowMenu;
}
#endif

bool CarAvailable(SW* world)
{
    if (s_spawn.car) return true;
    if (PckwsKeptWorld(s_spawn.sourceRecord) == PCKWS_Failed)
    {
        std::fprintf(stderr, "vehicle spawn: source level %s could not load\n", s_spawn.source.world.c_str());
        s_spawn.failed = true;
        return false;
    }
    if (PckwsKeptWorld(s_spawn.sourceRecord) != PCKWS_Ready) return false;
    LO* base = PloKeptFind(s_spawn.sourceRecord, s_spawn.source.oid, 0x55);
    if (!base || !FIsRcCar3(base))
    {
        std::fprintf(stderr, "vehicle spawn: stock RC prototype %s/%d was not found\n",
            s_spawn.source.world.c_str(), s_spawn.source.oid);
        s_spawn.failed = true;
        return false;
    }
    LO* instance = PloPcCloneIntoWorld(world, base, false);
    if (!instance)
    {
        std::fprintf(stderr, "vehicle spawn: the stock copy or its four tuned wheels could not initialize\n");
        s_spawn.failed = true;
        return false;
    }
    std::string error;
    if (!FApplyModVehicleAuthoredSize(s_spawn.source, instance, s_spawn.size, error)
        || !FModVehicleAppearanceFits(s_spawn.source, instance))
    {
        std::fprintf(stderr, "vehicle spawn: %s\n",
            error.empty() ? "The mesh could not bind to the four scaled wheels" : error.c_str());
        s_spawn.failed = true;
        return false;
    }
    s_spawn.car = instance;
    return true;
}

bool ParkingFootprintClear(const glm::vec3& position, const glm::mat3& rotation, const ModVehicleSpawnSize& size)
{
    const auto& min = size.bodyMin;
    const auto& max = size.bodyMax;
    // Test the settled body, below its spawn height, so tables and walls cannot be hidden by the drop allowance.
    const auto low = position + glm::vec3(0, 0, min.z - 20.0f + std::min(10.0f, .25f * (max.z - min.z)));
    const auto mid = position + glm::vec3(0, 0, .5f * (min.z + max.z) - 20.0f);
    const auto high = position + glm::vec3(0, 0, max.z - 20.0f - std::min(10.0f, .25f * (max.z - min.z)));
    const glm::vec3 ab[] = {
        rotation * glm::vec3(min.x, min.y, 0), rotation * glm::vec3(max.x, min.y, 0),
        rotation * glm::vec3(max.x, max.y, 0), rotation * glm::vec3(min.x, max.y, 0)
    };
    glm::vec3 boundsMin = low + ab[0], boundsMax = high + ab[0];
    for (const auto& corner : ab)
    {
        boundsMin = glm::min(boundsMin, low + corner);
        boundsMax = glm::max(boundsMax, high + corner);
    }
    std::vector<SOE*> obstacles;
    for (auto* attachment : g_physw.apoxa)
    {
        if (!attachment || glm::any(glm::greaterThan(attachment->posMin, boundsMax))
            || glm::any(glm::lessThan(attachment->posMax, boundsMin))) continue;
        for (auto* piece : attachment->apsoe)
        {
            ALO* solid = piece ? piece->palo : nullptr;
            if (solid && solid->fInWorld && !piece->f48 && !FCidDerivedFrom(solid->Cid(), S3CID(0x59))
                && !FCidDerivedFrom(solid->Cid(), S3CID(0x4f)) && !FLoInParentChain(solid, s_spawn.car))
                obstacles.push_back(piece);
        }
    }
    if (obstacles.empty()) return true;
    for (const auto& height : {low, mid, high})
    {
        LSG hit{};
        if (PsoeHitTestLineObjects(0, height + ab[0], height + ab[2], obstacles, &hit)
            || PsoeHitTestLineObjects(0, height + ab[1], height + ab[3], obstacles, &hit)) return false;
        for (size_t edge = 0; edge < 4; ++edge)
            if (PsoeHitTestLineObjects(0, height + ab[edge], height + ab[(edge + 1) % 4], obstacles, &hit))
                return false;
        if (PsoeHitTestLineObjects(0, height + .5f * (ab[0] + ab[1]), height + .5f * (ab[2] + ab[3]), obstacles, &hit)
            || PsoeHitTestLineObjects(0, height + .5f * (ab[0] + ab[3]), height + .5f * (ab[1] + ab[2]), obstacles, &hit))
            return false;
    }
    for (const auto& corner : ab)
    {
        LSG hit{};
        if (PsoeHitTestLineObjects(0, low + .75f * corner, high + .75f * corner, obstacles, &hit)) return false;
    }
    return true;
}

bool FindParkingPosition(const SW* world, const glm::vec3& around, const glm::mat3& rotation, glm::vec3& position,
                         const ModVehicleSpawnSize& size = s_spawn.size, float maxStep = 35.f, float maxSnap = -1.f)
{
    glm::vec3 center;
    const bool exact = maxSnap >= 0;
    if (!FloorNear(world, around, center, exact) || (exact && std::abs(center.z - around.z) > maxSnap)) return false;
    float low = center.z;
    float high = center.z;
    for (const auto& wheel : size.wheelCenters)
    {
        glm::vec3 floor;
        if (!FloorNear(world, around + rotation * glm::vec3(wheel.x, wheel.y, 0), floor, exact)) return false;
        low = std::min(low, floor.z);
        high = std::max(high, floor.z);
    }
    if (high - low > maxStep) return false;
    position = {center.x, center.y, high + size.groundClearance + 20.0f};
    return ParkingFootprintClear(position, rotation, size);
}

bool Park(SW* world, LO* previous, const glm::vec3& position, const glm::mat3& rotation);

#ifdef SLY_RUNTIME_BEHAVIOR
// Use the same collision query when reserving walking space, reaching the
// handle and handing control back on foot. Only the car and driver are exempt.
bool DriverSpaceClear(LO* actor, const glm::vec3& floor, const glm::vec3& center)
{
    namespace geo = slyforge::spatialApi;
    const glm::vec3 bottom = floor + glm::vec3(0, 0, 32);
    const glm::vec3 top = center + glm::vec3(0, 0, 40);
    return geo::entries(bottom, top, 26.f, false, [&](const SOE& part) {
        if (FLoInParentChain(part.palo, s_spawn.car) || FLoInParentChain(part.palo, actor))
            return slyforge::Status::Ok;
        geo::Contact contact{};
        for (const auto& point : {bottom, center, top})
            if (geo::contact(part, point, 26.f, contact)) return slyforge::Status::Conflict;
        return slyforge::Status::Ok;
    }) == slyforge::Status::Ok;
}

bool ParkingDoorClear(SW* world, ALO* player, const glm::vec3& position, const glm::mat3& rotation)
{
    const auto* step = PstepFromLo(player);
    if (!step) return false;
    const auto& size = s_spawn.size;
    const glm::vec3 origin = position - glm::vec3(0, 0, 20);
    const auto start = origin + rotation * size.driverApproach;
    const auto end = origin + rotation * size.driverEntry;
    const float length = glm::length(glm::vec2(end - start));
    if (!std::isfinite(length) || length > 900.f) return false;
    const int count = std::max(1, int(std::ceil(length / 36.f)));
    float previous = origin.z - size.groundClearance;
    for (int i = 0; i <= count; ++i)
    {
        const auto sample = glm::mix(start, end, float(i) / float(count));
        glm::vec3 floor;
        if (!FloorNear(world, sample, floor, true) || std::abs(previous - floor.z) > (i ? 30.f : 50.f)
            || std::abs(sample.z - floor.z) > kDoorHeight ||
            !DriverSpaceClear(player, floor, floor - glm::vec3(0, 0, step->vecBase.z))) return false;
        previous = floor.z;
    }
    return true;
}
#endif

void Spawn(SW* world)
{
    LO* previous = PloPoCurrent(world);
    if (!previous || !previous->fInWorld || !PactorFromLo(previous))
    {
        std::fprintf(stderr, "vehicle spawn: take control of a character before spawning the RC car\n");
        return;
    }
    auto* player = static_cast<ALO*>(previous);
    const glm::mat4 pose = MatWorldOfAlo(player);
    const float yaw = std::atan2(pose[0].y, pose[0].x);
    const glm::mat3 rotation(glm::rotate(glm::mat4(1), yaw, glm::vec3(0, 0, 1)));
    const auto playerPosition = PosAloCenter(player);
    bool ahead = true, toLeft = true, toRight = true;
    float clearance = 115.f;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (UsesGuestInteraction())
    {
        behavior::VehicleFrame input{};
        input.header = {behavior::Vehicle, behavior::Placement};
        behavior::VehicleResult result{};
        if (!behavior::run(s_spawn.source.id, 0.f, input, result) || !result.action) return;
        clearance = result.clearanceCm;
        ahead = (result.action & behavior::Ahead) != 0;
        toLeft = (result.action & behavior::LeftSide) != 0;
        toRight = (result.action & behavior::RightSide) != 0;
    }
#endif
    const float forward = clearance + std::max(0.0f, -s_spawn.size.bodyMin.x);
    const float left = clearance + std::max(0.0f, -s_spawn.size.bodyMin.y);
    const float right = clearance + std::max(0.0f, s_spawn.size.bodyMax.y);
    glm::vec3 position;
    auto trySite = [&](const glm::vec3& site) {
        if (!FindParkingPosition(world, site, rotation, position)) return false;
#ifdef SLY_RUNTIME_BEHAVIOR
        if (s_spawn.size.reserveDoor)
        {
            const bool clear = ParkingDoorClear(world, player, position, rotation);
            if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
                std::printf("vehicle spawn: access %s at %.1f %.1f %.1f\n",
                            clear ? "clear" : "blocked", position.x, position.y, position.z);
            return clear;
        }
#endif
        return true;
    };
    const auto front = playerPosition + forward * rotation[0];
    bool found = ahead && trySite(front);
#ifdef SLY_RUNTIME_BEHAVIOR
    // If the curb blocks the driver's walkway, offset the forward parking
    // site toward the permitted side. Still check wheels and the entire body.
    const float shift = -s_spawn.size.driverEntry.y;
    if (!found && ahead && s_spawn.size.reserveDoor && std::abs(shift) <= 300.f
        && (shift > 0 ? toLeft : toRight))
        found = trySite(front + .5f * shift * rotation[1]) || trySite(front + shift * rotation[1]);
#endif
    if (!found && !(toLeft && trySite(playerPosition + left * rotation[1]))
        && !(toRight && trySite(playerPosition - right * rotation[1])))
    {
        std::fprintf(stderr, "vehicle spawn: no safe solid surface around the player\n");
        s_spawn.parkingNoticeUntil = g_clock.t + 3.0f;
        return;
    }
    Park(world, previous, position, rotation);
}

bool Park(SW* world, LO* previous, const glm::vec3& position, const glm::mat3& rotation)
{
    auto* vehicle = static_cast<ALO*>(s_spawn.car);
    s_spawn.parkingNoticeUntil = 0;
    SetAloRotation(vehicle, rotation);
    SetAloPos(vehicle, position);
    SetAloVelocityTo(vehicle, glm::vec3(0));
    SetAloAngVelocityTo(vehicle, glm::vec3(0));
    AddLo(world, vehicle);
    CheckLoRootNow(world, PloRoot(vehicle));
    if (!vehicle->fInWorld)
    {
        RemoveLo(world, vehicle);
        std::fprintf(stderr, "vehicle spawn: the stock RC car could not enter the world\n");
        return false;
    }
    BeginModVehicleFeedback(world, vehicle, s_spawn.source.feedback);
    std::printf("vehicle spawn: %s parked oid=%d clone=%d at %.1f %.1f %.1f, walking=%d\n",
        s_spawn.source.id.c_str(), vehicle->oid, vehicle->iclone, position.x, position.y, position.z, previous->oid);
    if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
    {
        const auto door = DriverDoor(vehicle);
        std::printf("vehicle spawn: driver door %.1f %.1f %.1f\n", door.x, door.y, door.z);
    }
    return true;
}

void Enter(SW* world, LO* player)
{
    LO* car = s_spawn.car;
    EnablePo(world, car, 1);
    CheckLoRootNow(world, PloRoot(car));
    if (PloPoCurrent(world) != car || NPoEnabled(car) != 1)
    {
        EnablePo(world, player, 1);
        std::fprintf(stderr, "vehicle spawn: the stock RC car could not take control\n");
        return;
    }
    s_spawn.previous = player;
    s_spawn.boardingPosition = PosAloCenter(static_cast<ALO*>(player));
    const bool animated = BeginModVehicleDriver(world, s_spawn.source, car, player);
    RemoveLo(world, player);
    if (!animated) PlayVehicleDoor(world, car, "left_door_hinge", false);
    CutCm(&g_cm);
    std::printf("vehicle spawn: entered oid=%d, driver=%d\n", car->oid, player->oid);
}

void StartDoorReach(SW* world, LO* player)
{
    s_spawn.walkingToDoor = false;
    const float reach = BeginModVehicleDoorReach(world, s_spawn.source, s_spawn.car, player);
    const float wait = std::max(reach, PlayVehicleDoor(world, s_spawn.car, "left_door_hinge", true, reach));
    if (wait <= 0)
    {
        s_spawn.approaching = nullptr;
        Enter(world, player);
        return;
    }
    s_spawn.approaching = player;
    s_spawn.doorUntil = g_clock.t + wait;
}

bool AtHandle(LO* player, const glm::vec3& door)
{
    return glm::length(glm::vec2(door - PosAloCenter(static_cast<ALO*>(player)))) <= s_spawn.approach.reachCm;
}

#ifdef SLY_RUNTIME_BEHAVIOR
float BodyDistance(const ModVehicleSpawnSize& size, const glm::vec3& local)
{
    const glm::vec2 p(local);
    return glm::length(p - glm::clamp(p, glm::vec2(size.bodyMin), glm::vec2(size.bodyMax)));
}

// An explicit seat request needs the authored mounts. Check the doorway
// again at ground contact because the chassis can roll during the animation.
bool AuthoredDoorLanding(SW* world, LO* actor, glm::vec3& landing, float ahead = 0.f)
{
    namespace geo = slyforge::spatialApi;
    auto* car = static_cast<ALO*>(s_spawn.car);
    const auto* step = PstepFromLo(actor);
    glm::mat4 seat, door;
    if (!step || !PxfObj(car) ||
        !FModVehicleMountTransform(s_spawn.source, car, "driver_seat", seat) ||
        !FModVehicleMountTransform(s_spawn.source, car, "driver_entry", door)) return false;
    glm::vec3 entry(door[3]);
    if (!geo::finite(entry) ||
        BodyDistance(s_spawn.size, PosConvertXfs(nullptr, PxfObj(car), entry)) < 22.f) return false;
    if (ahead > 0.f)
    {
        const glm::vec2 motion = glm::vec2(VelXfPoint(PxfObj(car), nullptr, entry)) * ahead;
        const float distance = glm::length(motion);
        if (!std::isfinite(distance)) return false;
        entry += glm::vec3(motion * (50.f / std::max(distance, 50.f)), 0);
    }
    glm::vec3 floor;
    if (!FloorNear(world, entry, floor, true) || std::abs(entry.z - floor.z) > kDoorHeight) return false;
    landing = floor - glm::vec3(0, 0, step->vecBase.z);
    if (!geo::finite(landing)) return false;
    return DriverSpaceClear(actor, floor, landing);
}
#endif

bool RestoreDriver(SW* world, const glm::vec3& position, bool cutCamera = true)
{
    LO* player = s_spawn.previous;
    STEP* step = player ? PstepFromLo(player) : nullptr;
    if (!step) return false;
    AddLo(world, player);
    SetStepPos(step, position);
    EnablePo(world, player, 1);
    CheckLoRootNow(world, PloRoot(player));
    if (PloPoCurrent(world) != player)
    {
        RemoveLo(world, player);
        EnablePo(world, s_spawn.car, 1);
        return false;
    }
    StopModVehicleDriver(world);
    s_spawn.previous = nullptr;
    if (cutCamera) CutCm(&g_cm);
    return true;
}

void CancelExit(SW* world, ALO* car)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    s_spawn.checkExitClearance = false;
#endif
    s_spawn.playingExit = false;
    CancelModVehicleDriverExit(world);
    if (!FModVehicleEntering(world, car)) PlayVehicleDoor(world, car, "left_door_hinge", false);
    if (PloPoCurrent(world) == car)
        if (auto* controller = Pvehicle(car)) SetRcCarMode3(*controller, 1);
}

void Exit(SW* world)
{
    auto* car = static_cast<ALO*>(s_spawn.car);
    LO* player = s_spawn.previous;
    glm::vec3 landing;
    if (!FModVehicleExitPosition(world, car, landing))
    {
        CancelExit(world, car);
        std::fprintf(stderr, "vehicle spawn: no safe exit beside the driver door\n");
        return;
    }
    if (!s_spawn.playingExit)
    {
        const float duration = BeginModVehicleDriverExit(world, landing);
        if (duration > 0)
        {
            s_spawn.playingExit = true;
            s_spawn.exiting = true;
            s_spawn.doorUntil = g_clock.t + duration;
            return;
        }
    }
    // At ground contact inherit the door's horizontal motion, including
    // yaw. Limit it to a running pace on very low-grip or fast vehicles.
    XF* body = PxfObj(car);
    const glm::vec2 travel(body ? VelXfPoint(body, nullptr, landing) : VelAloPos(car));
    const float speed = glm::length(travel);
    glm::vec2 carry(0);
    if (std::isfinite(speed) && speed > 1.f)
    {
        // Step away from the rolling body without teleporting past a wall.
        // Ground contacts resolve this impulse like regular running motion.
        const glm::vec2 outward(landing - PosAloCenter(car));
        carry = travel;
        if (glm::length(outward) > 1.f)
            carry += glm::normalize(outward) * (.35f * speed);
        carry *= 450.f / std::max(450.f, glm::length(carry));
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    ReleaseModVehicleDriver(world, landing, travel, carry);
#endif
    if (!RestoreDriver(world, landing, false))
    {
#ifdef SLY_RUNTIME_BEHAVIOR
        occupant::Clear();
#endif
        CancelExit(world, car);
        std::fprintf(stderr, "vehicle spawn: the original character could not resume control\n");
        return;
    }
    s_spawn.playingExit = false;
#ifdef SLY_RUNTIME_BEHAVIOR
    s_spawn.checkExitClearance = false;
    if (occupant::Player(world) == player) CaptureRecoveringDriverInput(player);
#endif
    SetAloVelocityTo(static_cast<ALO*>(player), glm::vec3(carry, 0));
    if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
        std::printf("vehicle spawn: ground contact at %.1f cm/s, driver %.1f cm/s\n",
            glm::length(glm::vec2(VelAloPos(car))), glm::length(carry));
    PlayVehicleDoor(world, car, "left_door_hinge", false);
    std::printf("vehicle spawn: exited oid=%d, restored=%d, parked=%d\n", car->oid, player->oid, int(car->fInWorld));
}

bool UpdateWater(SW* world)
{
    if (s_spawn.source.waterBehavior == ModVehicleWaterBehavior::Stock) return false;
    auto* car = static_cast<ALO*>(s_spawn.car);
    if (s_spawn.sinkUntil > 0)
    {
        if (g_clock.t >= s_spawn.sinkUntil)
        {
            EndModVehicleFeedback(world, car);
            RemoveLo(world, car);
            s_spawn.sinkUntil = 0;
            std::printf("vehicle spawn: sunk oid=%d, in_world=%d\n", car->oid, int(car->fInWorld));
        }
        else
        {
            glm::vec3 speed = VelAloPos(car);
            speed.z = std::min(speed.z, -s_spawn.sinkSpeed);
            SetAloVelocityTo(car, speed);
        }
        return true;
    }

    float submerged = 0;
    glm::vec3 surface(0);
    ALO* water = PaloQueryWaterContact3(car, submerged, &surface);
    const OXA* bounds = Poxa(car);
    if (!water || !bounds) return false;
    LO* driver = s_spawn.previous;
    const float depth = surface.z - bounds->posMin.z;
    const float threshold = s_spawn.source.waterDepthMetres * 100.0f;
    const bool fatalEnabled = s_spawn.source.waterBehavior == ModVehicleWaterBehavior::SinkWithDriverDeath;
    bool fatal;
    float duration, sinkSpeed;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (UsesGuestInteraction())
    {
        behavior::VehicleFrame input{};
        input.header = {behavior::Vehicle, behavior::WaterContact};
        input.flags = behavior::SinkEnabled;
        if (driver) input.flags |= behavior::Driving;
        if (fatalEnabled) input.flags |= behavior::FatalEnabled;
        input.depthCm = depth;
        input.thresholdCm = threshold;
        behavior::VehicleResult result{};
        if (!behavior::run(s_spawn.source.id, 0.f, input, result)) return true;
        if (!result.action) return false;
        fatal = result.action == 2;
        duration = result.sinkSeconds;
        sinkSpeed = result.sinkSpeedCm;
    }
    else
#endif
    {
        if (depth < threshold) return false;
        fatal = driver && fatalEnabled;
        duration = 1.6f;
        sinkSpeed = 130.0f;
    }
    if (driver && !RestoreDriver(world, fatal ? surface + glm::vec3(0, 0, 3) : s_spawn.boardingPosition))
        return false;

    s_spawn.sinkUntil = g_clock.t + duration;
    s_spawn.sinkSpeed = sinkSpeed;
    s_spawn.exiting = false;
    s_spawn.playingExit = false;
    StopModVehicleDoorReach(world);
    s_spawn.approaching = nullptr;
    s_spawn.walkingToDoor = false;
    ResetModVehicleMenu();
    PlayVehicleDoor(world, car, "left_door_hinge", false);
    if (auto* controller = Pvehicle(car)) SetRcCarMode3(*controller, 0);
    SetAloVelocityTo(car, glm::vec3(0, 0, -sinkSpeed));
    std::printf("vehicle spawn: sinking oid=%d native_water=%d submerged=%.3f driver=%d fatal=%d\n",
        car->oid, water->oid, submerged, driver ? driver->oid : -1, int(fatal));
    if (fatal)
    {
        auto* actor = static_cast<ALO*>(driver);
        CTMSG hit;
        hit.ploSender = water;
        hit.ploReceiver = driver;
        hit.grfFilter = water->U32Field(0, 0x188, 0x2000);
        hit.nState = -10;
        hit.nKill3 = 1;
        hit.pos = PosAloCenter(actor);
        hit.vec = VelAloPos(actor);
        PaloAcceptContact(&hit);
    }
    return true;
}

void Despawn(SW* world)
{
    LO* car = s_spawn.car;
    if (s_spawn.previous || PloPoCurrent(world) == car) return;
    EndModVehicleFeedback(world, car);
    RemoveLo(world, car);
    std::printf("vehicle spawn: %s despawned oid=%d, walking=%d, in_world=%d\n",
        s_spawn.source.id.c_str(), car->oid, PloPoCurrent(world) ? PloPoCurrent(world)->oid : -1, int(car->fInWorld));
}

bool StartVehicleSpawning(SW* world, std::string& error, bool addonOnly)
{
    s_spawn = {};
    ResetModVehicleMenu();
    if (!world) { error = "The vehicle destination world did not load"; return false; }
    if (!FReadModVehicleSpawnSource(s_spawn.source, error, addonOnly)) return false;
    const int record = g_disc.IworldFromName(s_spawn.source.world);
    if (record <= 0) { error = "The stock RC source level is not in this edition"; return false; }
    s_spawn.sourceRecord = record;
    s_spawn.worldSerial = world->serial;
    if (!addonOnly) RequestPcKeptWorld(record);
    std::printf("vehicle spawn: L3+R3 requests the menu for %s; follow the mapped prompt at the door\n", s_spawn.source.id.c_str());
    return true;
}
}

bool StartModVehicleSpawnPlaytest(SW* world, std::string& error) { return StartVehicleSpawning(world, error, false); }
bool StartModVehicleAddon(SW* world, std::string& error) { return StartVehicleSpawning(world, error, true); }

void ResetModVehicleBeforeTransition(SW* world)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    CancelGuestDrive();
    occupant::Clear();
#endif
    if (!world || world->serial != s_spawn.worldSerial) return;
    if (LO* player = s_spawn.previous; player && !RestoreDriver(world, s_spawn.boardingPosition))
    {
        AddLo(world, player);
        if (STEP* step = PstepFromLo(player)) SetStepPos(step, s_spawn.boardingPosition);
        s_spawn.previous = nullptr;
    }
    if (s_spawn.car && s_spawn.car->fInWorld)
    {
        EndModVehicleFeedback(world, s_spawn.car);
        RemoveLo(world, s_spawn.car);
    }
    StopModVehicleDriver(world);
    ResetModVehicleMenu();
    s_spawn.approaching = nullptr;
    s_spawn.walkingToDoor = false;
    s_spawn.exiting = false;
    s_spawn.playingExit = false;
    s_spawn.pending = false;
    s_spawn.sinkUntil = 0;
    s_spawn.parkingNoticeUntil = 0;
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool StartGuestVehicle(SW* world, const std::string& id, bool testWorld, std::string& error)
{
    ModVehicleSpawnSource source;
    if (!world || !ReadGuestVehicle(id, source) || g_disc.IworldFromName(source.world) <= 0) {
        error = "The registered vehicle has no valid source in this edition";
        return false;
    }
    if (garage.serial != world->serial || garage.stored.empty()) {
        garage = {};
        garage.serial = world->serial;
        s_spawn = {};
        ResetModVehicleMenu();
    }
    if (!garage.stored.try_emplace(id).second) return false;
    if (garage.stored.size() == 1) {
        if (!ActivateVehicle(world, id)) { garage.stored.erase(id); return false; }
        if (testWorld) RequestPcKeptWorld(s_spawn.sourceRecord);
    }
    std::printf("vehicle spawn: L3+R3 requests the menu for %s; follow the mapped prompt at the door\n", id.c_str());
    return true;
}

void StopGuestVehicle(SW* world, const std::string& id)
{
    garage.stored.erase(id);
    if (FModVehicleMenuOpen() && FocusedGuestVehicle() == id) ResetModVehicleMenu();
    if (s_spawn.source.id != id || !s_spawn.source.addon) return;
    LO* car = world && world->serial == s_spawn.worldSerial ? s_spawn.car : nullptr;
    ResetModVehicleBeforeTransition(world);
    if (car) {
        LO* player = PloPoCurrent(world);
        std::printf("vehicle spawn: %s despawned oid=%d, walking=%d, in_world=%d\n",
                    id.c_str(), car->oid, player ? player->oid : -1, int(car->fInWorld));
    }
    s_spawn = {};
    if (world && world->serial == garage.serial && !garage.stored.empty())
        ActivateVehicle(world, garage.stored.begin()->first);
}
#endif

static void BeginLeaving(SW* world, bool checked = false)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s_spawn.size.reserveDoor && !checked)
    {
        glm::vec3 landing;
        if (!AuthoredDoorLanding(world, s_spawn.previous, landing))
        {
            if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
                std::printf("vehicle spawn: door blocked action=exit\n");
            return;
        }
        checked = true;
    }
#endif
    // Release the pedals. Parked traction starts now, not at the
    // end of the animation or after forcing the chassis to rest.
    if (auto* controller = Pvehicle(s_spawn.car))
    {
        if (controller->rc.mode == 4) return; // Finish the recovery jump first.
#ifdef SLY_RUNTIME_BEHAVIOR
        CancelGuestDrive();
        s_spawn.checkExitClearance = checked;
#endif
        if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
            std::printf("vehicle spawn: exit requested at %.1f cm/s\n",
                glm::length(glm::vec2(VelAloPos(controller->owner))));
        controller->drive = 0.f;
        SetRcCarMode3(*controller, 0);
    }
    const float wait = ModVehicleDoorLeadIn(world, PlayVehicleDoor(world, s_spawn.car, "left_door_hinge", true));
    if (wait <= 0) Exit(world);
    else
    {
        s_spawn.exiting = true;
        s_spawn.doorUntil = g_clock.t + wait;
    }
}

static void BeginBoarding(SW* world, LO* current)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s_spawn.size.reserveDoor)
    {
        glm::vec3 landing;
        if (!AuthoredDoorLanding(world, current, landing))
        {
            if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
                std::printf("vehicle spawn: door blocked action=enter\n");
            return;
        }
    }
#endif
    const auto door = DriverDoor(static_cast<ALO*>(s_spawn.car));
    if (AtHandle(current, door)) StartDoorReach(world, current);
    else
    {
        s_spawn.approaching = current;
        s_spawn.walkingToDoor = true;
        s_spawn.doorUntil = g_clock.t + s_spawn.approach.seconds;
        if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
            std::printf("vehicle spawn: approach reach=%.1f speed=%.2f timeout=%.2f\n",
                s_spawn.approach.reachCm, s_spawn.approach.speed, s_spawn.approach.seconds);
    }
}

#ifdef SLY_RUNTIME_BEHAVIOR
void CancelGuestDrive()
{
    s_spawn.controls.reset();
}

void CancelGuestDrive(const std::string& owner)
{
    if (s_spawn.source.id == owner) CancelGuestDrive();
}

bool RequestGuestDrive(SW* world, const std::string& id, float throttle, float brake, float steer)
{
    if (!(throttle >= -1.f && throttle <= 1.f && brake >= 0.f && brake <= 1.f &&
          steer >= -1.f && steer <= 1.f) || !CanDrive(world, id)) return false;
    // Committed after the current callbacks. The next Control and Traction
    // read the same value. A missed step never replays input after a pause.
    s_spawn.controlFrame = unsigned(g_iframeHarness) + 1;
    s_spawn.controls = GuestDriveControls{throttle, brake, steer};
    return true;
}

std::optional<GuestDriveControls> GuestDriveForVehicle(SW* world, const LO* vehicle)
{
    if (!s_spawn.controls || vehicle != s_spawn.car) return {};
    if (s_spawn.controlFrame != unsigned(g_iframeHarness) || !CanDrive(world, s_spawn.source.id))
        CancelGuestDrive();
    return s_spawn.controls;
}

GuestVehicleSnapshot GuestVehicleState(SW* world, const std::string& id)
{
    if (!world || world->serial!=garage.serial || !garage.stored.contains(id)) return {};
    GuestVehicleSnapshot state{1,0};
    if (s_spawn.source.id!=id || s_spawn.worldSerial!=world->serial) return state;
    if (s_spawn.pending) state.flags|=2;
    if (s_spawn.car && s_spawn.car->fInWorld) {
        state.flags|=4;
        if (s_spawn.previous) state.flags|=8;
        if (s_spawn.approaching || s_spawn.exiting || FModVehicleEntering(world,s_spawn.car) ||
            occupant::Player(world)) state.flags|=16;
        state.speedKmh=.036f*glm::length(glm::vec2(VelAloPos(static_cast<ALO*>(s_spawn.car))));
    }
    return state;
}

// A command can operate on its own garage entry only. Use the same parking,
// door, animation and input checks as the player's normal controls.
bool RequestGuestVehicle(SW* world, const std::string& id, unsigned op)
{
    if (!world || world->serial!=garage.serial || !garage.stored.contains(id) ||
        FModVehicleMenuOpen() || s_spawn.exiting || s_spawn.approaching || s_spawn.pending ||
        s_spawn.sinkUntil>0) return false;
    auto* player=PloPoCurrent(world);
    if (VehicleInputBlockReason(world,player)) return false;
    if (op==41) {
        if (s_spawn.previous || (s_spawn.car && s_spawn.car->fInWorld) || !ActivateVehicle(world,id) ||
            s_spawn.failed) return false;
        if (!s_spawn.car) RequestPcKeptWorld(s_spawn.sourceRecord);
        s_spawn.pending=true;
        return true;
    }
    if (s_spawn.source.id!=id || s_spawn.worldSerial!=world->serial ||
        !s_spawn.car || !s_spawn.car->fInWorld) return false;
    if (op==42 && !s_spawn.previous && player!=s_spawn.car) {
        Despawn(world);
        return true;
    }
    if (op==43 && !s_spawn.previous && AtDriverDoor(player)) {
        BeginBoarding(world,player);
        return true;
    }
    if (op==44 && s_spawn.previous && player==s_spawn.car && s_spawn.doorAllowed &&
        !FModVehicleEntering(world,player)) {
        if (auto* controller=Pvehicle(player); controller && controller->rc.mode==4) return false;
        BeginLeaving(world);
        return true;
    }
    return false;
}

static slyforge::Status GarageConflict(const char* reason)
{
    if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
        std::printf("vehicle request: refused (%s)\n", reason);
    return slyforge::Status::Conflict;
}

static slyforge::Status ParkGuestAt(SW* world, LO* current, const std::string& id,
                                    const slyforge::commands::vehicleApi::Request& request)
{
    using slyforge::Status;
    if (s_spawn.previous || (s_spawn.car && s_spawn.car->fInWorld)) return GarageConflict("garage occupied");
    if (current->paloParent || !PactorFromLo(current)) return GarageConflict("no independent actor");
    auto* player = static_cast<ALO*>(current);
    if (!PxfObj(player)) return GarageConflict("no actor transform");

    ModVehicleSpawnSource source;
    ModVehicleSpawnSize size;
    if (!ReadGuestVehicle(id, source) || !FReadModVehicleAuthoredSize(source, size)) return Status::NotReady;
    const auto& pose = request.pose;
    const auto& setup = request.setup;
    const auto playerPose = MatWorldOfAlo(player);
    const float heading = std::atan2(playerPose[0].y, playerPose[0].x);
    const auto yaw = [](float angle) {
        return glm::mat3(glm::rotate(glm::mat4(1), angle, glm::vec3(0, 0, 1)));
    };
    const auto rotation = yaw(heading + pose.yawRadians);
    const auto center = PosAloCenter(player);
    glm::vec3 anchor;
    if (!std::isfinite(heading) || !slyforge::spatialApi::finite(center) ||
        !FloorNear(world, center, anchor, true)) return GarageConflict("no actor ground");
    const auto target = anchor + yaw(heading) * glm::vec3(pose.forwardCm, pose.leftCm, pose.upCm);

    // The guest may limit placement to a subset of the garage's three
    // directions. Measure clearance against the rotated body, not its origin.
    behavior::VehicleFrame input{};
    input.header = {behavior::Vehicle, behavior::Placement};
    behavior::VehicleResult placement{};
    const auto site = pose.forwardCm >= std::abs(pose.leftCm) ? behavior::Ahead :
                      pose.leftCm > 0 ? behavior::LeftSide : behavior::RightSide;
    if (!behavior::run(id, 0.f, input, placement) || !(placement.action & site))
        return GarageConflict("placement policy");
    if (!(BodyDistance(size, glm::transpose(rotation) * (center - target)) >= placement.clearanceCm))
        return GarageConflict("actor clearance");
    glm::vec3 position;
    if (!FindParkingPosition(world, target, rotation, position, size, setup.maxStepCm, setup.maxSnapCm))
        return GarageConflict("parking surface or footprint");

    // Do not reserve the garage or change the selected owner while a stock
    // prototype loads. A retry resolves the pose against the current actor.
    const int record = g_disc.IworldFromName(source.world);
    if (record <= 0 || !garage.stored.contains(id)) return Status::NotReady;
    if (!(id == s_spawn.source.id ? s_spawn.car : garage.stored.at(id).first) &&
        PckwsKeptWorld(record) != PCKWS_Ready)
    {
        if (PckwsKeptWorld(record) == PCKWS_Failed) return Status::Conflict;
        RequestPcKeptWorld(record);
        return Status::NotReady;
    }
    const auto previous = s_spawn.source.id;
    if (!ActivateVehicle(world, id)) return Status::Conflict;
    if (!CarAvailable(world) || !Park(world, current, position, rotation))
    {
        if (previous != id) ActivateVehicle(world, previous);
        return Status::Conflict;
    }
    return Status::Ok;
}

static slyforge::Status CommitGarageRequest(SW* world, const std::string& id, unsigned op,
                                           const slyforge::commands::vehicleApi::Request& request)
{
    using slyforge::Status;
    LO* current = PloPoCurrent(world);
    if (auto* reason = VehicleInputBlockReason(world, current)) return GarageConflict(reason);
    if (!current || !request.handles.actor || !g_transition.fWorldDataLoaded || !(g_clock.dt > 0) ||
        FDebugMenuOpen() || FSkipCutFastForward() || split3::FActive() || FModVehicleMenuOpen() ||
        slyforge::ModLoader::uiModal() ||
        s_spawn.approaching || s_spawn.exiting || s_spawn.playingExit || s_spawn.pending ||
        s_spawn.sinkUntil > 0) return GarageConflict("controls or transition");
    if (op == 71) return ParkGuestAt(world, current, id, request);
    if (s_spawn.source.id != id || !s_spawn.car || !s_spawn.car->fInWorld ||
        !UsesGuestInteraction() || !s_spawn.doorAllowed || s_spawn.failed) return GarageConflict("door unavailable");
    glm::vec3 landing;
    if (op == 72)
    {
        // Only these playable skeletons have a native driver interaction.
        if (s_spawn.previous || current->paloParent || !AtDriverDoor(current) ||
            (current->Cid() != CID_JT && current->Cid() != CID_MURRAY && current->Cid() != CID_BENTLEY) ||
            !AuthoredDoorLanding(world, current, landing)) return GarageConflict("driver or doorway");
        BeginBoarding(world, current);
        return s_spawn.approaching || s_spawn.previous == current ? Status::Ok : Status::Conflict;
    }
    if (op != 73 || !CanDrive(world, id) || !AuthoredDoorLanding(world, s_spawn.previous, landing))
        return GarageConflict("exit unavailable");
    BeginLeaving(world, true);
    return s_spawn.exiting || !s_spawn.previous ? Status::Ok : Status::Conflict;
}
#endif

void UpdateModVehicleSpawnPlaytest(SW* world)
{
    if (!world) return;
    if (s_spawn.sourceRecord < 0) {
#ifdef SLY_RUNTIME_BEHAVIOR
        // An arena mod does not need a registered car or a donor level.
        if (world->serial != s_spawn.worldSerial) {
            ResetModVehicleMenu();
            s_spawn.worldSerial = world->serial;
        }
        auto* current = PloPoCurrent(world);
        if (!slyforge::ModLoader::uiEnabled() || slyforge::ModLoader::uiModal() ||
            VehicleInputBlockReason(world, current)) {
            if (FModVehicleMenuOpen()) ResetModVehicleMenu();
        } else UpdateStandaloneArenaMenu(current);
#endif
        return;
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s_spawn.controls && (world->serial != s_spawn.worldSerial ||
        s_spawn.controlFrame != unsigned(g_iframeHarness) + 1)) CancelGuestDrive();
#endif
    if (world->serial != s_spawn.worldSerial)
    {
        s_spawn.worldSerial = world->serial;
        s_spawn.car = nullptr;
        s_spawn.previous = nullptr;
        s_spawn.approaching = nullptr;
        s_spawn.walkingToDoor = false;
        s_spawn.exiting = false;
        s_spawn.playingExit = false;
        s_spawn.pending = false;
        s_spawn.sinkUntil = 0;
        s_spawn.parkingNoticeUntil = 0;
        StopModVehicleDriver(world);
        ResetModVehicleMenu();
    }
    if (s_spawn.failed) {
#ifdef SLY_RUNTIME_BEHAVIOR
        // A missing prototype or a bad mesh disables this entry for the
        // current world only. Other approved vehicles remain selectable.
        if (garage.serial == world->serial && garage.stored.contains(s_spawn.source.id)) {
            const auto key = s_spawn.source.id;
            StopGuestVehicle(world, key);
        }
#endif
        return;
    }
    PumpPcKeptWorlds(world);
#ifdef SLY_RUNTIME_BEHAVIOR
    // Recovery belongs to the rider. The empty car may be sinking or being
    // removed by impact feedback, both of which finish this tick early.
    if (auto* rider = occupant::Player(world); rider && rider == PloPoCurrent(world) &&
        !VehicleInputBlockReason(world, rider, false))
    {
        occupant::BeforeStep(world);
        CaptureRecoveringDriverInput(rider);
    }
#endif
    if (s_spawn.car && s_spawn.car->fInWorld && UpdateWater(world)) return;
    if (UpdateModVehicleFeedback(world))
    {
        if (s_spawn.previous)
        {
            auto* car = static_cast<ALO*>(s_spawn.car);
            if (auto* controller = Pvehicle(car)) SetRcCarMode3(*controller, 0);
            SetAloVelocityTo(car, glm::vec3(0));
            SetAloAngVelocityTo(car, glm::vec3(0));
            glm::vec3 floor;
            const auto position = FloorNear(world, DriverDoor(car), floor) ? floor + glm::vec3(0, 0, 20)
                : s_spawn.boardingPosition;
            if (!RestoreDriver(world, position)) return;
        }
        StopModVehicleDoorReach(world);
        s_spawn.approaching = nullptr;
        s_spawn.walkingToDoor = false;
        s_spawn.exiting = false;
        s_spawn.playingExit = false;
        std::printf("vehicle spawn: destroyed oid=%d\n", s_spawn.car->oid);
        Despawn(world);
        return;
    }
    LO* current = PloPoCurrent(world);
    if (const char* reason = VehicleInputBlockReason(world, current))
    {
#ifdef SLY_RUNTIME_BEHAVIOR
        CancelGuestDrive();
#endif
        if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE")
            && (FModVehicleMenuOpen() || s_spawn.pending || (g_joy.grfbtnPressed & (BTN_L3 | BTN_R3))))
            std::printf("vehicle spawn: controls unavailable during %s\n", reason);
        ResetModVehicleMenu();
        s_spawn.pending = false;
        if (s_spawn.approaching)
        {
            StopModVehicleDoorReach(world);
            PlayVehicleDoor(world, s_spawn.car, "left_door_hinge", false);
            s_spawn.approaching = nullptr;
            s_spawn.walkingToDoor = false;
        }
        return;
    }
    bool allowMenu = true;
    s_spawn.doorAllowed = true;
#ifdef SLY_RUNTIME_BEHAVIOR
    const bool guest = garage.serial == world->serial && garage.stored.contains(s_spawn.source.id);
    if (guest)
    {
        s_spawn.doorAllowed = !UsesGuestInteraction();
        slyforge::DispatchStatus interaction;
        if (!PollGarage(current, allowMenu))
        {
            if (interaction.deferred() && FModVehicleMenuOpen()) DeferGuestMenu(current);
            else ResetModVehicleMenu();
            return;
        }
        if (!allowMenu && FModVehicleMenuOpen()) ResetModVehicleMenu();
    }
#endif
    if (allowMenu && !s_spawn.previous && !s_spawn.approaching)
    {
        const auto& name = s_spawn.source.displayName.empty() ? s_spawn.source.id : s_spawn.source.displayName;
        const bool wasOpen = FModVehicleMenuOpen();
        const auto choice = UpdateModVehicleMenu(name, s_spawn.car && s_spawn.car->fInWorld, current);
        if (choice == ModVehicleMenuChoice::Despawn) { Despawn(world); return; }
        if (choice == ModVehicleMenuChoice::Spawn)
        {
#ifdef SLY_RUNTIME_BEHAVIOR
            if (guest && !ActivateVehicle(world, std::string(FocusedGuestVehicle()))) return;
#endif
            if (!s_spawn.car) RequestPcKeptWorld(s_spawn.sourceRecord);
            s_spawn.pending = true;
        }
        if (FModVehicleMenuOpen() || (wasOpen && choice == ModVehicleMenuChoice::None)) return;
    }
    if (s_spawn.pending && CarAvailable(world))
    {
        s_spawn.pending = false;
        Spawn(world);
    }
    if (!s_spawn.car || !s_spawn.car->fInWorld) return;
    if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE") && FModVehicleDoorPressed()
        && current && PactorFromLo(current))
    {
        const auto door = DriverDoor(static_cast<ALO*>(s_spawn.car));
        const auto position = PosAloCenter(static_cast<ALO*>(current));
        std::printf("vehicle spawn: door input at %.1f %.1f %.1f, door %.1f %.1f %.1f, near=%d\n",
            position.x, position.y, position.z, door.x, door.y, door.z, int(AtDriverDoor(current)));
    }
    if (s_spawn.approaching)
    {
        const bool stillAtDoor = current == s_spawn.approaching && AtDriverDoor(current);
        if (stillAtDoor && s_spawn.walkingToDoor)
        {
            const auto door = DriverDoor(static_cast<ALO*>(s_spawn.car));
            if (AtHandle(current, door))
            {
                StartDoorReach(world, current);
                return;
            }
            glm::vec3 floor;
            if (g_clock.t < s_spawn.doorUntil && FloorNear(world, door, floor))
            {
                const float position[] = {floor.x, floor.y, floor.z};
                if (ActorWalkToward3(current, position, s_spawn.approach.speed, false)) return;
            }
            s_spawn.walkingToDoor = false;
        }
        else if (stillAtDoor && g_clock.t < s_spawn.doorUntil) return;
        else if (stillAtDoor)
        {
            StopModVehicleDoorReach(world);
            Enter(world, current);
        }
        else
        {
            StopModVehicleDoorReach(world);
            PlayVehicleDoor(world, s_spawn.car, "left_door_hinge", false);
            s_spawn.walkingToDoor = false;
        }
        s_spawn.approaching = nullptr;
        return;
    }
    if (s_spawn.exiting)
    {
#ifdef SLY_RUNTIME_BEHAVIOR
        // A wall may move into the opening as the car coasts. Only look as
        // far as the remaining animation, and recheck the actual landing
        // at handoff regardless of this short anticipation.
        if (s_spawn.playingExit && s_spawn.checkExitClearance &&
            s_spawn.source.drive.ragdollExitKmh.value_or(0.f) > 0.f && g_clock.t < s_spawn.doorUntil)
        {
            glm::vec3 landing;
            if (!AuthoredDoorLanding(world, s_spawn.previous, landing, std::min(.20f, s_spawn.doorUntil - g_clock.t)))
            {
                s_spawn.exiting = false;
                CancelExit(world, static_cast<ALO*>(s_spawn.car));
                std::fprintf(stderr, "vehicle spawn: no safe exit beside the driver door\n");
                return;
            }
        }
#endif
        if (g_clock.t < s_spawn.doorUntil) return;
        s_spawn.exiting = false;
        Exit(world);
        return;
    }
    if (s_spawn.previous && current == s_spawn.car)
    {
        UpdateModVehicleHeadlightInput(world);
        if (FModVehicleEntering(world, current))
        {
            // Possession changes before the actor has reached the seat.
            // Do not queue an accidental second press for the first seated tick.
            if (s_spawn.doorAllowed && FTakeModVehicleDoorPress(current) && std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
                std::printf("vehicle spawn: ignored exit during entry\n");
            return;
        }
        if (s_spawn.doorAllowed && FTakeModVehicleDoorPress(current))
        {
            BeginLeaving(world);
        }
    }
    else if (!s_spawn.previous && AtDriverDoor(current) && FTakeModVehicleDoorPress(current))
    {
        BeginBoarding(world, current);
    }
}

void DrawModVehicleSpawnHint(SW* world)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (world)
        if (const auto* object = slyforge::currentTestObject(world)) {
            object->drawHint();
            return;
        }
#endif
    if (!world || world->serial != s_spawn.worldSerial) return;
    if (s_spawn.sourceRecord < 0 && !FModVehicleMenuOpen()) return;
    LO* player = PloPoCurrent(world);
    if (VehicleInputBlockReason(world, player)) return;
    DrawModVehicleMenu();
    if (s_spawn.sourceRecord < 0) return;
    if (!FModVehicleMenuOpen()) DrawModVehicleFeedback(world);
    if (!FModVehicleMenuOpen() && g_clock.t < s_spawn.parkingNoticeUntil)
    {
        DrawModVehicleParkingFailure();
        return;
    }
    if (FModVehicleMenuOpen() || !s_spawn.car || !s_spawn.car->fInWorld || s_spawn.approaching
        || s_spawn.exiting || s_spawn.sinkUntil > 0 || FModVehicleEntering(world, player)) return;
    const bool driving = s_spawn.previous && player == s_spawn.car;
    if ((driving && s_spawn.doorAllowed) || (!s_spawn.previous && AtDriverDoor(player)))
        DrawModVehicleDoorPrompt(player, driving);
}

const ModVehicleSpawnSource* SpawnSourceForVehicle(const SW* world, const LO* vehicle)
{
    return world && vehicle && world->serial == s_spawn.worldSerial && vehicle == s_spawn.car && vehicle->fInWorld
        ? &s_spawn.source : nullptr;
}

LO* PloModVehicleSpawned(const SW* world)
{
    return SpawnSourceForVehicle(world, s_spawn.car) ? s_spawn.car : nullptr;
}

bool FModVehicleDriverActive(const SW* world, const LO* vehicle)
{
    return SpawnSourceForVehicle(world, vehicle) && s_spawn.previous && PloPoCurrent(const_cast<SW*>(world)) == vehicle;
}

bool FModVehicleParkingBrake(LO* vehicle, LO* other)
{
    if (vehicle != s_spawn.car || !other || !s_spawn.size.reserveDoor ||
        s_spawn.previous || s_spawn.exiting || s_spawn.sinkUntil > 0.f ||
        !SpawnSourceForVehicle(g_psw, vehicle) || other != PloPoCurrent(g_psw) ||
        !dynamic_cast<const ACTOR*>(PstepFromLo(other))) return false;
    const auto* actor = Psost(static_cast<ALO*>(other));
    const auto* car = Pvehicle(vehicle);
    if (!actor || actor->cnstrLin.kind != 0 || !(actor->m > 0.f) ||
        !car || !car->rc.on || car->rc.mode != 0 || car->drive != 0.f) return false;

    // Match the solver's sleep tolerances using the velocity before contact.
    // The parking brake must never arrest a moving exit or a falling chassis.
    const auto* state = Psost(static_cast<ALO*>(vehicle));
    if (!state || glm::dot(state->v, state->v) > 25.f || glm::dot(state->w, state->w) > .0025f) return false;
    int grounded = 0;
    for (const auto& wheel : car->wheels)
        if (BestVehicleContact(wheel) && ++grounded >= 2) return true;
    return false;
}

bool FModVehicleTouchesCoin(const SW* world, LO* vehicle, const glm::vec3& center, float radius)
{
    if (!FModVehicleDriverActive(world, vehicle)) return false;
    XF* frame = PxfObj(static_cast<ALO*>(vehicle));
    if (!frame) return false;

    // Wheel contacts are sensors. Include the space under the chassis down
    // to the road, in the authored vehicle frame (also when reversing).
    const auto& size = s_spawn.size;
    glm::vec3 low = size.bodyMin;
    low.z = std::min(low.z, -size.groundClearance);
    const glm::vec3 local = PosConvertXfs(nullptr, frame, center);
    const glm::vec3 delta = local - glm::clamp(local, low, size.bodyMax);
    return glm::dot(delta, delta) <= radius * radius;
}

LO* PloModVehicleDriver(const SW* world)
{
    return FModVehicleDriverActive(world, s_spawn.car) ? s_spawn.previous : nullptr;
}

bool FModVehicleExitPosition(SW* world, LO* vehicle, glm::vec3& center)
{
    if (!FModVehicleDriverActive(world, vehicle)) return false;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s_spawn.checkExitClearance) return AuthoredDoorLanding(world, s_spawn.previous, center);
#endif
    const auto* step = PstepFromLo(s_spawn.previous);
    if (!step || !FloorNear(world, DriverDoor(static_cast<ALO*>(vehicle)), center)) return false;
    // The animation and the first on-foot physics tick share the actor's
    // real floor offset. Spawning below it makes the step spring pop up.
    center.z -= step->vecBase.z;
    return true;
}
}

#ifdef SLY_RUNTIME_BEHAVIOR
namespace slyforge::commands::vehicleApi {
namespace {
uint64_t nextHandle()
{
    // Separate these opaque references from tickets and entity handles.
    static thread_local uint64_t next = 0x5600000000000000ULL;
    return ++next;
}
}

Status Store::read(const std::string& id, Garage& out)
{
    const auto state = sly3::GuestVehicleState(g_psw, id);
    if (!(state.flags & 1) || !behavior::Scope::extended(behavior::Vehicle, id)) return Status::NotReady;
    if (!live.model || worldSerial != g_psw->serial)
    {
        reset();
        worldSerial = g_psw->serial;
        live.model = nextHandle();
    }
    const auto* car = (state.flags & 4) ? sly3::PloModVehicleSpawned(g_psw) : nullptr;
    auto* controlled = PloPoCurrent(g_psw);
    const auto* actor = (state.flags & 8) ? sly3::PloModVehicleDriver(g_psw) :
        controlled && controlled->fInWorld && PactorFromLo(controlled) && !sly3::FModVehicleDriverActive(g_psw, controlled)
            ? controlled : nullptr;
    const auto refresh = [](const LO* object, uint64_t& serial, auto& handle) {
        const auto activation = object ? object->nAdd : 0;
        if (serial != activation)
        {
            serial = activation;
            handle = activation ? nextHandle() : 0;
        }
    };
    refresh(car, vehicleSerial, live.vehicle);
    refresh(actor, actorSerial, live.actor);
    out = live;
    return Status::Ok;
}

Status Store::decode(const std::string& id, uint32_t op, const void* input, uint32_t bytes, Request& out)
{
    namespace wire = sly::vehicle::wire;
    if (!input) return Status::Invalid;
    Request staged{};
    if (auto status = read(id, staged.handles); status != Status::Ok) return status;
    if (op == 71 && bytes == sizeof(wire::Spawn))
    {
        wire::Spawn in{};
        std::memcpy(&in, input, bytes);
        const auto& p = in.pose;
        const auto& s = in.setup;
        if (!(p.forwardCm >= 0 && std::hypot(p.forwardCm, p.leftCm) <= 1200.f &&
              std::abs(p.upCm) <= 125.f && std::abs(p.yawRadians) <= 3.141593f &&
              s.maxSnapCm >= 0 && s.maxSnapCm <= 125.f && s.maxStepCm >= 0 && s.maxStepCm <= 35.f))
            return Status::Invalid;
        if (in.model != live.model) return Status::Stale;
        staged.pose = p;
        staged.setup = s;
    }
    else if (op == 72 && bytes == sizeof(wire::Enter))
    {
        wire::Enter in{};
        std::memcpy(&in, input, bytes);
        if (in.seat != sly::vehicle::Seat::Driver || in.reserved) return Status::Invalid;
        if (!in.vehicle || !in.actor || in.vehicle != live.vehicle || in.actor != live.actor) return Status::Stale;
    }
    else if (op == 73 && bytes == sizeof(wire::Exit))
    {
        wire::Exit in{};
        std::memcpy(&in, input, bytes);
        if (!in.vehicle || !in.actor || in.vehicle != live.vehicle || in.actor != live.actor) return Status::Stale;
    }
    else return Status::Invalid;
    out = staged;
    return Status::Ok;
}

Status Store::commit(const std::string& id, uint32_t op, const Request& in)
{
    Garage now{};
    if (auto status = read(id, now); status != Status::Ok) return status;
    if (in.handles.model != now.model || in.handles.vehicle != now.vehicle || in.handles.actor != now.actor)
        return Status::Stale;
    return sly3::CommitGarageRequest(g_psw, id, op, in);
}
}
#endif
#else
namespace sly3
{
bool StartModVehicleSpawnPlaytest(SW*, std::string& error) { error = "Vehicle spawning is unavailable in this runtime"; return false; }
bool StartModVehicleAddon(SW*, std::string&) { return false; }
void ResetModVehicleBeforeTransition(SW*) {}
void UpdateModVehicleSpawnPlaytest(SW*) {}
void DrawModVehicleSpawnHint(SW*) {}
const ModVehicleSpawnSource* SpawnSourceForVehicle(const SW*, const LO*) { return nullptr; }
LO* PloModVehicleSpawned(const SW*) { return nullptr; }
LO* PloModVehicleDriver(const SW*) { return nullptr; }
bool FModVehicleDriverActive(const SW*, const LO*) { return false; }
bool FModVehicleParkingBrake(LO*, LO*) { return false; }
bool FModVehicleTouchesCoin(const SW*, LO*, const glm::vec3&, float) { return false; }
bool FModVehicleExitPosition(SW*, LO*, glm::vec3&) { return false; }
}
#endif
