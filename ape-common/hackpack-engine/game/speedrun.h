#pragma once
// Speedrunner mode in Bentley's Hackpack (game/speedrun.cpp, shadownet/speedrun.h).
#include <string>

namespace game::speedrun {
void Init(const std::string& userDir);   // Game_Init: the launcher's SAFEHOUSE_SPEEDRUN / <user-dir>/speedrun.txt
bool Active();
void NewGameStarted();                   // the main menu's New Game: the timer starts
void Frame(float dt);                    // the end triggers, the submission's result
void Draw();                             // the timer, top right, over everything
} // namespace game::speedrun
