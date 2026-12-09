#pragma once
// Sly 4's trophies (docs/TROPHIES.md) on the shared store (ape-common/trophies): the original awards by name through
// Scripts/Awards.xmb (<Award Name Number grade>: Number = the trophy id of NPWR03581_00) from two places, both ported
// here:
//   - the director action GiveAward (AwardName, or AwardNum without a name: FUN_0007c8c8 -> FUN_000b27b4 / 000b277c),
//     20 awards in the job and hideout scripts (episode meets / completes, costumes, the minigame "no fail"s ...);
//   - the game code's checks (FUN_000b27b4 with a constant name hash), as each piece of gameplay is ported: the
//     ThiefNet purchases, the masks, the treasures and the safes are hooked to game/progress.cpp; the rest are listed
//     in docs/TROPHIES.md with the original's function and condition, to call Give("<name>") from when that gameplay
//     lands (Slam, PocketBomb, Compass, PickpocketA / B, ...).
// Trophies are cosmetic: Debug mode, cheats and mods never block them. The platinum (id 0) follows from the others.
#include <cstdint>
#include <filesystem>
#include <string>

struct GLFWwindow;
namespace hp { class Psarc; }

namespace cane::sly4 {
class Assets;
namespace awards {

// Scripts/Awards.xmb from the install, the store (<user>/Saves/trophies.json, the install's trophies/ folder)
// maxMasks / treasureAward: Game.Episode.MaxMasks (50) / Game.Episode.TreasureAwardNumTreasures (20)
void Init(const Assets& assets, const std::filesystem::path& dataDir, const std::filesystem::path& userDir, int maxMasks, int treasureAward);
void Shutdown();

// by the Awards.xmb name ("JapanComplete", "ThiefNetBuyFirst" ...) / by its Number; true when newly earned
bool Give(const std::string& name);
bool Give(uint32_t nameHash);
bool GiveNumber(int number);

// the original's code-side checks on the port's progress events (game/progress.cpp)
void ThiefNetBought(int bought, int total);             // FUN_0049e15c: ThiefNetBuyFirst, ThiefNetBuyAll
void MasksCollected(int collected);                     // FUN_002e58c8: MaskFirst, MaskAll (every mask of every episode)
void TreasuresStolen(int stolen);                       // FUN_002e6320: Treasures (20 treasures)

// per frame (the sync, the popup's clock) and the GUI pass (the popup, the list); the pause menu's Trophies page
void Frame(float dt);
void Draw();
void OpenList();
bool ListOpen();
bool UpdateList(float dt, uint32_t held, uint32_t pressed, GLFWwindow* window);   // false once it closed
std::string ListLabel();

}  // namespace awards
}  // namespace cane::sly4
