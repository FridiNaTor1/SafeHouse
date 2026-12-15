#include <sly/sdk.h>
#include "message.hpp"

int sly_mod_init() {
    unsigned abi = 0;
    int status = sly::version(abi);
    if (status != SLY_OK) return status;
    if (abi != SLY_ABI_VERSION) return SLY_E_UNSUPPORTED;
    return show_message();
}

void sly_mod_update(float seconds) {}
void sly_mod_shutdown() { sly::hud::clear(); }
