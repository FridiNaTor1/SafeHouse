#pragma once
#define SLY_DASHBOARD_TELEMETRY
#include <sly/sdk.h>

// Method 1 returns the last fuel percentage. A negative result means unavailable.
static int fuelPercent = -1;
SLY_SERVICE(unsigned method, int) {
    return method == 1 ? fuelPercent : -1;
}

static void recordFuel(float fuel, float capacity, bool active) {
    if (!active) { fuelPercent = -1; return; }
    if (!__builtin_isfinite(fuel) || !__builtin_isfinite(capacity) || capacity <= 0) return;
    fuelPercent = fuel <= 0 ? 0 : fuel >= capacity ? 100 : int(fuel / capacity * 100 + 0.5f);
}
