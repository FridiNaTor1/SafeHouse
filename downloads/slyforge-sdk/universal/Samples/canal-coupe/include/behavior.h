#pragma once

#define SLY_BEHAVIOR_V2 1
#define SLY_BEHAVIOR_PANEL 1
#define SLY_VEHICLE_APPROACH 1
// Behavior ABI v2 extends v1 with zero-time decision requests. All fields are little-endian 32-bit words. Frame lifetime is
// one synchronous update. No handles, host pointers or implicit global player.
namespace slyforge::behavior {
enum Kind : unsigned { Ability = 1, Vehicle = 2, Jetpack = Ability, Coupe = Vehicle };
enum Phase : unsigned { Reservoir = 1, Thrust = 2, Control = 3, Traction = 4, Impact = 5,
    GuardImpact = 6, WaterContact = 7, Interaction = 8, Placement = 9, Register = 10,
    Eligibility = 12, Activate = 13, Deactivate = 14, Propulsion = 15, Presentation = 16 };
// Register is the first zero-time request. Return zero to refuse activation.
// A slot is only valid in Test World. Ordinary worlds preserve user bindings.
enum Registration : unsigned { AddToMenu = 1, EquipL1 = 2, EquipL2 = 3, EquipR2 = 4 };
enum PlacementFlags : unsigned { Ahead = 1, LeftSide = 2, RightSide = 4 };
enum GadgetContextFlags : unsigned {
    GadgetJumping=1, GadgetStanding=2, GadgetWalking=4, GadgetRunning=8,
    GadgetSneaking=16, GadgetHasOverheatSound=32,
    // Presentation only. slotIndex is zero based.
    ShowPrimaryPercent=64, ShowSecondaryMeter=128
};
enum GadgetActionFlags : unsigned {
    GadgetAllow=1, GadgetBeginJump=2, GadgetFollowCamera=4, GadgetStartSound=8,
    GadgetStopSound=16, GadgetOverheatSound=32, GadgetExhaust=64
};
struct Header { Kind kind; Phase phase; };

struct AbilityFrame {
    Header header;
    union { unsigned active; unsigned testWorld; };
    unsigned grounded, overheated;
    float fuel, heat, capacity;
    // Eligibility, Activate, Deactivate and Propulsion use context and jumpState.
    union { float burnRate; unsigned context; };
    union { float refuelRate; int jumpState; int slotIndex; };
    float heatRate, coolRate;
    float velocityZ, gravityZ, liftAcceleration, maxRiseSpeed;
};
struct AbilityResult {
    Header header;
    union { unsigned overheated; unsigned actions; };
    // Propulsion can request a paired particle emitter behind the actor.
    union { float fuel; float emitterBackCm; };
    union { float heat; float emitterHalfSpanCm; };
    float velocityZ;
};

enum DriverFlags : unsigned { Forward = 1, Reverse = 2, FrontContact = 4,
    Driving = 8, SinkEnabled = 16, FatalEnabled = 32, Parked = 64 };
enum InteractionFlags : unsigned { AllowMenu = 1, AllowDoor = 2, DefineApproach = 4 };
enum InteractionFeatures : unsigned { SupportsApproach = 1 };
struct VehicleFrame {
    Header header;
    union { unsigned flags; unsigned testWorld; };
    int health;
    // Control, WaterContact and Interaction each have their own inputs.
    union { float axis; float depthCm; float doorDistanceCm; float speedKmh; };
    union { float steerGoal; float thresholdCm; float doorHeightCm; int maxHealth; };
    union { float steerMax; int language; unsigned interactionFeatures; }; // MenuLayout uses the active text language.
    float steerScale, maxSpeed, reverseSpeed;
    float velocityX, correctionX, minimum, maximum, accelerationMps2, brakeMps2;
    float impactKmh, thresholdKmh, damagePerKmh;
};
struct VehicleResult {
    Header header;
    union { float drive; float sinkSpeedCm; float clearanceCm; float handleReachCm; };
    union { float steerGoal; float approachSpeed; };
    union { float correctionX; float approachSeconds; };
    union { int damage; int action; };
    union { float recovery; float sinkSeconds; };
};
// Inside Interaction, after granting AllowDoor for a parked vehicle.
// The host still checks the floor and input ownership. Older hosts use
// their default approach without receiving any new action bits.
inline bool setApproach(const VehicleFrame& in, VehicleResult& out,
                        float reachCm, float walkFraction, float timeoutSeconds) {
    if (in.header.phase != Interaction || !(in.flags & Parked) || (in.flags & Driving)
        || !(in.interactionFeatures & SupportsApproach) || !(out.action & AllowDoor)
        || !(reachCm >= 5.f && reachCm <= 150.f && walkFraction >= .1f && walkFraction <= 1.f
          && timeoutSeconds >= .2f && timeoutSeconds <= 5.f)) return false;
    out.action |= DefineApproach;
    out.handleReachCm = reachCm;
    out.approachSpeed = walkFraction;
    out.approachSeconds = timeoutSeconds;
    return true;
}
// Compatibility names for projects authored against the first preview.
using JetpackFrame = AbilityFrame;
using JetpackResult = AbilityResult;
using CoupeFrame = VehicleFrame;
using CoupeResult = VehicleResult;
static_assert(sizeof(unsigned) == 4 && sizeof(float) == 4 && sizeof(int) == 4);
static_assert(sizeof(JetpackFrame) == 64 && sizeof(JetpackResult) == 24);
static_assert(sizeof(CoupeFrame) == 76 && sizeof(CoupeResult) == 28);
}

#ifdef __wasm32__
extern "C" {
__attribute__((import_module("sly"), import_name("sly_mod_read_frame")))
int sly_mod_read_frame(void* dst, unsigned bytes);
__attribute__((import_module("sly"), import_name("sly_mod_submit_frame")))
int sly_mod_submit_frame(const void* src, unsigned bytes);
}
#endif
