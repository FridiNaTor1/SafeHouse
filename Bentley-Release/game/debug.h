#pragma once
// The PC debug menu's switches that the game code reads (game/debugmenu.cpp; notes/DEBUG.md). Every one is false / 1x
// unless the launcher's Debug mode is on (`<user-dir>/Debug Mode.ini`, the switch Sly 1 / 2 / 3 read): with it off the
// game runs exactly as without the menu. None of them is written to the save; the menu's "[save]" rows write it on
// purpose, through game/save.h.
#include <cstdint>
#include <string>

namespace game::dbg {

bool On();   // Debug mode (Debug Mode.ini, or BENTLEY_DEBUG=1 for tests)

// the minigames' cheats (each minigame reads the ones that fit it)
bool Invincible();       // no damage / no death (System Cracker's ship, Alter Ego's Bentley, Spark Runner's falls: back
                         // on the last ground instead); Spark Runner's job timer stops
bool Autoplay();         // the test autopilots (System Cracker: through the goals; Spark Runner: the ball's route;
                         // Alter Ego: the shooter's), as the BENTLEY_*_AUTOPLAY variables
bool Assist();           // with Autoplay: Spark Runner's and Alter Ego's assists (BENTLEY_SR_AUTOPLAY_ASSIST)
bool Noclip();           // System Cracker's ship / Spark Runner's ball fly through walls (stick, R2 / L2 up / down)
bool UnlockSession();    // every grid stage open for this session (the save untouched)

// the noclip's input this frame (the raw pad: left stick, R2 / L2 or Cross / Circle up / down, R1 fast, L1 slow)
struct NoclipInput {
    float x = 0, y = 0;  // the stick: right, forward (-1..1)
    float up = 0;        // +1 up, -1 down
    float speed = 1;     // x4 fast, x0.25 slow
};
NoclipInput NoclipPad();

// what a minigame tells the menu and the position readout (sc / sr / ae ::Debug_Info: false when it is not running)
struct MinigameInfo {
    std::string level, mode;   // "SystemCrackerA", "Play"
    bool playing = false;      // a stage is being played (Win Now / Refill make sense)
    bool hasPos = false;
    float pos[3] = {0, 0, 0};  // the ship / ball / Bentley (world, y up)
    float health = -1, maxHealth = -1;
    float timeLeft = -1;       // Spark Runner's job timer
    int score = 0;
    // for the touch controls (game/touch.cpp): the stage's special button, 0 none, 1 the Speeder's Laser Loop (held, R2),
    // 2 Alter Ego's Logic Bomb (tapped, R1); its charges (bombs) and power (0..1, the loop's meter); Spark Runner's ball
    // on a rail (a swipe jumps) and its tilt phase (the countdown and play)
    int special = 0, specialCount = -1;
    float specialPower = -1;
    bool grinding = false, tilting = false, countdown = false;
};

}  // namespace game::dbg
