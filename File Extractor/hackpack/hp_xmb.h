#pragma once

#include "../../ape-common/xmb.h"

namespace hp {

// Dictionary used by the Hackpack inspection tools (see notes/FORMATS.md).
inline XmbNames& hackpackXmbNames() {
    static XmbNames n = [] {
        XmbNames t;
        static const char* const list =
#include "xmb_names.inc"
            ;
        t.addList(list);
        return t;
    }();
    return n;
}

}  // namespace hp
