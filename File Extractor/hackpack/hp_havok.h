#pragma once

#include "../../ape-common/havok_ps3_2011.h"

namespace hp::hk {

inline const ClassLayout& hackpackClassLayout() { return ps3Havok2011Layout(); }

inline Doc read(const Bytes& b) { return read(b, hackpackClassLayout()); }
inline std::optional<Bytes> packfileSwapped(const Bytes& in) { return packfileSwapped(in, hackpackClassLayout()); }

}  // namespace hp::hk
