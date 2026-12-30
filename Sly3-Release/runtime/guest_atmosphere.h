#pragma once

#include "library.h"
#include "../mod_atmosphere_settings.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "game_host.h"
#endif

namespace slyforge::library {

// The renderer reserves resources before guest startup. Discovery has already
// removed other editions and rejected packages without an exact local grant.
inline bool hasGuestAtmosphere() {
    for (const auto& package : enabled)
        if (!package.atmospheres.empty()) return true;
    return false;
}

// As for other atmosphere overrides, the last active owner in load order wins.
// Check every frame so a stopped guest cannot leave a profile behind.
inline const Atmosphere* guestAtmosphere(int record) {
#ifdef SLY_RUNTIME_BEHAVIOR
    for (auto it = enabled.rbegin(); it != enabled.rend(); ++it)
        for (const auto& entry : it->atmospheres)
            if (entry.record == record && entry.profile && GameHost::activePackage(it->id, false))
                return entry.profile.get();
#else
    (void)record;
#endif
    return nullptr;
}
} // namespace slyforge::library
