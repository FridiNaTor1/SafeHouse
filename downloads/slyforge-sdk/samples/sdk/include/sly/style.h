#pragma once
#ifndef SLY_BEHAVIOR_V2
#include "behavior.h"
#endif

// Ability registration only. Check in.context & SupportsStyle before OR-ing
// DefineStyle into a nonzero registration. Reply once to Appearance at dt=0.
// The host keeps this data for the module lifetime. No code runs during draw.
namespace slyforge::behavior {
inline constexpr auto Appearance = static_cast<Phase>(18);
inline constexpr unsigned SupportsStyle = 256, DefineStyle = 256;
struct IconPoint { signed char x, y; };
struct IconLayer {
    unsigned rgba; // 0xRRGGBBAA
    unsigned char count;
    IconPoint corners[7]; // triangle fan, origin at the centre, +/-36 by +/-34
};
struct TrailStyle {
    unsigned colors[3]; // RGBA, end to start
    float lifeSeconds, startSize, growth, stretch;
    float forwardSpeed, spreadSpeed, verticalSpeed, verticalAcceleration, inheritVelocity;
};
struct StyleResult {
    Header header;
    unsigned count;
    IconLayer layers[20];
    TrailStyle trail; // zero lifetime disables particles
    template<class... Points>
    bool polygon(unsigned rgba, Points... points) {
        static_assert(sizeof...(points) >= 3 && sizeof...(points) <= 7);
        if (count >= 20) return false;
        layers[count++] = {rgba, sizeof...(points), {points...}};
        return true;
    }
};
static_assert(sizeof(IconLayer) == 20 && sizeof(StyleResult) == 460);
}
