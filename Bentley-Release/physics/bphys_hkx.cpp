// Bentley's Hackpack physics: Havok physics files -> bphys bodies through the generic reader (see bphys_hkx.h).
#include "bphys_hkx.h"

#include "hp_hknative_build.h"

namespace bphys {

bool loadHkxPhysics(const uint8_t* data, size_t size, HkxPhysics& out, std::string* err) {
    out = HkxPhysics{};
    if (hp::hkn::isNative(data, size)) return loadNativePhysics(data, size, out, err);
    if (!hp::hk::isHkx(data, size)) {
        if (err) *err = "not a Havok file";
        return false;
    }
    hp::hkn::PhysRecords r;
    try {
        r = hp::hkn::physicsRecords(hp::hk::read(hp::Bytes(data, data + size)));
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
    return convertPhysics(r, out, err);
}

}  // namespace bphys
