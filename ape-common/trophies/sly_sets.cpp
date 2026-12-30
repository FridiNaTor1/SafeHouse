// The trophy sets of Sly 1, 2 and 3 that this program carries (cmake/trophies.cmake embeds them from assets/trophies).
#include "sly_trophies.h"

#include "trophy_sets.h"

namespace cane::trophies {

#define CANE_TROPHY_SET(n)                                                                                       \
    if (game == "sly" #n)                                                                                        \
        return {reinterpret_cast<const char*>(cane_trophies_sly##n##_json), sizeof cane_trophies_sly##n##_json,  \
                cane_trophies_sly##n##_png, sizeof cane_trophies_sly##n##_png};
Set SetOf(const std::string& game) {
#ifdef CANE_HAVE_SLY1
    CANE_TROPHY_SET(1)
#endif
#ifdef CANE_HAVE_SLY2
    CANE_TROPHY_SET(2)
#endif
#ifdef CANE_HAVE_SLY3
    CANE_TROPHY_SET(3)
#endif
    return {};
}

}  // namespace cane::trophies
