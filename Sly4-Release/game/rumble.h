#pragma once
// Controller vibration, as the original drives the pads' motors. Every source ends in FUN_004644a8(strength,
// duration, pad) on one of the controllers' pad objects (&DAT_010b1a90 + port * 0xbb0), which (with a rumble-capable pad,
// +0x94) runs FUN_00563080 on its motor 0: the strength clamped to 0..1 (+0x84) and a per-second change (+0x8c):
// duration <= 0: -60 x strength (off within a frame); 0 < duration < FLT_MAX: -strength / duration (a linear fade to
// zero over the duration); else 0 (held). The sources (FUN_004644a8's callers): the director action h_6f88d96f
// (FUN_00088d94 reads ControllerIdx / strength / duration, FUN_00088e98 runs it on pad ControllerIdx: the Paris
// finale's PunchIt rumble, the character lifetimes' moves, the arcades), and the gameplay code's rumbles on a player
// entity's own pad (FUN_00279414 / 002c5078 / 002cf4a0: the player slot's pad byte, GameApp +0x1071 of the entity's
// slot). The pad drives motor 0 by pulse density (the Hackpack's FUN_0042d378, the same engine): here SDL's
// high-frequency motor at that strength, as Bentley-Release does (ape::PadRumble).
//
// Ports are the player slots: 0 player 1's pad, 1..3 the local split screen's other players' (game/localcoop.h, their
// seats' pads: platform/pad_rumble.h matches a seat's GLFW pad by its GUID, and two pads of the same model by the SDL
// instance that had a button held at the seat's first press). The Options page's Vibration turns it off.
namespace cane::sly4 {
class GameInput;
}

namespace cane::sly4::rumble {

// SDL's controllers (not in headless runs: those only trace the requests)
void Startup(bool headless);
void Shutdown();
// FUN_00563080 on port's motor 0 (see above)
void Request(int port, float strength, float duration);
// the motors' fades and their writes to each port's pad; enabled: the Vibration option
void Update(float dt, const GameInput& input, bool enabled);
// the SDL instance of the pad of this GLFW id that has a button held now (-1: none or ambiguous): a seat's very pad
int PressedInstance(int jid);
// the accelerometer of the pad of this GLFW id (instance >= 0: that very SDL pad), m/s^2 in SDL's axes (x right,
// y out of the face, z towards the player): DualShock 4 / DualSense / Switch / Steam Deck pads. False: none (no SDL, a
// pad without one, headless). The sensor is enabled at the first read.
bool Accel(int jid, int instance, float out[3]);

}  // namespace cane::sly4::rumble
