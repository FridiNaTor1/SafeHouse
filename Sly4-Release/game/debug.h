#pragma once
// The PC debug menu's side the game code sees (game/debugmenu.cpp; notes/DEBUG.md): the switches the gameplay reads and
// the hooks the level game registers for the menu's actions. Every switch is false unless the launcher's Debug mode is
// on (`<user-dir>/Debug Mode.ini`, as Sly 1 / 2 / 3 and the Hackpack; SLY4_DEBUG=1 for tests): with it off the game
// runs exactly as without the menu. None of them reaches the save; the menu's "[save]" rows write it on purpose.
//
// For the level game (player / job code): read the switches where they apply, and register what the menu can ask of
// you with SetHooks() when a level's game starts (ClearHooks() when it ends). A menu row whose hook is missing shows
// "needs player code" (or "needs job code") and does nothing.
#include <functional>
#include <string>
#include <vector>

namespace cane::sly4::dbg {

bool On();            // Debug mode
bool DebugActive();   // ShadowNet: Debug mode was on in this run (no leaderboard / speedrun submissions)

// ---- cheats (the player code reads them)
bool Invincible();    // no damage, no death (falls / kills put the player back instead)
bool Noclip();        // the player flies through walls (NoclipPad: stick, R2 / L2 or E / Q up / down, R1 x4, L1 x0.25)
struct NoclipInput {
    float x = 0, y = 0;   // the left stick: right, forward (-1..1)
    float up = 0;         // +1 up, -1 down
    float speed = 1;      // x4 fast, x0.25 slow
};
NoclipInput NoclipPad();
bool InfiniteItems(); // gadget power / ammo / smoke bombs never run out

// ---- session unlocks (this run only, the save untouched; the hideout / ThiefNet / costume code reads them)
bool AllUpgrades();                       // every Scripts/Upgrades.xmb upgrade ("gadgets", the ThiefNet shop) owned
bool UpgradeOwned(const std::string& id); // AllUpgrades, or that one switched on (S_GLIDER, M_PUNCH_FIRE ...)
bool AllCostumes();                       // every episode's costume (Episode DisguiseDef: Sly_SamuraiArmor ...)
bool AllEpisodes();                       // every episode and job open
bool MaxCoins();                          // the coin count held at the maximum

// ---- what the menu asks of the level game (registered by it; empty: not available yet)
struct Hooks {
    // the playable character becomes this actor (Scripts/Sly4Levels.xmb <Actors>: Sly, Bentley, Murray, CarmelitaFox,
    // Rioichi, KidCooper, SirGalleth, CavemanCooper, Salim) at the current player's place, in whatever level is loaded;
    // false (and *why) if it cannot
    std::function<bool(const std::string& actor, std::string* why)> switchCharacter;
    std::function<std::string()> currentCharacter;          // the actor played now ("" none)
    std::function<bool(float pos[3])> playerPosition;       // world, y up
    std::function<bool(const float pos[3])> teleport;       // the player to a world position
    std::function<bool(float pos[3])> objectivePosition;    // the active objective's place (its marker / trigger)
    std::function<std::string()> objective;                 // the active goal's name ("" none)
    std::function<bool()> skipCutscene;                     // the playing cutscene / IGC to its end
    std::function<bool()> completeObjective;                // the active goal done (as if played)
    std::function<bool()> completeJob;                      // every remaining goal of the job done
    std::function<bool()> refill;                           // health and items full
    // (the local split screen, game/localcoop.h)
    std::function<bool(int seat)> coopInWorld;              // that player's character is in the level now
    std::function<bool(int from, int to)> coopTeleport;     // player `from` (0..3) next to player `to`
    std::function<bool()> coopReload;                       // a player's character not in this level's data: the level
                                                            // again with it (true: reloading)
};
void SetHooks(Hooks hooks);
void ClearHooks();
const Hooks& GetHooks();

// the app's: load a level and run one of its jobs (Episode*.xmb <Job iD>, its level the job's own); registered by the
// code that runs jobs (GameApp / job.cpp). Empty: the Warps page's jobs show "needs job code".
using JobStarter = std::function<bool(const std::string& levelPath, const std::string& job)>;
void SetJobStarter(JobStarter start);

}  // namespace cane::sly4::dbg
