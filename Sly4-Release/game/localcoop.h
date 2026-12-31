#pragma once
// Local split-screen play (a PC addition, not in the original game; docs/COOP.md "Sly 4"): two to four players in the
// same level on one machine, each with their own character (any of the gang, the ancestors, Sly's costumes; the same
// one several times too), device, camera, view, HUD and health. The game's progress (coins, bottles, treasures,
// upgrades, the job's goals) is shared, as is a death (everyone back at the checkpoint). Turned on in the debug menu's
// Co-Op page (Debug mode) and kept for the session (optionally remembered: platform/coop.h Settings).
//
// The session's side lives here: the choice (players, characters, the view options), the seats (game/input.h: the
// shared coop::Seats), the menu owner, the views' layout. The level's side (the extra players' characters, their
// update, cameras, the full-screen moments) is Job's (game/job.cpp "local split screen"); the views are drawn by
// GameApp::Draw; the hideout's character select by game/hideout.cpp. With one player nothing here runs: the game is
// the single-player game, byte for byte.
#include "coop.h"   // (platform/)
#include "pad_state.h"

#include <filesystem>
#include <string>
#include <vector>

namespace cane::sly4 {
class GameInput;
}

namespace cane::sly4::coop {
using cane::coop::kMaxPlayers;

// ---- the session's choice
cane::coop::Settings& Settings();
// (main.cpp) the remembered choice (<user dir>/Co-Op.ini) and the tests' seats: SLY4_COOP=N[:c2,c3,c4] (N players,
// the extra players' characters by definition name, "-" the same as player 1's), SLY4_COOP_INPUT2..4=SPEC (their
// scripted pads, the --input syntax; such a seat needs no device)
void Startup(const std::filesystem::path& userDir, GameInput& input);
void SetPlayers(int n);   // 1: off
int Players();            // chosen (1..4)
inline bool On() { return Players() > 1; }
void SaveSettings();

// ---- the characters
// The choices (index 0 "Same as Player 1", then the actors and Sly's costumes: Characters()), filled from the data by
// the debug menu (game/debugmenu.cpp loadData)
struct Character {
    std::string def, name;   // "KidCooper", "Tennessee Kid Cooper"
};
void SetCharacters(std::vector<Character> list);
const std::vector<Character>& Characters();
// player i's character definition ("" the same as player 1's)
std::string CharacterOf(int iplayer);
void SetCharacterOf(int iplayer, const std::string& def);
std::string CharacterName(const std::string& def);
// the definitions every level should load while the split screen is on (GameApp's prepare: actorload copies them in)
std::vector<std::string> WantedActors();
// the characters a level loads for the split screen besides the chosen ones, so that a seat switching to one
// is a swap in the running level (no reload): docs/COOP.md "Sly 4: character preload".
//   All      every playable character (the registry's actors: the gang, Carmelita, the five ancestors) and Sly's
//            costumes: every switch is instant (the default on desktop PCs)
//   Episode  the gang and Carmelita, the level's episode's characters (its jobs' and their playable ones) and its
//            costume; another episode's ancestor reloads the level once (the default on Android / Quest / Switch)
//   Chosen   only the seats' current characters (the old way: a switch to a character the level lacks reloads it)
// SLY4_COOP_PRELOAD=all|episode|chosen overrides the default. With one player nothing is preloaded.
enum class Preload { Chosen, Episode, All };
Preload PreloadPolicy();
void SetPreloadPolicy(Preload p);   // (the debug menu's Co-Op page: from the next level load on, for the session)
const char* PreloadName(Preload p);
// (developers' measure) a seat's pick noted; the time to its character in the world (ms since the pick, -1: none
// pending for that definition), taken once
void NotePick(int iplayer, const std::string& def);
double TakePickMs(int iplayer, const std::string& def);
// (developers' measure) the process's resident memory now and its peak in MB (0 where unknown)
void MemoryMB(double* rss, double* peak);

// ---- the seats
// player i's pad this frame (i >= 1; null: not seated or waiting)
const ape::PadState* Pad(int iplayer);
bool Waiting(int iplayer);
bool Seated(int iplayer);
int KeyboardSeat();                 // the extra player on the keyboard + mouse (-1 none: player 1 reads it)
std::string SeatText(int iplayer);  // "Keyboard + Mouse", the pad's name, "press any button"

// ---- the menus: the player whose pad drives the debug menu / pause menu now (0 player 1)
int MenuOwner();
void SetMenuOwner(int iplayer);

// ---- the views (GameApp::Draw)
cane::coop::Layout ViewLayout(int cviews, int width, int height);
// the scene's vertical field of view for a view of this aspect: narrower than 4:3 keeps the 4:3 width of view
float ViewFov(float fovY, float aspect);

// ---- drawing (GameApp::Draw: the GUI's 2D pass open over the area; the 1280 x 720 canvas grown by (sx, sy) to it)
struct ViewPlayer {
    int seat = 0;
    float pos[3]{};   // its character's feet
};
// in a view: the other players' colour markers ("P2") over their characters and, out of the view, arrows at its edge
// towards them; cam: the view's camera (world transform), its fov and aspect
void DrawViewOverlay(int viewSeat, const float cam[16], float fovY, float aspect, float sx, float sy, const std::vector<ViewPlayer>& players);
// the shared bar's counters (coins; the episode's bottles / masks when it has them; the objective)
struct BarInfo {
    int coins = -1;
    int bottles = -1, bottlesTotal = 0, masks = -1, masksTotal = 0;
    std::string objective;
};
// over the whole window after the views (the 2D pass on the window, sx / sy its scale): each view's frame in its
// player's colour, the dividers, the bar with the counters, the spare cell, the waiting players' notes
void DrawFrameOverlay(const cane::coop::Layout& layout, const std::vector<int>& viewSeats, const std::vector<std::string>& characters,
                      int width, int height, float sx, float sy, const BarInfo& bar, float time);
// a world point on a picture's canvas (cam: the camera's world transform, its vertical fov, the picture's aspect);
// false behind the camera
bool ProjectToCanvas(const float cam[16], float fovY, float aspect, float sx, float sy, const float p[3], float* x, float* y);
// a player's numbered marker (the hideout's character select): a badge with their number in their colour over a pointer
// whose tip is at (x, y); picked: ringed and still
void DrawCursor(int seat, float x, float y, float size, bool picked, float time);
// a line of text in a dark band near the bottom of the picture
void DrawBanner(const std::string& text, int height, float sy);
// a full-screen frame (one view) while players wait for a device or to join: their notes
void DrawWaitingNotes(int width, int height, float sx, float sy, float time, int inWorld);

}  // namespace cane::sly4::coop
