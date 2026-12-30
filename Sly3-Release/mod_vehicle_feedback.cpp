#include "mod_vehicle_feedback.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "breakable.h"
#include "brx.h"
#include "clock.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/panel_draw.h"
#include "vehicle_host.h"
#include "../tools/SlyForgeSDK/guest/include/sly/vehicle.h"
#endif
#include "cm.h"
#include "game/sly3.h"
#include "guard.h"
#include "hud.h"
#include "po.h"
#include "screenrt.h"
#include "so.h"
#include "sw.h"
#include "vehicle.h"
#include "xfphys.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace sly3
{
namespace
{
constexpr float kUnitsPerSecondToKmh = 3.6f / 100.0f; // Native vehicle geometry is in centimetres.
constexpr float kImpactRecovery = 0.30f;
constexpr uint32_t kTruckRamContact = 0x200; // The stock truck's physical ram contact kind.
constexpr uint32_t kBodyStrike = 0x20000; // Native body-on-body contact, also used by JOBHIT.
constexpr uint32_t kDamagingGuardContact = 0x3A; // Damage, hit, knockout or stagger. Flinch-only contacts are excluded.

struct VehicleImpact
{
    float speedKmh = 0;
    int otherOid = -1;
};

struct VehicleFeedback
{
    const SW* world = nullptr;
    uint32_t serial = 0;
    ALO* car = nullptr;
    ModVehicleFeedbackSettings options;
    VehicleImpact impact;
    float nextImpact = 0;
    struct ActorContact
    {
        ALO* actor;
        int oid;
        float speedKmh;
        uint32_t kind;
        glm::vec3 point, direction;
    };
    std::vector<ActorContact> guardContacts, propContacts;
    bool coasting = false;
    struct Deflection
    {
        int oid;
        std::uintptr_t identity;
        glm::vec3 origin, direction;
        float speed, start, duration;
    };
    std::vector<Deflection> deflections;
};

VehicleFeedback feedback;

bool SameWorld(const SW* world)
{
    return world && world == feedback.world && world->serial == feedback.serial;
}

float SpeedKmh(ALO* car)
{
    const auto velocity = VelAloPos(car);
    const float speed = std::hypot(velocity.x, velocity.y) * kUnitsPerSecondToKmh;
    return std::isfinite(speed) ? speed : 0.0f;
}

bool TraceVehicleFeedback()
{
    static const bool trace = std::getenv("SLY3_VEHICLE_FEEDBACK_TRACE") != nullptr;
    return trace;
}

void RecordContact(std::vector<VehicleFeedback::ActorContact>& contacts, const VehicleFeedback::ActorContact& hit)
{
    // A convex hull can contribute several contact points for one object.
    const auto tracked = std::find_if(contacts.begin(), contacts.end(),
        [&](const auto& previous) { return previous.actor == hit.actor; });
    if (tracked == contacts.end()) contacts.push_back(hit);
    else if (tracked->speedKmh < hit.speedKmh) *tracked = hit;
}

ALO* FindContactActor(SW* world, const VehicleFeedback::ActorContact& contact)
{
    const auto& objects = AploOfOid(world, contact.oid);
    if (std::find(objects.begin(), objects.end(), contact.actor) == objects.end() || !contact.actor->fInWorld) return nullptr;
    return contact.actor;
}

bool DeliverContact(ALO* car, const VehicleFeedback::ActorContact& contact, int damage)
{
    CTMSG hit{};
    hit.ploSender = car;
    hit.ploReceiver = contact.actor;
    hit.grfFilter = contact.kind;
    hit.nState = damage;
    hit.pos = contact.point;
    hit.vec = contact.direction;
    return PaloAcceptContact(&hit) == contact.actor;
}

bool DriverOrCoasting(SW* world, ALO* car)
{
    return PloPoCurrent(world) == car || feedback.coasting;
}

void ApplyPropContacts(SW* world, ALO* car)
{
    // Never run an object's script while the physics solver is walking its
    // contacts. The native breakable receiver owns trigger classes, hit count,
    // debris, task events and drops, including refusal of a scripted hit.
    auto contacts = std::exchange(feedback.propContacts, {});
    for (const auto& contact : contacts)
    {
        if (!SameWorld(world) || feedback.car != car || !DriverOrCoasting(world, car)) break;
        auto* prop = FindContactActor(world, contact);
        if (!prop || !FBreakableIntact(prop) || !(GrfAloXpBytes(prop, contact.kind) & 2)) continue;
        if (DeliverContact(car, contact, 1) && TraceVehicleFeedback())
            std::printf("vehicle breakable hit: t %.3f prop %d contact %.2f km/h\n",
                        g_clock.t, contact.oid, contact.speedKmh);
    }
}

// Native step friction brakes a guard to rest in roughly a tenth of a second.
// Spread the sideways impulse over the contact interval while still using the
// solver for every displacement. A wall always wins and the timer cannot be
// refreshed by a succession of points from the same bumper.
void FinishPatrolDeflections(SW* world)
{
    auto done = [&](const VehicleFeedback::Deflection& hit) {
        const float u = (g_clock.t - hit.start) / hit.duration;
        if (!(u >= 0.f && u < 1.f)) return true;
        const auto& group = AploOfOid(world, hit.oid);
        const auto found = std::find_if(group.begin(), group.end(), [&](LO* actor) {
            return reinterpret_cast<std::uintptr_t>(actor) == hit.identity;
        });
        if (found == group.end() || (*found)->Cid() != CID_GUARD || !(*found)->fInWorld) return true;
        auto* actor = static_cast<ALO*>(*found);
        auto* guard = PguardFromLo(actor);
        if (!guard || guard->n33C <= 0 || actor->paloParent || FAloStill(actor)
            || FGuardBusy76(guard) || FGuardState(guard, 7)) return true;
        if (glm::length(PosAloCenter(actor) - hit.origin) > 200.f) return true;
        const glm::vec3 velocity = VelAloPos(actor);
        const float old = glm::dot(velocity, hit.direction);
        if (!std::isfinite(old)) return true;
        const float target = hit.speed * (1.f - glm::smoothstep(.52f, 1.f, u));
        const float delta = std::clamp(target - old, 0.f, 650.f * std::min(1.f, 18.f * g_clock.dt));
        if (delta > 0.f) SetAloVelocityTo(actor, velocity + delta * hit.direction);
        return false;
    };
    auto& slides = feedback.deflections;
    slides.erase(std::remove_if(slides.begin(), slides.end(), done), slides.end());
}

// A push is a bounded change of horizontal velocity, not an attack. Preserve
// the native vertical velocity, guard task, health, drops and scripted actors.
void PushPatrol(ALO* car, GUARD* guard, const VehicleFeedback::ActorContact& contact)
{
    auto* actor = contact.actor;
    if (actor->Cid() != CID_GUARD || actor->paloParent || FAloStill(actor)
        || FGuardBusy76(guard) || FGuardState(guard, 7)) return;
    const auto identity = reinterpret_cast<std::uintptr_t>(actor);
    if (std::any_of(feedback.deflections.begin(), feedback.deflections.end(),
                    [&](const auto& live) { return live.identity == identity; })) return;
    glm::vec3 away(contact.direction.x, contact.direction.y, 0.f);
    const float length = glm::length(away);
    if (!(length > 0.01f) || !std::isfinite(length)) return;
    away /= length;
    // Let the patrol slide around the nearer side of the bumper. A straight
    // shove would leave the guard directly in the path of the next wheel.
    const glm::vec3 across(-away.y, away.x, 0.f);
    const float side = glm::dot(PosAloCenter(actor) - PosAloCenter(car), across);
    away = .6f * away + std::copysign(.8f, side) * across;
    const auto velocity = VelAloPos(actor);
    const float old = glm::dot(velocity, away);
    if (!std::isfinite(old)) return;
    const int health = guard->n33C;
    const float target = std::min(550.f, .60f * contact.speedKmh / kUnitsPerSecondToKmh);
    const float delta = std::clamp(target - old, 0.f, 650.f);
    if (delta > 0.f) SetAloVelocityTo(actor, velocity + delta * away);
    const auto slide = .28f * away + std::copysign(.74f, side) * across;
    if (feedback.deflections.size() < 8)
        feedback.deflections.push_back({contact.oid, identity, PosAloCenter(actor), glm::normalize(slide),
                                         target, float(g_clock.t), .12f + target * .00043f});
    if (TraceVehicleFeedback())
        std::printf("vehicle guard push: t %.3f guard %d actor %p speed %.2f km/h hp %d -> %d planar %.2f -> %.2f car %d\n",
                    g_clock.t, contact.oid, static_cast<void*>(actor), contact.speedKmh, health, guard->n33C,
                    old, glm::dot(VelAloPos(actor), away), NSoHealth3(car));
}

void ApplyGuardContacts(SW* world, ALO* car)
{
    auto contacts = std::exchange(feedback.guardContacts, {});
    if (!DriverOrCoasting(world, car)) return;
#ifdef SLY_RUNTIME_BEHAVIOR
    // Reserve room in the per-step call budget for water, impact, interactions
    // and driving. Never carry contact pointers into a later simulation step.
    constexpr size_t maxGuestHits = 2;
    if (const auto* mod = SpawnSourceForVehicle(world, car);
        !feedback.options.pushGuards && contacts.size() > maxGuestHits && mod && mod->addon &&
        slyforge::behavior::Scope::extended(slyforge::behavior::Vehicle, mod->id))
    {
        std::stable_sort(contacts.begin(), contacts.end(), [](const auto& a, const auto& b) {
            return a.speedKmh > b.speedKmh;
        });
        contacts.resize(maxGuestHits);
    }
#endif
    for (const auto& contact : contacts)
    {
        if (!SameWorld(world) || feedback.car != car || !DriverOrCoasting(world, car)) break;
        auto* guard = PguardFromLo(FindContactActor(world, contact));
        if (!guard || guard->n33C <= 0) continue;
        if (feedback.options.pushGuards)
        {
            PushPatrol(car, guard, contact);
            continue;
        }
        const int before = guard->n33C;
        int damage;
#ifdef SLY_RUNTIME_BEHAVIOR
        namespace behavior = slyforge::behavior;
        if (const auto* mod = SpawnSourceForVehicle(world, car);
            mod && mod->addon && behavior::Scope::extended(behavior::Vehicle, mod->id))
        {
            behavior::VehicleFrame input{};
            input.header = {behavior::Vehicle, behavior::GuardImpact};
            input.flags = behavior::Driving;
            if (contact.actor->Cid() == CID_GUARD)
                input.flags |= behavior::vehicle::CanKnockOut;
            input.health = before;
            input.impactKmh = contact.speedKmh;
            input.thresholdKmh = feedback.options.guardImpactThresholdKmh;
            input.damagePerKmh = feedback.options.guardImpactDamagePerKmh;
            behavior::VehicleResult result{};
            if (!behavior::run(mod->id, 0.f, input, result)) return;
            damage = result.damage;
        }
        else
#endif
            damage = static_cast<int>(std::lround(std::min(float(before),
                (contact.speedKmh - feedback.options.guardImpactThresholdKmh) * feedback.options.guardImpactDamagePerKmh)));
        if (damage <= 0) continue;

        if (!DeliverContact(car, contact, damage) || !SameWorld(world) || feedback.car != car) continue;
        const auto* current = PguardFromLo(FindContactActor(world, contact));
        if (!current || current->n33C >= before) continue;
        // Only a successful game hit can launch a guard. Keep task events,
        // animation, drops and despawn in the normal knockout job.
        if (current->n33C == 0 && contact.actor->Cid() == CID_GUARD)
        {
            const float length = std::hypot(contact.direction.x, contact.direction.y);
            if (length > 1.f && std::isfinite(length))
            {
                const float speed = std::min(contact.speedKmh / kUnitsPerSecondToKmh, 1150.f);
                const float factor = speed * .88f / length;
                SetAloVelocityTo(contact.actor, {contact.direction.x * factor, contact.direction.y * factor,
                                                200.f + speed * .30f});
            }
        }
        if (TraceVehicleFeedback())
        {
            const auto v = VelAloPos(contact.actor);
            std::printf("vehicle guard impact: car %d guard %d contact %.2f km/h hp %d -> %d\n",
                        car->oid, contact.oid, contact.speedKmh, before, current->n33C);
            std::printf("vehicle guard reaction: t %.3f guard %d actor %p hp %d -> %d result %s velocity %.2f %.2f %.2f\n",
                        g_clock.t, contact.oid, static_cast<void*>(contact.actor), before, current->n33C,
                        current->n33C == 0 ? "ko" : "hit", v.x, v.y, v.z);
        }
    }
}
}

void BeginModVehicleFeedback(const SW* world, ALO* car, const ModVehicleFeedbackSettings& settings)
{
    if (!world || !car || !FIsRcCar3(car)) return;
    if (SameWorld(world) && car == feedback.car)
    {
        feedback.impact = {};
        feedback.guardContacts.clear();
        feedback.propContacts.clear();
        return;
    }
    feedback = {world, world->serial, car, settings};
    // The native SO getter reads max HP at 0x170 and SetSoHealth3 clamps current HP to that limit.
    car->SetField(0, 0x170, static_cast<uint32_t>(settings.maximum));
    SetSoHealth3(car, settings.maximum);
}

void EndModVehicleFeedback(const SW* world, const LO* car)
{
    if (SameWorld(world) && car == feedback.car) feedback = {};
}

bool FModVehicleDeflectsPatrol(const ALO* car, const LO* other)
{
    return feedback.car == car && feedback.options.pushGuards && other && other->Cid() == CID_GUARD
        && SameWorld(g_psw) && DriverOrCoasting(g_psw, feedback.car);
}

void ObserveModVehicleImpact(ALO* car, const XP& contact, int carSide)
{
    if (feedback.car != car || carSide < 0 || carSide > 1) return;
    const bool bodyDamage = g_clock.t >= feedback.nextImpact && feedback.options.impactDamagePerKmh > 0;
    const bool guardDamage = feedback.options.guardImpactDamagePerKmh > 0;
    const auto& own = contact.axpd[carSide];
    const auto& other = contact.axpd[1 - carSide];
    if (!own.psoe || !other.psoe || own.psoe->f48 || other.psoe->f48 || !other.paloRoot || other.paloRoot == car) return;
    // Projectiles use the game's hit response. Counting their travel speed as
    // a road collision could destroy a stationary vehicle at full health.
    if (FIsLoDerivedFrom(other.paloRoot, 0x59)) return;
    const glm::vec3 normal = carSide == 0 ? contact.normal : -contact.normal;
    const auto carVelocity = VelXfPoint(own.pxf, nullptr, own.pos);
    const auto relative = carVelocity - VelXfPoint(other.pxf, nullptr, other.pos);
    const float impactKmh = -glm::dot(relative, normal) * kUnitsPerSecondToKmh;
    if (!std::isfinite(impactKmh)) return;
    // Choose the strongest qualifying wall impact, not the strongest contact
    // followed by a filter. A crate and its backing wall can touch on one tick.
    const auto travel = VelAloPos(car);
    const float approach = -(travel.x * normal.x + travel.y * normal.y) * kUnitsPerSecondToKmh;
    float chassisKmh = impactKmh;
    if (bodyDamage && feedback.options.hardImpactsOnly)
    {
        const auto soft = [](ALO* actor) {
            // Classify even a prop already broken earlier this frame.
            return actor && (FLoGuard(actor) || FCidDerivedFrom(actor->Cid(), S3CID(0x62)));
        };
        const bool hard = std::fabs(normal.z) < .7f && std::isfinite(approach)
            && !soft(other.paloRoot) && !soft(other.palo) && FAloStill(other.paloRoot);
        chassisKmh = hard ? std::min(impactKmh, approach) : 0.f;
        if (TraceVehicleFeedback() && impactKmh > feedback.options.impactThresholdKmh)
            std::printf("vehicle chassis: t %.3f oid %d cid %d relative %.2f approach %.2f nz %.3f hard %d effective %.2f\n",
                        g_clock.t, other.paloRoot->oid, int(other.paloRoot->Cid()), impactKmh, approach,
                        normal.z, hard, chassisKmh);
    }
    if (bodyDamage && chassisKmh > std::max(feedback.options.impactThresholdKmh, feedback.impact.speedKmh))
        feedback.impact = {chassisKmh, other.paloRoot->oid};

    // Ram only a contacted breakable, never a nearby object, floor landing
    // or a stationary car pushed by another actor. Use the chassis threshold
    // independently of the car's own health loss and recovery cooldown.
    const float carClosingKmh = -glm::dot(carVelocity, normal) * kUnitsPerSecondToKmh;
    const float closingKmh = std::min(impactKmh, carClosingKmh);
    if (closingKmh > feedback.options.impactThresholdKmh && std::fabs(normal.z) < 0.7f &&
        DriverOrCoasting(g_psw, car))
    {
        auto* prop = FBreakableIntact(other.paloRoot) ? other.paloRoot : other.palo;
        if (prop && FBreakableIntact(prop))
        {
            if (approach > feedback.options.impactThresholdKmh)
                RecordContact(feedback.propContacts, {prop, prop->oid, std::min(closingKmh, approach),
                              kTruckRamContact, other.pos, carVelocity});
            return;
        }
    }
    if (!guardDamage && !feedback.options.pushGuards) return;
    auto* guard = other.paloRoot;
    if (!PguardFromLo(guard)) guard = other.palo;
    if (!PguardFromLo(guard)) return;
    uint32_t kind = kTruckRamContact;
    // Patrol guards in Venice flag the truck sensor as flinch-only. Resolve a
    // real chassis collision through their authored body-strike row instead.
    // Do not change immunities, scripted characters or the stock truck.
    if (guard->Cid() == CID_GUARD && GrfAloXpBytes(guard, kind) == 4) kind = kBodyStrike;
    const auto flags = GrfAloXpBytes(guard, kind);
    if (TraceVehicleFeedback())
        std::printf("vehicle guard contact: t %.3f guard %d actor %p driving %d closing %.2f relative %.2f threshold %.2f flags 0x%X\n",
                    g_clock.t, guard->oid, static_cast<void*>(guard), PloPoCurrent(g_psw) == car, carClosingKmh, impactKmh,
                    feedback.options.guardImpactThresholdKmh, flags);
    if (feedback.options.pushGuards)
    {
        if (guard->Cid() != CID_GUARD || !(flags & (kDamagingGuardContact | 4)) ||
            !DriverOrCoasting(g_psw, car) || !(std::fabs(normal.z) < .7f) || !std::isfinite(approach)) return;
        const float shoveKmh = std::min(closingKmh, approach);
        if (shoveKmh > feedback.options.guardImpactThresholdKmh)
            RecordContact(feedback.guardContacts, {guard, guard->oid, shoveKmh, kind, other.pos, -normal});
        return;
    }
    if (closingKmh <= feedback.options.guardImpactThresholdKmh || !(flags & kDamagingGuardContact)
        || PloPoCurrent(g_psw) != car) return;
    RecordContact(feedback.guardContacts, {guard, guard->oid, closingKmh, kind, other.pos, carVelocity});
}

bool UpdateModVehicleFeedback(SW* world)
{
    if (!SameWorld(world))
    {
        feedback = {};
        return false;
    }
    auto* car = feedback.car;
    if (!car || !car->fInWorld) return false;
    const auto impact = feedback.impact;
    feedback.impact = {};
    if (NSoHealth3(car) <= 0)
    {
        feedback.guardContacts.clear();
        feedback.propContacts.clear();
        return true;
    }
    // Retain already queued impacts through the step that stops a free-running
    // chassis. Never enable ram logic on a parked car bumped by a pedestrian.
    if (!DriverOrCoasting(world, car))
    {
        feedback.deflections.clear();
        feedback.guardContacts.clear();
        feedback.propContacts.clear();
        return false;
    }
    if (!feedback.propContacts.empty()) ApplyPropContacts(world, car);
    if (!SameWorld(world) || feedback.car != car || !car->fInWorld) return false;
    if (!feedback.deflections.empty()) FinishPatrolDeflections(world);
    if (!feedback.guardContacts.empty()) ApplyGuardContacts(world, car);
    if (!SameWorld(world) || feedback.car != car || !car->fInWorld) return false;
    feedback.coasting = feedback.options.hardImpactsOnly && SpeedKmh(car) > 1.f;
    const int health = NSoHealth3(car);
    if (health <= 0) return true;
    if (impact.speedKmh <= feedback.options.impactThresholdKmh) return false;
    float recovery = kImpactRecovery;
    int damage;
#ifdef SLY_RUNTIME_BEHAVIOR
    namespace behavior = slyforge::behavior;
    behavior::VehicleFrame input{};
    input.header = {behavior::Vehicle, behavior::Impact};
    input.health = health;
    input.impactKmh = impact.speedKmh;
    input.thresholdKmh = feedback.options.impactThresholdKmh;
    input.damagePerKmh = feedback.options.impactDamagePerKmh;
    behavior::VehicleResult result{};
    if (const auto* mod = SpawnSourceForVehicle(world, car);
        mod && mod->addon && behavior::run(mod->id, g_clock.dt, input, result))
    {
        damage = result.damage;
        recovery = result.recovery;
    }
    else if (mod && mod->addon && behavior::Scope::owns(behavior::Vehicle, mod->id)) return false;
    else
#endif
        damage = static_cast<int>(std::lround(std::min(float(health),
        (impact.speedKmh - feedback.options.impactThresholdKmh) * feedback.options.impactDamagePerKmh)));
    if (damage <= 0) return false;
    SetSoHealth3(car, health - damage);
    feedback.nextImpact = g_clock.t + recovery;
    if (PloPoCurrent(world) == car) JoltCm(&g_cm, 0);
    if (TraceVehicleFeedback())
        std::printf("vehicle impact: car %d other %d contact %.2f km/h damage %d hp %d/%d\n",
                    car->oid, impact.otherOid, impact.speedKmh, damage, NSoHealth3(car), NSoHealthMax3(car));
    return NSoHealth3(car) <= 0;
}

#ifdef SLY_RUNTIME_BEHAVIOR
} // namespace sly3
bool slyforge::driverPanelInput(SW* world, std::string_view key, behavior::VehicleFrame& frame)
{
    using namespace sly3;
    auto* car = feedback.car;
    if (!SameWorld(world) || !car || !car->fInWorld || PloPoCurrent(world) != car) return false;
    const auto* source = SpawnSourceForVehicle(world, car);
    if (!source || source->id != key) return false;
    frame.header = {behavior::Vehicle, behavior::Presentation};
    frame.flags = behavior::Driving;
    frame.health = NSoHealth3(car);
    frame.maxHealth = NSoHealthMax3(car);
    frame.speedKmh = std::min(SpeedKmh(car), 9999.0f);
    return frame.maxHealth > 0 && frame.health >= 0;
}
namespace sly3 {
#endif

void DrawModVehicleFeedback(SW* world)
{
    if (!SameWorld(world) || !feedback.car || !feedback.car->fInWorld || PloPoCurrent(world) != feedback.car) return;
    const auto* font = PfontHud();
    if (!font) return;
    auto* car = feedback.car;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (const auto* source = SpawnSourceForVehicle(world, car);
        source && slyforge::drawPanel(slyforge::behavior::Vehicle, source->id, *font)) return;
#endif
    const int health = NSoHealth3(car), maximum = NSoHealthMax3(car);
    if (maximum <= 0) return;
    const float fraction = std::clamp(float(health) / float(maximum), 0.0f, 1.0f);
    const int speed = static_cast<int>(std::lround(std::min(SpeedKmh(car), 9999.0f)));
    char speedText[20], healthText[24];
    std::snprintf(speedText, sizeof(speedText), "%d km/h", speed);
    std::snprintf(healthText, sizeof(healthText), "%d/%d HP", health, maximum);
    constexpr float x = 444, y = 385, width = 144, height = 45, depth = 600000;
    g_hud.FillScreenRect(x, y, x + width, y + height, glm::vec4(18, 19, 32, 215), depth / 16777216.0f);
    g_hud.FillScreenRect(x + 9, y + 35, x + width - 9, y + 39, glm::vec4(53, 58, 87, 190), (depth + 1) / 16777216.0f);
    if (fraction > 0)
    {
        const auto color = fraction > 0.25f ? glm::vec4(122, 200, 153, 200) : glm::vec4(235, 118, 94, 210);
        g_hud.FillScreenRect(x + 9, y + 35, x + 9 + (width - 18) * fraction, y + 39, color, (depth + 2) / 16777216.0f);
    }
    const auto drawValue = [font](const char* text, float line, float size)
    {
        g_hud.DrawTextBox(*font, nullptr, text, (x + 9 - 320) * 1.1f, (y + line - 224) * 1.1f,
            size, 1, 1, 0, 0, 0, 0, glm::vec4(238, 230, 255, 0), glm::vec4(1), glm::vec4(0), depth + 100, false);
    };
    drawValue(speedText, 2, 15);
    drawValue(healthText, 19, 11);
}
}
#else
namespace sly3
{
void BeginModVehicleFeedback(const SW*, ALO*, const ModVehicleFeedbackSettings&) {}
void EndModVehicleFeedback(const SW*, const LO*) {}
bool FModVehicleDeflectsPatrol(const ALO*, const LO*) { return false; }
void ObserveModVehicleImpact(ALO*, const XP&, int) {}
bool UpdateModVehicleFeedback(SW*) { return false; }
void DrawModVehicleFeedback(SW*) {}
}
#endif
