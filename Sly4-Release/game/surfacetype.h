#pragma once
// The collision's surface types: a Havok body's hkpProperty "SurfaceType" (key 0x2cc3f147, read by
// FUN_0074c7b8). The character proxy keeps its nearest support body's value (FUN_0026b670 -> proxy +0x198); an
// entity sound with "use surface data" (FUN_000db348's p7: RPlayFootstep, RPlaySndSFX UseSurfaceData) passes it as
// the sound's local register 1 (FUN_00444630), which the footstep / landing / climb programs switch on (the
// table at 0xad1644: 2 dirt, 3 grass, 5 metal, 7 stone, 13 water, 14 carpet, 16 rope, 20 snow, 22 cable ...).
#include "bphys.h"
#include "bytes.h"

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace cane::sly4 {

class SurfaceTypes {
public:
    // a collision file's bodies (a placed copy of a body shares its shape and so its surface type)
    void Load(const hp::Bytes& native, const std::vector<bphys::BodyCinfo>& bodies);
    // the body's surface type; 0 (none) for a body without the property
    uint8_t Of(const bphys::World& world, bphys::BodyId body) const;
    size_t size() const { return m_byShape.size(); }

private:
    std::map<bphys::ShapeRef, uint8_t, std::owner_less<>> m_byShape;
};

}  // namespace cane::sly4
