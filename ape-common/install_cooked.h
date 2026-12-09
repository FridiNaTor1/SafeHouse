#pragma once
// A cooked level read from the install (install_pack.h) as hp::Cooked, the form the render layer and the world read
// (Bentley-Release/notes/FORMATS.md "Native render data"): the chunk tree from the index (no scan of the bytes), every
// leaf in its stored form (HTEX, HVTX, HIDX, HEDG, HKN1; XMB and codec-6 Havok leaves decoded back to the original
// form, which the readers take), and the textures' and mesh buffers' payloads left out of raw (external: agl reads them
// with Cooked::fetch while it uploads them).
#include "cooked.h"
#include "install_pack.h"

namespace ape {

hp::Cooked NativeCooked(const CookedTree& tree);

}  // namespace ape
