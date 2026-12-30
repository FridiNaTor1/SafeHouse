#include <sly/sdk.h>

// The host reads the approved shader section and applies it before the HUD.
int sly_mod_init() {
    unsigned abi = 0;
    int result = sly::version(abi);
    if (result != SLY_OK) return result;
    if (abi != SLY_ABI_VERSION) return SLY_E_UNSUPPORTED;
    sly::log(SLY_LOG_INFO, "Shader Engine / Choose Shaders in SafeHouse or the F10 menu");
    return SLY_OK;
}
void sly_mod_update(float) {}
void sly_mod_shutdown() {}
