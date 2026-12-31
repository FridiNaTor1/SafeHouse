#pragma once

// Speedrunner mode (PC addition; shadownet/speedrun.h): the SafeHouse launcher starts the game with SAFEHOUSE_SPEEDRUN
// = sly3.any / sly3.100 in a fresh temporary user folder. A real-time timer runs from the new game's start (the New
// Game slot chosen, or Start on a title without saves) to the category's end:
//   sly3.any  the final job done: Kaine Island's last job m6_boss (epmenu3.h FFinalJobComplete3: the battle with
//             Dr. M), after which the ending and the credits play
//   sly3.100  the game's percent (NGamePercent3: every episode's jobs and challenges) reaches 100
// then the time goes to ShadowNet's board with the SafeHouse version and platform, unless Debug mode is on, a mod is
// active (mod packages, the Mods folder's loose files, the map editor's play test package) or a cheat code was used;
// the reason is shown instead. PS3 HD textures, texture packs and language / text mods do not count as mods.
// The timer is drawn top right over everything (DrawSpeedrun), in the HUD's font.

#include <cstdint>
#include <string>
#include <vector>

void SpeedrunInit();                            // main: the user folder known
bool FSpeedrun();
void SpeedrunNewGame();                         // frontend.cpp StartGameFromSave: a new game starts
void SpeedrunFrame();                           // each frame (hudwidget.cpp, with the front end)
void DrawSpeedrun(int width, int height);       // game.cpp, after the mods' notices
// the active mods for the leaderboards' rule (ids; empty: none)
std::vector<std::string> AstrModsActive();
