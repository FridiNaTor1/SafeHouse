#pragma once
// Bentley's Hackpack's side of the shared minigames (ape-common/minigames: System Cracker and the arcade): the
// engine layer they are written against (ape/: XMB documents, level definitions, tuning, the clock and pads; the
// director and HUD adapters, sounds, the GUI, the freeze screen, debris, saves, ShadowNet's boards, the debug and leak-check hooks). The
// shared sources include this header by name from the game's include path; Sly 4 has its own (Sly4-Release/game/).
#include "../ape/ape.h"
#include "minigame_types.h"
#if BENTLEY_AGL
#include "agl/headless.h"
#include "../ape/core.h"
#include "../ape/leveldef.h"
#include "../ape/rng.h"
#include "../ape/tune.h"
#include "../middleware/sound.h"
#include "../ui/gui_widget.h"
#include "../world/world.h"
#include "../world/hud3d.h"
#include "freezescreen.h"
#include "director.h"
#include "debris.h"
#include "debugmenu.h"
#include "leakcheck.h"
#include "game.h"
#include "gui.h"
#include "save.h"
#include "cloud.h"
#include "qol.h"
#include "hackpack/hp_install.h"
#endif
