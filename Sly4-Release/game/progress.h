#pragma once
// Sly 4's progression state: what the original keeps in its 0xfd8-byte profile block (GameApp+0x50, the PS3 save's
// SYS_DATA; the layout recovered from the US executable is in notes/SAVE.md) as the port's own named state, and the
// original's rules on it (FUN_002db70c / 2db8b0 / 2e0008: jobs and episodes unlock by groups; FUN_0049e15c: ThiefNet
// purchases; FUN_00483070: coins, capped by Game.Player.MaxMonetaryCount; FUN_002e3188 / 2e32d8 / 2e3698 / 2e3898 /
// 2e34a8: the completion percentages of STR_SAVE_DETAILS). The file format is game/save.h.
//
// Everything is keyed by the game's own names from the installed data (Scripts/Episodes.xmb and the episodes' Episode*.xmb:
// episode / job iD, the masks' and treasures' SpawnerName; Scripts/Upgrades.xmb: the upgrade iD; the director's
// NotifyFlag names), so a save reads the same whichever order the data lists them in.
//
// For the gameplay code (later episodes): read and write the state through these functions; call
// progress::Changed() after a change the next autosave should keep (the save code does the rest).
#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace gui { class StringTable; }

namespace cane::sly4 {

class Assets;

namespace progress {

// ---------------------------------------------------------------- the catalog (the installed data; Init once)
struct HideoutCastEntry {
    std::string actor, originalActor;
    bool selectable = true;
    bool afterJob = false;
};
struct JobInfo {
    std::string id;          // <Job iD>: Paris_Prologue
    std::string title;       // Name: "$PrologueTitleName" (a string-table key)
    std::string level;       // h_53b55808: the registry level the job starts in ("Paris Streets")
    std::string character;   // associatedDef: Sly, Bentley, Murray, Rioichi ...
    std::string script;      // jobScript: its Goals (.xml in the data; the archive holds the .xmb)
    int group = 0;           // UnlockGroup: a job opens when the episode reaches its group (FUN_002db70c)
    int episode = 0;         // index into Catalog::episodes
    // (between the jobs, FUN_002db968's job fields)
    std::string next;        // h_c9f8b7b3 (+0x1dc): the level after the job ("" the episode's, its hideout)
    std::string endSpawn;    // h_41299858 (+0x1e4): the spawn point the job ends at
    std::string marker;      // MarkerDef: the hub's job marker (SlyMarker, MurrayMarker ...)
    std::string onComplete;  // h_a3a3941f (+0x1e0): the director script when the job is done (SlyJobComplete)
    std::string movie;       // h_ef8a6b87 (movieOnJobComplete +0x103): the movie after the job
    std::string desc;        // desc ("$PhotoOpTitleDesc")
    std::vector<HideoutCastEntry> hideoutCast;   // the full authored cast, including nonselectable actors
    std::vector<std::string> playable;   // <h_54004ddd Name>: who can be played while it is open (not h_ba3bd856="0")
    // the loading screen's hints: h_72ac4ca2 the abbreviation ("Photo"), h_be8b7b06 how many
    // ($HINT_JP_Photo_001 ...), h_74bc9c7b the chance of one rather than a general hint
    std::string abbrev;
    int hints = 0;
    float hintChance = 0;
    bool disguiseLocked = false;   // DisguiseLocked (0xa66b7cc9, +0x1f7): finishing it does not unlock the costume
};
struct EpisodeInfo {
    std::string id;          // <Episode iD>: "Paris Prologue", Japan ...
    std::string title;       // Name: "$JapanTitleName"
    std::string costume;     // DisguiseDef: the episode's costume (Sly_SamuraiArmor ...)
    std::string hideout;     // LevelHideout ("Japan Hideout")
    std::vector<std::string> levels;      // <Level Name>
    std::vector<std::string> masks;       // <h_0023feec SpawnerName>: the episode's Sly masks
    std::vector<std::string> treasures;   // <h_811b12af SpawnerName>: the hideout treasures
    std::string safe;                     // <h_904bed3c SpawnerName>: the safe's treasure
    std::vector<std::string> treasureTitles, treasureDescs;   // their Title / desc ($HIDEOUT_JP_TREASURE01...)
    std::string safeTitle, safeDesc;
    std::vector<int> jobs;                // indices into Catalog::jobs, in the episode's order
    float weight = 0;        // EpisodeWeight (Game Complete's share)
    int bottles = 0;         // clue bottles: 30 (the original's constant 0x1e) in an episode with a hideout's safe
    bool gameFlow = true;    // Scripts/Episodes.xmb GameFlow="0": not part of the story (the Minigame episode)
    // (between the jobs, FUN_002db968's episode fields)
    std::string afterJob;    // h_c9f8b7b3 (+0x2d8): the level a done job goes to (Japan Hideout; the Prologue's: Japan
                             // Hideout, the Epilogue's: FrontEnd)
    std::string hub;         // h_af980af1 (+0x2e4): the open-world level ("Japan Village"; "dummy": none)
    std::string startMovie;  // h_bfe8d40e (startMovie +0xc3): the episode's intro
    std::string endMovie;    // h_9642f735 (endMovie +0x144): its outro
    std::string timePeriod;  // h_7cdba6ce ("$JapanTitleTimePeriod")
    std::string abbrev;      // h_72ac4ca2 (abbrev: "JP"; the ThiefNet coin STATIC_ThiefNetMenuCoinJP)
};
struct UpgradeInfo {
    std::string id;          // S_GLIDER ...
    std::string type;        // Sly, Murray, Bentley, CarmelitaFox
    std::string ability;     // AbilityID
    std::string title;       // TitleID ("$UPGRADE_S_GLIDER_TITLE")
    std::string unlockJob;   // h_c87d4dfc: completing this job puts it on sale
    int cost = 0;
    std::string desc;        // DescID ("$UPGRADE_S_GLIDER_DESC")
};
struct Catalog {
    std::vector<EpisodeInfo> episodes;
    std::vector<JobInfo> jobs;
    std::vector<UpgradeInfo> upgrades;
    std::map<std::string, std::string> levelPaths;   // Sly4Levels.xmb: "Paris Streets" -> "Paris/Streets"
    int maxCoins = 999999;   // Game.Player.MaxMonetaryCount
    const EpisodeInfo* Episode(const std::string& id) const;
    const JobInfo* Job(const std::string& id) const;
    int EpisodeIndex(const std::string& id) const;
    int JobIndex(const std::string& id) const;
};
// reads the catalog from the installation (Scripts/Episodes.xmb, the episodes, Upgrades.xmb, Sly4Levels.xmb, Tuning)
void Init(const Assets& assets, int maxCoins);
const Catalog& Data();
bool Ready();

// ---------------------------------------------------------------- the state
enum class EpisodeState : uint8_t { Locked = 0, Open = 1, Complete = 2 };   // the original's flags >> 3 & 3
enum class JobState : uint8_t { Locked = 0, Available = 1, Complete = 2 };  // block 0x1d0 + job
enum : uint8_t { UpgradeOnSale = 1, UpgradeBought = 2, UpgradeNew = 4 };     // block 0xf6c + upgrade (bits)

struct EpisodeProgress {
    EpisodeState state = EpisodeState::Locked;
    int group = -1;              // the unlock group reached (block 0x1a2 + 4e; -1: none yet)
    uint16_t flags = 0;          // the original's other flag bits (0x20 start in the hideout, 0x40, 0x80, 0x100)
    uint32_t bottles = 0;        // a bit per clue bottle (block 0x34 + 4e)
    std::set<std::string> masks;       // collected (block 0x64 + 2e: a bit per mask)
    std::set<std::string> treasures;   // stolen (block 0x7c + 2e)
    int safe = 0;                // the safe's state (flags & 7; 3: opened)
    uint8_t items = 0;           // block 0x94 + e: a bit per hidden item (FUN_002e2b34; the penguin award counts them)
};
// one local arcade high-score table (block 0x260: 64 x {u32 score[5], char name[5][4]}; the minigames' records)
struct ArcadeBoard {
    std::array<uint32_t, 5> scores{};
    std::array<std::string, 5> names;
};

struct State {
    // where the game resumes (the original: episode +0x24, hideout level +0x28, job +0x2c, goal +0x30)
    std::string episode, hideout, job, goal;
    int coins = 0;                                   // +0x20
    std::map<std::string, EpisodeProgress> episodes;
    std::map<std::string, JobState> jobs;
    std::map<std::string, uint8_t> upgrades;         // UpgradeOnSale | UpgradeBought | UpgradeNew
    std::set<std::string> movies;                    // the Extras theatre's movies seen (block 0xf64: 40 bits)
    std::set<std::string> notifyFlags;               // the directors' NotifyFlag (block 0x15c: AutosaveWarning ...)
    std::string costume;                             // the costume worn (+0x124)
    std::set<std::string> costumes;                  // costumes unlocked besides their episodes' (debug menu, extras)
    std::map<std::string, int64_t> values;           // other saved values, by name (the rest of the block as it is ported)
    std::vector<ArcadeBoard> arcade;                 // 64 boards, the original's defaults
    double playTime = 0;                             // seconds played (the port's; the PS3 block has none)
    int64_t created = 0;                             // UNIX seconds
    uint32_t saves = 0;                              // times saved
};

State& Current();
ArcadeBoard DefaultArcadeBoard(int board);   // a new game's table (FUN_000ade04), e.g. with no game loaded
bool Loaded();                 // a game is in progress (New Game, Load)
void NewGame();                // FUN_000ade04 then the first episode opened (FUN_002db8b0)
void Clear();                  // back to no game (the title)
void Changed();                // the state changed: the next autosave keeps it
bool Dirty();
void ClearDirty();

// ---- the rules (the original's)
void OpenEpisode(const std::string& episode);    // FUN_002db8b0: open, group 0, the group's jobs available
void StartJob(const std::string& job);           // the resume point: the job's episode and the job (goal: none yet)
void SetGoal(const std::string& goal);           // a checkpoint goal became active (the resume point; autosaves)
// the job done: complete, the episode's next group (or the episode, then the next one) opens, its upgrades go on sale
void CompleteJob(const std::string& job);
JobState Job(const std::string& job);
EpisodeState Episode(const std::string& episode);
int Coins();                                     // (debug Max Coins: the maximum)
void AddCoins(int amount);                       // capped at Game.Player.MaxMonetaryCount
bool UpgradeOwned(const std::string& id);        // bought (or debug: every upgrade / that one switched on)
bool CanBuy(const std::string& id);              // FUN_0049e2e8: on sale and affordable
bool Buy(const std::string& id);                 // FUN_0049e15c
void CollectBottle(const std::string& episode, int index);
void CollectMask(const std::string& episode, const std::string& spawner);
void CollectTreasure(const std::string& episode, const std::string& spawner);
void SetSafe(const std::string& episode, int state);
void SeeMovie(const std::string& movie);
bool NotifyFlag(const std::string& flag, int set);   // the director's: -1 query, 0 / 1 store
bool CostumeUnlocked(const std::string& costume);    // the episode's costume: its flag 0x20 (FUN_002e2740), or debug
// the safe treasures' player modifiers: the profile's 2-bit states at block +0xfb0 (FUN_00465e30's table at
// 0x00ae820c: LessWaterDamage 0, CoinIncrease 1, BinocucomBottleVisible 2, IncreaseAutoCollectDist 3, IncreaseDefense
// 4). Collecting an ItemCollect with CollectType "ability" sets its bit 0 (FUN_00483070, CollectValue = the name);
// the director action FUN_0008dc70 sets bit 0 (FUN_00465da8) or bit 1 (FUN_00465ec0). FUN_00465e80: on = state 1
int ModifierIndex(const std::string& name);          // -1: not one of the five
bool Modifier(int index);                            // FUN_00465e80: bit 0 set, bit 1 clear
void SetModifierBit(int index, int bit, bool on);    // bit 0: FUN_00465da8, bit 1: FUN_00465ec0

// ---- the debug menu's [save] rows (they change the save on purpose; game/debugmenu.cpp)
void UnlockEveryUpgrade();
void UnlockEveryEpisode();     // every episode open, every job available (or complete as it was)
void UnlockEveryCostume();
void MaxCoins();

// ---- STR_SAVE_DETAILS' numbers (FUN_002e3188 / 2e32d8 / 2e3698 / 2e3898 / 2e34a8), 0..100
struct Completion {
    float game = 0, bottles = 0, treasures = 0, safes = 0, masks = 0;
    std::map<std::string, float> episodes;   // each episode's own (FUN_002db040: the van's Time Travel "Episode Complete")
};
Completion Percentages(const State& s);
// the save's title and details as the PS3 save list showed them (FUN_000ae78c): "Paris Prologue - I Smell A Rat" and
// "Game Complete 0%\nCoins 0 - Bottles 0% - Treasures 0%\nSafes 0% - Masks 0%" (the strings from the string table)
std::string Title(const State& s, const gui::StringTable& strings);
std::string Details(const State& s, const gui::StringTable& strings);

// ---- the file's body (game/save.cpp wraps it)
nlohmann::json ToJson(const State& s);
bool FromJson(const nlohmann::json& j, State& s, std::string* why);
void Set(State s);             // a loaded save becomes the current game

}  // namespace progress
}  // namespace cane::sly4
