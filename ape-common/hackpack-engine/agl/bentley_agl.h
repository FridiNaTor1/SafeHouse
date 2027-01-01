#pragma once

#include "agl/agl.h"

namespace ape { struct ApeLevel; class CookedTree; }

namespace agl {

// the engine's level (ape/leveldef.h ApeLevel: its packs' chunk trees on the install, ape-common/hackpack-engine/agl/ape_level.cpp):
// the first pack's original bytes, rebuilt from the stored blobs
std::vector<uint8_t> CookedBytes(const ape::CookedTree& tree);
std::unique_ptr<Level> LoadLevel(const ape::ApeLevel& level, const LoadOptions& options, std::string* error);

// The viewer mode (Bentley-Release --view-level NAME ...): see RENDER.md "Viewer".
int ViewerMain(int argc, char** argv);

}  // namespace agl
