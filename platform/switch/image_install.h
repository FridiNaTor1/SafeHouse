#pragma once
// A Switch installation keeps the logical disc image with its system files.
// Sly 3 also reads the converted PC layout from the same directory.
#include "installer.h"
#include "../games.h"

#include <string>

namespace CaneSwitch
{
// The disc image (an .iso or a CHD) installed into `directory`: "" when done, "cancelled", or what went wrong.
std::string InstallDiscImage(cane::GameId game, const std::string& iso, const std::string& directory, const InstallProgress& progress);
// A compatible installation manifest with the expected image or converted Sly 3 data.
bool DiscImageInstalled(cane::GameId game, const std::string& directory);
}  // namespace CaneSwitch
