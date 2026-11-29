#pragma once
// The game's progression save (notes/PROGRESS.md): the original's profile block GameApp+0x50 (0x15c8 bytes, the
// secure file SYS_DATA of a NPUA80882_SAVE_SLOT_<n> save on the PS3), kept in the same layout and byte order (big
// endian), one save.dat per slot under <user-dir>/Saves/SAVE_<nn>/. The port appends its local leaderboard
// records after the original block.
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace game {
namespace save {

constexpr size_t kSize = 0x15c8;   // memset / cellSaveData size (FUN_00079fd0, FUN_0007d458)

// offsets in the block (the original's code adds 0x50: GameApp+0x50 + offset)
enum : size_t {
    kHeader = 0x000,         // u8 [0] / [1], u16 [2], u16 [4] = 1 (FUN_00079fd0's first fields)
    kAlterEgoFlag = 0x114,   // u8: C8e1ac8::vf58 (Alter Ego's +0x115)
    kBasementSeen = 0x115,   // u8: set when the basement opens (FUN_002e813c "basementStart"); +1 in the completion
    kGamesUnlocked = 0x118,  // u32: grid cells opened by tokens (C8e1988::vf5c) -> UnlockGame1 / 2
    kQuestionBlocks = 0x11c, // u32: "?" blocks opened (FUN_002c9ef0) -> UnlockQuestion1 / 2
    kPrizesUnwrapped = 0x120,// u32: prizes unwrapped at the prize counter (FUN_002f0d58) -> UnlockPrize1..4
    kHighScores = 0x124,     // u32: Score challenges done (FUN_002bf32c) -> HighScoreChallenge1 / 2
    kMasks = 0x128,          // u32: Masks challenges done (FUN_002c34c8) -> MaskChallenge
    kParts = 0x130,          // 8 x (u32 hash, u32): Head, body, Hands, Thighs, Boots, Crook (an engine leftover)
    kRecords = 0x200,        // 3 arcades x 24 cells x 12 bytes (ArcadeIndex: 0 Spark Runner, 1 System Cracker, 2 Alter Ego)
    kPrizeFlags = 0x800,     // u8 [X * 5 + Y] (15 x 5): the prize at shelf (X, Y) unwrapped
    kBoards = 0x84c,         // 64 x 0x2c: u32 score[5], char name[5][4], u8 (the local high-score table per job)
    kTable = 0x134c,         // 64 x 8: u32 (FUN_00079fd0: 41 values from 0xcde5b0) + 4 bytes
    kTail = 0x154c,          // u32, u32[2], ..., u64 at 0x15c0
};
constexpr int kArcades = 3, kCells = 24, kRecordSize = 12;
constexpr int kPrizeX = 15, kPrizeY = 5;
constexpr int kBoardCount = 64, kBoardSize = 0x2c;

// one grid cell (C8e1988 / FUN_002c8e3c): +0 the challenge bits, +1 opened, +4 the coins it gives (a "?" block's
// PrizeCoins), +8 the hub prize package it gives (Xmb_HashName of the "?" block's PrizePackage)
struct Record {
    uint8_t bits = 0;
    bool opened = false;
    uint32_t coins = 0;
    uint32_t package = 0;
};

// ---- the current profile (the block in memory)
std::vector<uint8_t>& Data();
bool Loaded();
uint32_t Generation();                       // +1 at every New / Load (the hub's shelf follows it)
void MarkChanged();                          // +1 to Generation (tests that write the block: BENTLEY_SAVE_POKE)
void New();                                  // FUN_00079fd0: a new game's block
uint8_t U8(size_t off);
uint32_t U32(size_t off);
void SetU8(size_t off, uint8_t v);
void SetU32(size_t off, uint32_t v);

Record GetRecord(int arcade, int cell);
void SetRecord(int arcade, int cell, const Record& r);
int Tokens(int arcade);                      // FUN_002c9de8 / 2c9c54 / 2c9ad0: 5 bits + opened cells' coins
int TotalTokens();                           // FUN_002e78c8
int MaxTokens(int arcade);                   // FUN_002c9d68 / 2c9be4 / 2c9a50: the challenges + the "?" coins
bool PrizeUnwrapped(int x, int y);
void SetPrizeUnwrapped(int x, int y);        // + kPrizesUnwrapped, the prize trophies
int PrizesUnwrapped();                       // FUN_002ec20c (of 65: FUN_002ec28c)
int CompletionPercent();                     // FUN_0024a420
bool HasBasementKey();                       // the MechWolf key (shelf 14, 3): byte 0x849 (C8e1b48 vf24 "hasKey")
// a stage's challenges done (FUN_002c3668 Win / FUN_002bf32c Score / FUN_002c34c8 Collect ...): the record's bits, a
// new Score bit +1 kHighScores, a new Masks bit +1 kMasks, then the trophy checks (FUN_0007f6c8 / 7f8b8 / 7f3a0)
void ApplyChallenges(int arcade, int cell, uint8_t bits);
// a grid cell opens (C8e1988::vf5c by tokens: +1 kGamesUnlocked; FUN_002c9ef0 a "?" block: +1 kQuestionBlocks, its
// PrizeCoins and PrizePackage into the record); false if it was open
bool OpenCell(int arcade, int cell, bool questionBlock);

// ---- the file (the current slot)
bool Load(int slot = -1);                    // -1: use the remembered slot
bool Store(const char* why);                 // the autosave (FUN_0007aed8)
const std::string& Leaderboard(int arcade);
bool StoreLeaderboard(int arcade, std::string entries);

// ---- slots (the PS3's save list: NPUA80882_SAVE_SLOT_<n>; ours: Saves/SAVE_<nn>/)
struct SlotInfo {
    int slot = 0;
    std::string details;                     // STR_SAVE_DETAILS filled like FUN_0007a970
    int percent = 0, tokens = 0, prizes = 0;
    std::array<int, kArcades> stages{}, challenges{};
    std::filesystem::file_time_type modified = std::filesystem::file_time_type::min();
    bool readable = false;
};
std::vector<SlotInfo> Slots();
int CurrentSlot();
bool CreateSlot();                           // saves a new profile in a free slot and selects it
bool DeleteSlot(int slot);
int LastSlot();                              // the most recently used slot (-1: none)

// ---- trophies (Scripts/Awards.xmb; the TROPHY.TRP set NPWR04194: number = trophy id)
void CheckAwards();                          // FUN_0007ec00 / 7edf0 / 7eff0 / 7f6c8 / 7f8b8 / 7f3a0 on the block
void GiveAward(const char* name);            // FUN_00434a28 (director GiveAward, the checks above)
struct Trophy {
    const char* award;                       // Awards.xmb Name
    const char* title;                       // the trophy's title (TROPHY.TRP)
    const char* grade;
    const char* condition;                   // what unlocks it (the code's rule)
};
const std::vector<Trophy>& Trophies();

// ---- the arcades' grids, read once from the FrontEnd LevelParams (<arcade Name ArcadeIndex><Game ...>)
struct CellDef {
    bool secret = false, locked = true;
    int coins = 0, prizeCoins = 0, challenges = 0;
    uint32_t package = 0;
    std::vector<std::string> types, classes;   // the challenges' Type / class
};
const std::vector<CellDef>& Cells(int arcade);

bool SelfTest();                              // the layout's invariants (--engine-selftest)

} // namespace save
} // namespace game
