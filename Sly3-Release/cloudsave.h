#pragma once

// ShadowNet Cross-Saves on the data access pages (PC addition, not in the original; shadownet/crosssave.h,
// server/shadownet/API.md): on the New / Load / Save Game pages Select opens "Cross-Saves" (the help's second line
// says so, as the save page's Erase line): the player's cloud save with its progress and date, which Square (Yes)
// downloads into the first empty slot (all 30 in use: over Save 1, after the warning; the replaced file is kept as a
// backup), and "Upload to Cloud" (Select again) for the selected slot's game, which warns with the cloud save it
// replaces. Square on a slot with a game goes straight to Upload to Cloud (the Japanese build: Triangle, its Square
// erases). The questions and answers are the card dialog's (card3.cpp kMsgCloud), in the game's language (porttext.h PTX_Cloud*).
// Each request runs on a worker; nothing waits for the network.

#include <cstdint>
#include <string>

namespace cloudsave
{
// the button that uploads on the data access pages (Square; the Japanese build's Square erases: Triangle there) and its
// glyph run
uint32_t BtnUpload();
const char* SzUploadGlyph();
// the pages' hint in the game's help style: "[Select] : Cross-Saves" (the help's second line)
std::string StrHint();
// starts Upload to Cloud for slot islot (0-based), or Cross-Saves (-1) with the selected slot's game offered for an
// upload (islotSelected; -1: none): the dialog opens (menu.cpp shows it)
void Start(int islot, int islotSelected = -1);
bool FOpen();
// each frame while the dialog is up: the request's result, the answer (fYes / fNo: the card's buttons, fAlt: Select);
// false once the dialog is closed
bool FUpdate(bool fYes, bool fNo, bool fAlt);
// the dialog's text, its buttons' line, and their kind: 0 none (waiting), 1 OK, 2 Yes / No
std::string StrMessage();
std::string StrPrompt();
int NPrompt();
}  // namespace cloudsave
