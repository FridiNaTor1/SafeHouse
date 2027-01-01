#pragma once
// Sly 4's save files (notes/SAVE.md): the progression state (game/progress.h) in the port's own format, one file per
// slot as the Hackpack keeps them: <user-dir>/Saves/SAVE_<nn>/save.dat, nn = 00..29 (shown as "Save File #nn+1"; the
// PS3 kept BCUS98247_SAVE_SLOT_<n> with the 0xfd8-byte profile block in SYS_DATA).
//
// save.dat: "SLY4SAVE" (8 bytes), u32 format version, u32 body length, u32 CRC-32 of the body (little endian), then
// the body: UTF-8 JSON, progress::ToJson plus "format", "version" and "saved_at" (keyed by the game's own names).
// Writes are atomic: save.dat.tmp written and flushed, the previous file kept as save.dat.bak, then renamed over
// save.dat; a damaged save.dat is read from its .bak. Next to it, save.dat.shadownet.json: the summary the launcher and
// ShadowNet show (shadownet/saves.h).
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gui { class StringTable; }

namespace cane::sly4 {
namespace progress { struct State; }

namespace save {

constexpr int kSlots = 30;
constexpr uint32_t kFormatVersion = 1;

std::filesystem::path SavesDirectory();          // <user-dir>/Saves
std::filesystem::path SlotFile(int slot);        // .../SAVE_<nn>/save.dat

struct SlotInfo {
    int slot = 0;
    std::filesystem::path file;
    int64_t modified = 0;     // UNIX seconds: when it was saved
    bool readable = false;
    std::string title;        // "Paris Prologue - I Smell A Rat" (the PS3 save list's subtitle)
    std::string details;      // STR_SAVE_DETAILS filled: Game Complete %, coins, bottles, treasures, safes, masks
    int percent = 0, coins = 0;
    double playTime = 0;      // seconds
};
// the slots that hold a save, the most recently saved first
std::vector<SlotInfo> Slots(const gui::StringTable& strings);
int FreeSlot();               // the first slot without a save (-1: all 30 used)
int OldestSlot();             // the least recently saved slot (-1: none)
int CurrentSlot();            // the slot of the game in progress (-1: none)
// a slot's name: "Save File #3"
std::string SlotName(int slot);

// New Game: a new progression in `slot` (FreeSlot(), or a slot to overwrite once the player agreed); saved at once
bool Create(int slot, const gui::StringTable& strings);
// Load Game: the slot's progression becomes the current game
bool Load(int slot, std::string* why = nullptr);
// the autosave: the current game into its slot (false: no game, or the write failed)
bool Store(const gui::StringTable& strings, const char* reason);
bool Delete(int slot);
void Forget();                // back at the title: no current game

// the format (tools and the self-test)
std::string Encode(const progress::State& state);
bool Decode(const std::string& bytes, progress::State& state, std::string* why);
bool ReadSlot(const std::filesystem::path& file, progress::State& state, std::string* why);
bool WriteAtomic(const std::filesystem::path& file, const std::string& bytes);
// the launcher's / ShadowNet's one-line summary ("Paris Prologue - I Smell A Rat, 0%, 0 coins")
std::string Summary(const progress::State& state, const gui::StringTable& strings);
bool SelfTest(const std::filesystem::path& scratch, std::string* why);   // round trip, CRC, .bak fallback

}  // namespace save
}  // namespace cane::sly4
