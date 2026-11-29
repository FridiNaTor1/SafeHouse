#pragma once
// Touch play (phones and tablets; notes/ANDROID.md "Touch controls"): the game's own on-screen controls, drawn with the
// game's HUD art and read from SDL's fingers, in place of the apps' generic on-screen pad (the Android overlay is told
// to stay out of the way: TouchContext::Native). The user's design (2026-11-25):
//  - System Cracker and Alter Ego: two analog sticks (left moves, right aims and fires: a deflected right stick is the
//    original's trigger), Start, and the stage's special while it applies: the Speeder's Laser Loop (held = R2 held),
//    Alter Ego's Logic Bomb (a tap = R1, its charges shown).
//  - Spark Runner: the device's own accelerometer tilts the board (ape/core.cpp: the pad's frame, the Vita build's
//    gain 4.5, recentred at each countdown), a swipe jumps between wires (the d-pad press the original reads), Start,
//    and Select (recentre).
//  - Menus, the hub and prompts: a tap on a row is the mouse's click (focus + accept); a tap on any prompt line that
//    names a button presses that button (ui/gui_prompts.cpp records them as they are drawn); a horizontal swipe in the
//    hub turns its views (L1 / R1), elsewhere a swipe is the d-pad; a Back capsule (Circle) at the top left; Android's
//    Back is Circle in the menus and Start in a stage.
// Active while touch is the input: from the first touch until a controller is used (and back on the next touch).
// Desktop tests: BENTLEY_TOUCH=1 shows the controls with the mouse as one finger; BENTLEY_TOUCH_SCRIPT scripts fingers
// ("F:x,y[>x2,y2][+N];..." in GUI space: a finger from main-loop frame F for N frames (4), moving from x,y to x2,y2).

namespace game::touch {

void Init();     // after the GUI is up (Game_Init): the input filter
void Draw();     // the controls, over the GUI (Game_Draw)
bool Active();   // touch is the input
// a tap this frame that hit no prompt (the menus' mouse click): the screens that say "Press START" take it as START
bool Tapped();

}  // namespace game::touch
