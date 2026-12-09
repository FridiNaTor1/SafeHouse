#pragma once
// Local split-screen co-op (PC addition, not in the original game; docs/COOP.md). Up to four players in the same
// world, each with their own character (a copy of Sly, Bentley or Murray made from the world's own), their own
// device, camera, view, HUD and health; the coins, clue bottles, gadgets and the job progress are the game's own and
// shared; when anyone dies the checkpoint reload brings everyone back. Turned on in the debug menu's Co-Op page
// (Debug mode) and kept for the session (optionally remembered: platform/coop.h Settings).
//
// The engine is the original's single-player one: one camera (g_cm + g_cmpolicies + the zones' states), one pad
// (g_joyps2 / g_joy), one current player (po.cpp). Co-op keeps a set of those per player and swaps a player's set in
// (coop::Scope) around the code that is that player's: its object's update (vt slot 16), its controller state
// (UpdatePadctl), its camera pass, its view and its HUD. Everything else (the guards, the scripts, the tasks, the
// pickups' own update) runs once in player 1's context, as in single player; the places where the original asks "the
// current player" about a contact (pickups, damage, alerts) ask every player (coop::ForEachPlayer).
//
// The shared parts (the views' layout, the seats, the settings, the colours) are platform/coop.h, so Sly 1 and Sly 4
// reuse them.
#include "../platform/coop.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/mat3x3.hpp>

#include <filesystem>
#include <functional>
#include <string>

struct LO;
struct SW;
struct GLFWwindow;
struct CAMERA;
struct RENDEROPTS;

namespace coop {
using cane::coop::kMaxPlayers;

// ---- the session's choice
cane::coop::Settings& Settings();
cane::coop::Seats& Seats();
// (main.cpp) the remembered choice and the test switches (SLY2N_COOP=N[:c1,c2,c3,c4], SLY2N_COOPPRESS=i:presses;..)
void Startup(const std::filesystem::path& userDir);
// The Co-Op page's choice: n players (1 = off). Player 1 keeps the device used last; the others wait for a press.
void SetPlayers(int n);
int CPlayers();          // chosen (1..4)
inline bool FOn() { return CPlayers() > 1; }
// Each player's character: 0 the same as player 1's, 1 Sly, 2 Bentley, 3 Murray (the world's own made again when
// changed in a world)
void SetCharacter(int iplayer, int ichar);
int ICharacter(int iplayer);
const char* PchzCharacterName(int ichar);
constexpr int kCharacters = 4;
void SaveSettings();

// ---- the players in the world
// The players playing now: 1 when off, in the menus, before the copies exist; else 1 + the joined extra players.
int CPlayersInWorld();
// Player i's object (0: the current player, PloPoCurrent; null when not in the world)
LO* PloPlayer(int i);
// The extra player whose object (or a part of it) plo is: 1..3; 0 for player 1's object; -1 none.
int IPlayerOfLo(const LO* plo);
// (sound.cpp) the nearest player's ear for a sound (its object's centre, its camera's rows): the players' places as
// of the last step; nothing changes with one player
void NearestEar(const glm::vec3& posSound, glm::vec3* ppos, glm::mat3* pmat);
// (update.cpp) the context an object's update runs in: an extra player's own object, or a guard whose target is an
// extra player (it chases, aims at and faces that one); 0 player 1's
int IPlayerOfUpdate(LO* plo);
// fn(i, plo) for every player in the world, each in its own context (Scope).
void ForEachPlayer(const std::function<void(int, LO*)>& fn);
// The player whose context runs now (0: player 1, the game's own).
int ICur();

// The player's context: its pad, camera, zones and current player swapped in for the scope (nothing for player 0 or
// when it is already in).
class Scope {
public:
    explicit Scope(int iplayer);
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    int m_i = 0;
};

// ---- the hooks
// (game.cpp, after UpdateJoy) the devices: joining, each extra player's pad from its device (or its test presses)
void UpdateInput(GLFWwindow* pwindow, int frame);
// (pcinput.cpp) player 1's device while co-op is on: -2 any (off), -1 the keyboard + mouse, >= 0 that gamepad only
int JidPlayer1();
// (cmworld.cpp PjoyNative) the mouse turns this context's camera (its player uses the keyboard + mouse)
bool FContextUsesMouse();
// The player whose pad drives the menus now (0: player 1; an extra player who opened the pause / gadget menu)
int IMenuOwner();
// (hudwidget.cpp) the object the menus are for: the menu owner's (an extra player's copy), else ploP1
LO* PloMenuPlayer(LO* ploP1);
// (hudwidget.cpp) an extra player asked for its gadget menu this step (taken: true once)
bool FTakeGadgetMenuRequest();
// (po.cpp UpdateAllPadctls) the controller state of plo's player updated in that player's context
void UpdatePadctlFor(LO* plo, const std::function<void()>& fn);
// (cmworld.cpp, the camera pass) fn (the zones, UpdateCm) for each extra player's camera, in its context
void UpdateExtraCameras(const std::function<void()>& fn);
// (game.cpp, the draw pass's selection) the extra players' camera volumes (CM +0x14) or'ed into the camera's mask
uint32_t GrfCmExtra();
// fn for each extra player in the world, in its context
void ForEachExtraInContext(const std::function<void()>& fn);
// (activate.cpp) the extra players' viewpoints for the activation (objects near any player run)
int CActivationViewpoints();
void ActivationViewpoint(int k, float pos[3], float posPlayer[3], uint32_t* pgrf);
// (game.cpp, each step after the world's update) the copies placed again after a cutscene / respawn, the hidden
// players, the joining
void UpdateAfterStep(SW* psw);
// (the full-screen moments) true while player 1 alone is shown: cutscenes, movies, menus, wipes, the title
bool FFullScreenMoment();

// ---- the frame
// This frame draws a view per player.
bool FSplitFrame();
// The draw: per player, its context, camera and view; draw(i, cam) draws the scene + its HUD into the view's target.
// Called by game.cpp in place of the single view; the composite ends in the scene target at the window's size.
void DrawViews(const std::function<void(int iplayer)>& drawView);
// (game.cpp, in each view after its HUD) the other players' markers over their characters and the arrows to those out
// of the view
void DrawViewOverlay(const CAMERA& cam);
// (game.cpp, after the views) the dividers, the shared bar and its counters over the composite
void DrawSharedOverlay(SW* psw);
// (game.cpp, every drawn frame after the HUD) the whole picture's co-op notes: the players waiting to join, the safe
// house table's choices
void DrawFrameOverlay(SW* psw);
// The view rectangle of player i this frame (pixels in the scene target, y down) for the HUD's per-view placement
cane::coop::Rect RectView(int iplayer);
// The HUD draws a player's own widgets (health, gadget, prompts): true for the per-view HUD pass; the shared counters
// (coins, bottles, the objective) are skipped there while the shared bar shows them.
bool FViewHud();
// (screenrt.cpp) the shared bar's HUD pass; a screen object shared by everyone (the coins, the bottles, the timer, the
// objective, the task counters); its place in the bar (scale s about lo, then moved by d; canvas pixels)
bool FBarHud();
bool FSharedHudObj(const LO* plo);
void BeginHudBarSlots();
bool FPlaceInHudBar(const LO* plo, glm::vec2 lo, glm::vec2 hi, float* ps, glm::vec2* pd);
bool FSharedCountersInBar();
// (screenrt.cpp) a scripted pause's letterbox bars in this view: only in the view of the player whose interaction
// started the script (a door, a safe), every view when no player did
bool FScenePresentationInView();
// A player's colour as 0xRRGGBB.
uint32_t RgbPlayer(int iplayer);

// ---- the debug menu
// Teleport the context's player next to player j (Teleport to player).
void TeleportToPlayer(SW* psw, int iFrom, int iTo);
// The status text of a player's seat for the Co-Op page ("Keyboard + Mouse", "DualSense", "press a button...")
std::string StrSeat(int iplayer);
// The prompt icon family of player i's device (promptglyph.h: the HUD's prompts in that player's view)
int FamilyPlayer(int iplayer);

}  // namespace coop
