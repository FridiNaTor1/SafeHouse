#pragma once
#ifndef SLY_BEHAVIOR_V2
#include "behavior.h"
#endif

namespace slyforge::behavior {
// Optional behavior.2 extension. Only request DefineMotion on an accepted
// registration when supportsMotion is true. MotionProfile is a zero-time
// request before activation. Zero-initialize fields belonging to the other role.
inline constexpr auto MotionProfile = static_cast<Phase>(19);
inline constexpr unsigned SupportsMotion = 512, DefineMotion = 512;
inline bool supportsMotion(const AbilityFrame& in) {
    return in.header.phase == Register && (in.context & SupportsMotion);
}
inline bool supportsMotion(const VehicleFrame& in) {
    // At Register this word holds features. On older runtimes it is zero.
    return in.header.phase == Register && (in.health & SupportsMotion);
}
struct MotionResult {
    Header header;
    // Ability, only while GadgetFollowCamera is active. Vertical dead zone
    // endpoints [-250,0] and [0,350] cm, follow time [0.04,0.8] seconds.
    float lowerCm, upperCm, followSeconds;
    // Vehicle, relative to project camera. Delta [-30,30] degrees and
    // multiplier [0.75,1.5]. Final pitch [0,30], distance [0.8,1.7].
    float pitchDeltaDegrees, distanceMultiplier;
    // Full-stroke durations [0.15,1.5] seconds. Fraction [0.25,1] of the
    // model's authored hinge arc. A reversal continues from the current angle.
    float openSeconds, closeSeconds, swing;
};
static_assert(sizeof(MotionResult) == 40);
}
