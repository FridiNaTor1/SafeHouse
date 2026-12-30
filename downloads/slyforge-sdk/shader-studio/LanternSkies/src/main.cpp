#include <sly/sdk.h>

// Lantern Skies voor Venetië / Venice.
// Wijzig de sf_-waarden in manifest.json of de launcher.
// Edit the sf_ values in manifest.json or in the launcher.
// The game controls screen-space path tracing separately.
// No HUD messages, camera overrides or level edits are needed here.
namespace {
    sly_handle_t lastWorld = 0;
    float nextCheck = 0;
}

int sly_mod_init() {
    unsigned abi = 0;
    const int status = sly::version(abi);
    if (status != SLY_OK) return status;
    if (abi != SLY_ABI_VERSION) return SLY_E_UNSUPPORTED;
    lastWorld = 0;
    nextCheck = 0;
    return SLY_OK;
}

void sly_mod_update(float seconds) {
    // One diagnostic per world in the runtime log. No per-frame rendering calls.
    nextCheck -= seconds;
    if (nextCheck > 0) return;
    nextCheck = 1.f;
    sly_handle_t world = 0;
    if (sly::currentWorld(world) != SLY_OK) {
        lastWorld = 0;
        return;
    }
    if (world && world != lastWorld) {
        lastWorld = world;
        sly::log(SLY_LOG_INFO, "Lantern Skies profile: world ready");
    }
}

void sly_mod_shutdown() {
    lastWorld = 0;
    nextCheck = 0;
}
