#pragma once
// Trophies for the games on the shared engine (Bentley's Hackpack, Sly 4; docs/TROPHIES.md; Sly 1, 2 and 3 use the
// store below through sly_trophies.h, with a message of their own): the set from the install
// (trophies/trophies.json, converted from the user's own TROPHY.TRP by the installer), the local progress file next to
// the saves (shadownet/trophies.h: works offline, without an account), the ShadowNet sync when signed in, the unlock
// popup and the Trophies list screen (trophy_ui.cpp). Trophies are cosmetic: Debug mode, cheats and mods never block
// them. The ids are the original PS3 set's: each game calls Unlock(id) where the original called
// sceNpTrophyUnlockTrophy (or awards by its Awards.xmb name through the game's own table).
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace ape {
struct MouseState;   // mouse_input.h
}

namespace ape::trophies {

enum class Grade { Bronze, Silver, Gold, Platinum };

struct Trophy {
    int id = 0;
    Grade grade = Grade::Bronze;
    bool hidden = false;
    int pid = -1;                                 // the platinum this one counts towards (-1: none)
    std::string icon;                             // file in the install (empty: none)
    std::map<std::string, std::string> name, detail;   // by language code ("default", "en", "fr", ... docs/TROPHIES.md)
};

struct Config {
    std::string game;                         // "hackpack" | "sly4" (shadownet/trophies.h kGameSets)
    std::filesystem::path dataDir;            // the install (its trophies/ folder)
    std::string setText;                      // the set itself (as trophies/trophies.json) where it comes with the program
    std::filesystem::path userDir;            // the game's user folder (the file: shadownet::trophies::directory)
    std::function<std::string()> language;    // the game's language code: "en", "en-GB", "fr", "pt-BR", ...
    std::vector<std::string> fonts;           // GUI font names, first found wins
    bool sync = true;                         // ShadowNet (off: local only)
    std::string component;                    // X-ShadowNet-Client component (default: the game)
};

void Init(const Config& c);
void Shutdown();
bool Initialized();

// Earns the trophy of the original set (idempotent): true when it is new (the popup is queued, the platinum checked,
// the file written by a worker from the next Frame on, then a sync). Any thread is fine; the popup is drawn by the game
// thread.
bool Unlock(int id);
// Several at once: those that are new (a platinum they complete comes by itself, not listed).
std::vector<int> UnlockAll(const std::vector<int>& ids);
// Waits until the file holds everything earned (Shutdown does it).
void Flush();
bool Unlocked(int id);
int64_t UnlockedAt(int id);                   // UNIX seconds (0: locked)
int Count();
int EarnedCount();
// the set: the installed data, else the built-in size with ids only (HaveData false)
const std::vector<Trophy>& List();
const Trophy* Find(int id);
bool HaveData();
std::string Title();                          // the set's title in the game's language ("" without data)
std::string Name(const Trophy& t);            // in the game's language (a hidden locked one: its id only, see the UI)
std::string Detail(const Trophy& t);
std::string Language();
const char* GradeName(Grade g);

// The ShadowNet state for the list's footer.
enum class SyncState { Off, SignedOut, Syncing, Synced, Pending, Failed };
SyncState Sync();
std::string SyncMessage();                    // the last error's text (English, from the server) for Failed
void SyncNow();                               // starts a sync if one can run (sign-in, start, unlock call it)

// Per frame on the game thread: finished syncs, the popup's clock, a retry of a pending sync every few minutes.
void Frame(float dt);

// ---------------------------------------------------------------- the UI (trophy_ui.cpp), GUI space 1280 x 720
// The unlock popup (top right of the visible screen; slides in, 4 s, slides out; one after another).
void DrawPopup();
bool PopupVisible();
// The Trophies list: Open from a menu row; Update takes the menus' pad bits (ape::Pad_*: Up / Down move, L1 / R1 page,
// Circle / Triangle / Start / right click close; the mouse wheel and a drag scroll; a click on Back closes);
// false once it closed. Draw in the GUI pass.
std::string MenuLabel();                      // "Trophies" in the game's language (the menus' row)
void List_Open();
void List_Close();
bool List_IsOpen();
bool List_Update(float dt, uint32_t pressed, uint32_t held, const ape::MouseState* mouse);
void List_Draw();
// (tests / screenshots) scroll to a row
void List_Focus(int row);

// ---------------------------------------------------------------- tests
bool SelfTest(const std::filesystem::path& scratch);   // the store, the platinum rule, the language fallback

} // namespace ape::trophies
