#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

// One private behavior.2 ability per approved package. The selectors identify
// entries in ability.json. They never name files or stock inventory slots.
namespace sly::gadget {
struct Registration {
    char id[73]; // Up to 64 package bytes followed by ":ability".
    char icon[32], textKey[32];
};
struct Handle { unsigned long long value; };
static_assert(sizeof(Registration) == 137 && sizeof(Handle) == 8);

#ifdef __wasm32__
namespace detail {
template<unsigned N> inline bool copySelector(char (&out)[N], const char* text) {
    if (!text || !*text) return false;
    for (unsigned i = 0; i < N; ++i) {
        if (!text[i]) return true;
        out[i] = text[i];
    }
    return false;
}
}

// A successful call queues the registration. Check result on a later update.
inline int registerGadget(const char* id, const char* icon, const char* textKey, Handle& out) {
    Registration request{};
    if (!detail::copySelector(request.id, id) || !detail::copySelector(request.icon, icon) ||
        !detail::copySelector(request.textKey, textKey)) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_command(15, &request, sizeof request, &out, sizeof out);
}
inline int result(Handle handle, int& status) {
    return command::getResult(handle.value, status);
}
inline int inventory(Handle handle, Inventory& out) {
    return sly_mod_command(16, &handle, sizeof handle, &out, sizeof out);
}
#endif
}
