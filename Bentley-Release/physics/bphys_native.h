#pragma once
// Bentley's Hackpack physics: the install's native physics records (File Extractor/hackpack/hp_hknative.h, install
// codec 7: what the game's hkpPhysicsData hold, as flat tables) -> BodyCinfo lists for bphys::World. The runtime's
// path (no Havok parsing); bphys_hkx.h (the generic Havok reader, for the dev tools) goes through the same converter.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "bphys.h"

namespace hp::hkn {
struct PhysRecords;
}

namespace bphys {

struct HkxPhysics {
    bool hasWorldCinfo = false;
    WorldCinfo world;         // the file's hkpWorldCinfo (the game builds its own; kept for reference)
    int simulationType = 0;
    std::vector<BodyCinfo> bodies;
    std::vector<std::string> systems;
    std::vector<size_t> bodySystem;  // the system index of each body
};

// a native blob (an HVKD as installed); false (and *err) when it is not one or has no physics records
bool loadNativePhysics(const uint8_t* data, size_t size, HkxPhysics& out, std::string* err = nullptr);
// the records -> bodies (false + "no hkpPhysicsData" when there are none); *err: what was not converted
bool convertPhysics(const hp::hkn::PhysRecords& r, HkxPhysics& out, std::string* err = nullptr);

// Havok's packed max velocities (hkUFloat8) as the data stores them; 127 = the defaults the game's bodies use
float unpackMaxVelocity(int packed);

}  // namespace bphys
