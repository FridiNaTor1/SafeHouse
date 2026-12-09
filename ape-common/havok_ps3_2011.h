#pragma once

#include "hkx.h"

namespace hp::hk {

// Havok 2011.3 PS3 packfile layout. Callers select it for compatible builds.
inline const ClassLayout& ps3Havok2011Layout() {
    static constexpr ClassDef classes[] = {
#define HKC(n, p, s, f, c) ClassDef{n, p, s, f, c}
#include "havok_ps3_2011_classes.inc"
#undef HKC
    };
    static constexpr MemberDef members[] = {
#define HKM(n, o, t, s, c, a, f) MemberDef{n, o, T_##t, T_##s, c, a, f}
#include "havok_ps3_2011_classes.inc"
#undef HKM
    };
    static const ClassLayout layout(classes, members);
    return layout;
}

}  // namespace hp::hk
