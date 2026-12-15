#include <sly/sdk.h>
#include "message.hpp"

// The provider owns its state. We only receive the integer percentage.
static int previous = -1;
int sly_mod_init() { return SLY_OK; }

void sly_mod_update(float) {
    int percent = 0;
    const int status = sly::call("outback-survey-jetpack", 1, 0, percent);
    if (status != SLY_OK || percent < 0 || percent > 100) {
        if (previous >= 0) sly::hud::clear();
        previous = -1;
        return;
    }
    if (previous == percent) return;
    if (show_fuel(percent) == SLY_OK) previous = percent;
}

void sly_mod_shutdown() { sly::hud::clear(); }
