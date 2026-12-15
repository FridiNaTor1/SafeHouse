#include "mod_vehicle_feedback.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "brx.h"
#include "clock.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/panel_draw.h"
#include "vehicle_host.h"
#include "../tools/SlyForgeSDK/guest/include/sly/vehicle.h"
#endif
#include "cm.h"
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
    struct GuardContact
    {
        ALO* actor;
        int oid;
        float speedKmh;
        uint32_t kind;
        glm::vec3 point, direction;
    };
    std::vector<GuardContact> guardContacts;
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

GUARD* FindContactGuard(SW* world, const VehicleFeedback::GuardContact& contact)
{
    const auto& objects = AploOfOid(world, contact.oid);
    if (std::find(objects.begin(), objects.end(), contact.actor) == objects.end() || !contact.actor->fInWorld) return nullptr;
    return PguardFromLo(contact.actor);
}

void ApplyGuardContacts(SW* world, ALO* car)
{
    auto contacts = std::exchange(feedback.guardContacts, {});
    if (PloPoCurrent(world) != car) return;
#ifdef SLY_RUNTIME_BEHAVIOR
    // Reserve room in the per-step call budget for water, impact, interactions
    // and driving. Never carry contact pointers into a later simulation step.
    constexpr size_t maxGuestHits = 2;
    if (const auto* mod = SpawnSourceForVehicle(world, car);
        contacts.size() > maxGuestHits && mod && mod->addon &&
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
        if (!SameWorld(world) || feedback.car != car || PloPoCurrent(world) != car) break;
        auto* guard = FindContactGuard(world, contact);
        if (!guard || guard->n33C <= 0) continue;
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

        CTMSG hit{};
        hit.ploSender = car;
        hit.ploReceiver = contact.actor;
        hit.grfFilter = contact.kind;
        hit.nState = damage;
        hit.pos = contact.point;
        hit.vec = contact.direction;
        if (PaloAcceptContact(&hit) != contact.actor || !SameWorld(world) || feedback.car != car) continue;
        const auto* current = FindContactGuard(world, contact);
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

void ObserveModVehicleImpact(ALO* car, const XP& contact, int carSide)
{
    if (feedback.car != car || carSide < 0 || carSide > 1) return;
    const bool bodyDamage = g_clock.t >= feedback.nextImpact && feedback.options.impactDamagePerKmh > 0;
    const bool guardDamage = feedback.options.guardImpactDamagePerKmh > 0;
    if (!bodyDamage && !guardDamage) return;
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
    if (bodyDamage && impactKmh > std::max(feedback.options.impactThresholdKmh, feedback.impact.speedKmh))
        feedback.impact = {impactKmh, other.paloRoot->oid};

    if (!guardDamage || !other.palo) return;
    auto* guard = other.paloRoot;
    if (!PguardFromLo(guard)) guard = other.palo;
    if (!PguardFromLo(guard)) return;
    const float carClosingKmh = -glm::dot(carVelocity, normal) * kUnitsPerSecondToKmh;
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
    if (impactKmh <= feedback.options.guardImpactThresholdKmh || carClosingKmh <= feedback.options.guardImpactThresholdKmh
        || !(flags & kDamagingGuardContact)) return;
    const auto tracked = std::find_if(feedback.guardContacts.begin(), feedback.guardContacts.end(),
        [guard](const auto& previous) { return previous.actor == guard; });
    const VehicleFeedback::GuardContact hit{guard, guard->oid, std::min(impactKmh, carClosingKmh), kind, other.pos, carVelocity};
    if (tracked == feedback.guardContacts.end()) feedback.guardContacts.push_back(hit);
    else if (tracked->speedKmh < hit.speedKmh) *tracked = hit;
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
        return true;
    }
    // Keep ordinary contact while parked without charging driving damage for boarding bumps or the following bounce.
    if (PloPoCurrent(world) != car)
    {
        feedback.guardContacts.clear();
        return false;
    }
    if (!feedback.guardContacts.empty()) ApplyGuardContacts(world, car);
    if (!SameWorld(world) || feedback.car != car || !car->fInWorld) return false;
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
void ObserveModVehicleImpact(ALO*, const XP&, int) {}
bool UpdateModVehicleFeedback(SW*) { return false; }
void DrawModVehicleFeedback(SW*) {}
}
#endif
