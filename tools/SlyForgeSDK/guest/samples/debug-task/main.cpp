#include <sly/debug.h>

static unsigned ticks;
static int points;
static float stepSeconds;
static bool awarded;

static void award() {
    SLY_DEBUG_BEGIN();
    SLY_DEBUG_POINT(SLY_WATCH(points), SLY_WATCH(awarded));
    ++points;
    awarded = true;
    SLY_DEBUG_POINT(SLY_WATCH(points), SLY_WATCH(awarded));
    SLY_DEBUG_END();
}

int sly_mod_init() { return SLY_OK; }

void sly_mod_update(float seconds) {
    SLY_DEBUG_BEGIN();
    ++ticks;
    points = -3;
    awarded = false;
    stepSeconds = seconds;
    SLY_DEBUG_POINT(SLY_WATCH(ticks), SLY_WATCH(stepSeconds), SLY_WATCH(points));
    SLY_DEBUG_CALL(award());
    SLY_DEBUG_POINT(SLY_WATCH(ticks), SLY_WATCH(points), SLY_WATCH(awarded));
    SLY_DEBUG_END();
}

void sly_mod_shutdown() {}
