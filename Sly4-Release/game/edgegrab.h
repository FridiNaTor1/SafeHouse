#pragma once

#include "bphys.h"
#include "bytes.h"

#include <map>
#include <span>
#include <vector>

namespace cane::sly4 {

struct EdgeContact {
    bphys::BodyId body = bphys::kNoBody;
    bphys::Vec3 point, tangent, forward;  // body-local anchor and orientation
};

class EdgeGrabGeometry {
public:
    // The GBED leaf belongs to the HVKD in the same HVKF. A placed copy of a
    // body shares its shape and uses the same edge records in its own frame.
    void Load(const hp::Bytes& native, std::span<const uint8_t> edges,
              const std::vector<bphys::BodyCinfo>& bodies);
    bool Find(const bphys::World& world, const bphys::CapsuleShape& capsule,
              const bphys::Transform& from, const bphys::Vec3& delta, float tolerance,
              int tagMode, float supportRadius, float normalYCosMax, EdgeContact& result) const;

private:
    struct Face {
        uint32_t key;
        unsigned mask;
        std::array<uint32_t, 3> adjacent;
    };
    struct Surface {
        std::vector<Face> faces;
        bool tagged = false, ignored = false;
    };
    std::map<bphys::ShapeRef, Surface, std::owner_less<>> m_surfaces;
};

}  // namespace cane::sly4
