#pragma once
// The HUD's 3D layer: the shared one (ape-common/world/hud3d.h) with the Hackpack's services.
#include "../../world/hud3d.h"

namespace world {

// installs the shared layer with the Hackpack's world, tuning, language and HUD placement option
// sly4Prefabs: the HUD prefabs' own point lights and emitters (Hud3DHost::prefabLights / prefabEmitters): Sly 4's
// data on the engine (the guest missions: Sly 4's executable lights its HUD prefabs so: FX_PS3Controller); the Hackpack: off
void Hud3D_Install(bool sly4Prefabs = false);

}  // namespace world
