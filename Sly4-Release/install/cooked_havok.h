#pragma once

#include "../ape-common/cooked.h"

#include <string>

namespace cane::sly4 {

inline constexpr size_t maxCookedLevelSize = 512u << 20;

struct HavokStats {
    size_t converted = 0, failed = 0, native = 0;
};

bool isCookedLevel(std::string_view member);
// The levels' animations and skeletons in the native form (an install converts them: asset version 3 stores them as
// HKN1 blobs, which this only counts; a big-endian packfile left by a codec fallback is converted here).
HavokStats convertCookedHavok(hp::Cooked& cooked);

}  // namespace cane::sly4
