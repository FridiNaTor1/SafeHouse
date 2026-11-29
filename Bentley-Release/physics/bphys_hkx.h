#pragma once
// Bentley's Hackpack physics: the game's Havok physics files (.hkx packfiles / tagfiles, HVKF resources of the cooked
// levels, or the install's native form) -> BodyCinfo lists for bphys::World. Reads Havok files through hp-havok's
// generic reader (File Extractor/hackpack/hp_havok.h) into the native records (hp_hknative_build.h), then the same
// converter as the runtime (bphys_native.cpp); every class the game's 1,329 physics files use is converted. For the
// developer tools: the game itself reads only the native form (bphys_native.h).
#include "bphys_native.h"

namespace bphys {

// false (and *err) when the data is not a Havok file (nor a native blob) or has no hkpPhysicsData
bool loadHkxPhysics(const uint8_t* data, size_t size, HkxPhysics& out, std::string* err = nullptr);

}  // namespace bphys
