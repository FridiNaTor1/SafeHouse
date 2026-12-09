#pragma once
// The SIXAXIS's motion for Sly 4: the original reads the pad's accelerometer in two places, the QTE minigame's
// shake step (FUN_003d360c: |the channels 0x12..0x14| over the event's threshold, game/qtegame.h) and the safe dial's
// tilt gear (FUN_001e7588: the x of the last 0.25 s's mean reading, game/safe.h). Both go through the Hackpack's shared
// motion input (ape-common/hackpack-engine/game/tilt.h, Spark Runner's): the same choice of source and the same settings
// ([Spark Runner] Tilt Input = Auto / Gyro / Mouse / Stick, the More Settings row "Motion Controls"), so it plays on
//  - a gyro pad (DualShock 4 / DualSense / Switch / Steam Deck ...): its accelerometer, as the SIXAXIS;
//  - any other pad: the left stick (shake: waggle it left-right; tilt: push it);
//  - the keyboard + mouse: the mouse (shake: swipe it left-right quickly; tilt: hold the button and drag).
// Player 1's input (the minigames are player 1's in the original: the pad port of the controlling player).
#include <string>

struct GLFWwindow;
namespace ape { struct PadState; }

namespace cane::sly4::motion {

enum class Source { None, Gyro, Mouse, Stick, Script };

// one frame of player 1's input: the pad (accelerometer, stick, scripted SIXAXIS), whether a real gamepad is his (else
// the keyboard + mouse), the window (the cursor; null headless)
void Update(GLFWwindow* window, const ape::PadState& pad, bool gamepad, float dt);

// the shake: the SIXAXIS channels this frame ((raw - 512) / 511 each) and the source the prompt shows
const float* ShakeChannels();
Source ShakeSource();

// the tilt: a SIXAXIS reading in g (x right, y = -1 at rest, z towards the player) of the pad tilted as the player
// tilts (the gyro levelled at Recentre, the stick's push, the mouse's drag while its button is held), and its source
void TiltReading(float out[3]);
Source TiltSource();
void TiltRecentre();

// the prompt text for the active source ("" for the gyro: the original's own HUD shows): verb is the string token
// ("$STR_SHAKE" / "$STR_ROTATE")
std::string ShakePrompt();
std::string TiltPrompt();

}  // namespace cane::sly4::motion
