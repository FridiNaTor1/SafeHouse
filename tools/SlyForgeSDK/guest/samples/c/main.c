#include <sly/sdk.h>

int sly_mod_init(void) {
    unsigned version = 0;
    int status = sly_runtime_get_api_version(&version);
    if (status != SLY_OK) return status;
    if (version != SLY_ABI_VERSION) return SLY_E_UNSUPPORTED;
    static const char message[] = "C guest online";
    return sly_hud_set_message(message, sizeof(message) - 1);
}
void sly_mod_update(float seconds) { (void)seconds; }
void sly_mod_shutdown(void) { sly_hud_set_message(0, 0); }
