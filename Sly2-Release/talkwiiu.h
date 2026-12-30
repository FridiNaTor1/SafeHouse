#pragma once
// (the Wii U) the talk during play: its text on the screen (the original shows a line's text only in the scenes and the
// binocucom) and the radio's lines from the GamePad's speakers (the lines the original's USB headset plays). Two options
// on the options page, kept in user/WiiU.ini.
struct SW;
bool FPlaySubtitles();
bool FRadioOnPad();
void TogglePlaySubtitles();
void ToggleRadioOnPad();
void DrawPlaySubtitle(SW* psw);   // skipcut.cpp
