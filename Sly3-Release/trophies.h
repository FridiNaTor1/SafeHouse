#pragma once
// The trophies of The Sly Collection's Sly 3 (docs/TROPHIES.md; the module: ape-common/trophies/sly_trophies.h, in the
// build with cmake/trophies.cmake's cane_trophies, which defines CANE_TROPHIES; without it these do nothing). What a
// trophy asks for is read from the game's own record (savedata.h) after a value of it changed.
struct SW;

void TrophiesStart();   // the user folder is known (before the world's start)
void TrophiesStop();
void TrophiesChanged();       // a value of the record changed (savedata.cpp): only a mark
void TrophiesSaveLoaded();    // a slot's save became the running game's record
void UpdateTrophies(SW* psw); // once per step, after the front end's (the record is the running game's)
void DrawTrophyMessage(SW* psw, int width, int height);   // after the HUD: the line for a new trophy, if there is one

// The Trophies page over the pause menu and the title's Select menu (menu.cpp: the "Trophies" entry), the same in every
// game (sly_trophies.h page). Up / down (with repeat) and L1 / R1 move, Triangle, Circle or Start closes; the mouse and
// touch: a drag or the wheel scrolls, the Back hint or the right button closes. (tests) SLY2N_TROPHYPAGE=1 opens it with
// the menu.
bool FTrophiesOn();
bool FTrophyPageOpen();
void OpenTrophyPage();
void CloseTrophyPage();
void UpdateTrophyPage();                    // each frame the menu is shown: the menu has no input while the page is open
void DrawTrophyPage(int width, int height); // over everything (game.cpp, with the Remap page)
