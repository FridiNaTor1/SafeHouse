// Progression data the boot loads (upgrades, awards, the license, save data, trophies -> achievements) and the
// progression save itself (game/save.h, notes/PROGRESS.md): the original's GameApp+0x50 block, its slots, the token
// counts, the prizes and the trophy checks.
#include <algorithm>
#include <bit>
#include <charconv>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <limits>
#include <string_view>

#include "../ape/apefs.h"
#include "../ape/core.h"
#include "../ape/tune.h"
#include "game.h"
#include "gui.h"
#include "save.h"
#include "shadownet/saves.h"
#include "trophies/trophies.h"
#include "hackpack_language.h"

namespace game {

std::vector<Upgrade>& Upgrades() {
    static std::vector<Upgrade> v;
    return v;
}
std::vector<Award>& Awards() {
    static std::vector<Award> v;
    return v;
}

bool Upgrades_Load(const char* path) {
    Upgrades().clear();
    ape::XmbDoc doc(path);
    if (!doc.Load()) return false;
    const ape::XmbNode root = doc.FindRoot(0x838099d7u /* "Upgrades" */);
    if (!root) return true;
    constexpr uint32_t kUpgrade = 0x1d0425fcu;
    for (ape::XmbNode n = root.FirstChild(kUpgrade); n && Upgrades().size() + 1 < 0x54; n = n.NextSibling(kUpgrade)) {
        Upgrade u;
        n.GetU32(0x91b /* "iD" */, &u.id, 0);
        n.GetU32(0x8f12fa5 /* "AbilityID" */, &u.abilityId, 0);
        n.GetU32(ape::HashName("Type"), &u.type, 0);
        n.GetInt(ape::HashName("Cost"), &u.cost, 0);
        n.GetU32(0xc87d4dfc /* the job that unlocks it */, &u.jobHash, 0);
        if (const char* s = n.GetString(0xdce08553u /* "TitleID" */)) u.titleId = s;
        if (const char* s = n.GetString(0x77fc9f6cu /* "DescID" */)) u.descId = s;
        n.GetBool(0xc5e921c2u, &u.flag, false);
        Upgrades().push_back(u);
    }
    return true;
}

bool Awards_Load(const char* path) {
    Awards().clear();
    ape::XmbDoc doc(path);
    if (!doc.Load()) return false;
    const ape::XmbNode root = doc.FindRoot(0x73d3c5b6u /* "Awards" */);
    if (!root) return true;
    constexpr uint32_t kAward = 0x3bc823du, kNumber = 0x89ebcf49u;
    for (ape::XmbNode n = root.FirstChild(kAward); n; n = n.NextSibling(kAward)) {
        Award a;
        n.GetU32(ape::HashName("Name"), &a.name, 0);
        n.GetInt(kNumber, &a.number, -1);
        n.GetU32(0xcebbeb87u /* bronze / silver / gold */, &a.grade, 0);
        Awards().push_back(a);
    }
    return true;
}

namespace {
bool g_full = false;
}

bool License_CheckFullVersion() {
    ape::TraceCall("License_CheckFullVersion");
    g_full = ape::Fs().License() == "full";
    return g_full;
}
bool License_IsFull() { return g_full; }

// ---------------------------------------------------------------- the save's folders
namespace {
int g_slot = -1;   // the current slot (-1: the last used one, found at the first use)
constexpr std::array<const char*, save::kArcades> kOldBoards = {
    "sparkrunner_scores.dat", "systemcracker_scores.dat", "alterego_scores.dat"};

std::filesystem::path savesRoot() {
    const std::string& user = ape::Config().userDir;
    return (user.empty() ? std::filesystem::path(".") : std::filesystem::path(user)) / "Saves";
}
std::filesystem::path slotDir(int slot) {
    char n[16];
    std::snprintf(n, sizeof n, "SAVE_%02d", slot);
    return savesRoot() / n;
}
int slotOf(const std::filesystem::path& dir) {
    const std::string n = dir.filename().string();
    if (n.size() < 7 || !n.starts_with("SAVE_") || (n.size() > 7 && n[5] == '0')) return -1;
    int slot = -1;
    const auto [end, ec] = std::from_chars(n.data() + 5, n.data() + n.size(), slot);
    return ec == std::errc{} && end == n.data() + n.size() && slot >= 0 &&
           slot < std::numeric_limits<int>::max() && n[5] != '-' ? slot : -1;
}
// The first builds used a single save. Slot 1 is directory SAVE_00.
void migrateLegacy() {
    std::error_code ec;
    const std::filesystem::path root = savesRoot(), old = root / "save.dat";
    const auto target = slotDir(0);
    if (!std::filesystem::exists(old, ec) || std::filesystem::exists(target / "save.dat", ec) || ec) return;
    std::filesystem::create_directories(target, ec);
    if (ec) return;
    for (const char* f : kOldBoards) {
        if (std::filesystem::exists(root / f, ec))
            std::filesystem::copy_file(root / f, target / f, std::filesystem::copy_options::skip_existing, ec);
        if (ec) return;
    }
    std::filesystem::rename(old, target / "save.dat", ec);
    if (!ec) ape::Log("save: the old Saves/save.dat moved to %s", target.string().c_str());
}
int readLastSlot() {
    std::ifstream f(savesRoot() / "last_slot.txt");
    int s = -1;
    if (f >> s && s >= 0 && s < std::numeric_limits<int>::max()) return s;
    return -1;
}
void ensureSlot() {
    migrateLegacy();
    if (g_slot >= 0) return;
    g_slot = save::LastSlot();
    if (g_slot < 0) g_slot = 0;
}
} // namespace

std::filesystem::path SaveData_Root() { return savesRoot(); }

void SaveData_Init() {
    ape::ApeFile_LoadWhole("System/Save/ICON0.PNG");   // the save icon (shown in the PS3's save list; kept for parity)
    std::error_code ec;
    std::filesystem::create_directories(savesRoot(), ec);
    migrateLegacy();
}

// ---------------------------------------------------------------- achievements (the PS3's trophies)
// The original's trophy thread (NPWR04194) -> ape-common/trophies: the set from the install, the progress in
// <saves>/trophies.json, the popup, the list, the ShadowNet sync (docs/TROPHIES.md). Only Bentley-Release's Game_Init
// turns it on: as Sly 4's hacking-mission guest the same award checks run against the Hackpack's save block and must
// not unlock Sly 4's trophies.
namespace {
bool g_trophiesOn = false;
}
void Achievements_Init() {}

std::string Trophies_Language() {
    const Language& l = Language_Get();
    for (const auto& d : cane::settings::kHackpackLanguages)
        if (!std::strcmp(d.strings, l.strings)) {
            std::string code = d.code;
            if (d.region && std::strcmp(d.region, "ES")) code += std::string("-") + d.region;   // en-GB, pt-BR (Spain's: "es")
            return code;
        }
    return "en";
}

void Trophies_Init() {
    const std::string& user = ape::Config().userDir;
    if (user.empty()) return;
    ape::trophies::Config c;
    c.game = "hackpack";
    c.dataDir = std::filesystem::path(ape::Config().dataDir);
    c.userDir = std::filesystem::path(user);
    c.language = [] { return Trophies_Language(); };
    c.fonts = {"FontDetail", "FontMinigames", "FontBicom", "FontCopyright"};
    ape::trophies::Init(c);
    g_trophiesOn = true;
    // (the first builds kept the award numbers in <user>/achievements.txt: into the trophy file once)
    const std::filesystem::path old = std::filesystem::path(user) / "achievements.txt";
    std::error_code ec;
    if (std::filesystem::exists(old, ec)) {
        std::ifstream in(old);
        for (int n; in >> n;) ape::trophies::Unlock(n);
        in.close();
        std::filesystem::rename(old, std::filesystem::path(user) / "achievements.txt.imported", ec);
    }
}

void Achievements_Unlock(int awardNumber) {
    if (!g_trophiesOn) return;
    ape::TraceCall("Achievements_Unlock", "%d", awardNumber);
    const auto& t = save::Trophies();
    if (ape::trophies::Unlock(awardNumber) && awardNumber >= 0 && size_t(awardNumber) < t.size())
        ape::Log("achievement %d (%s) at frame %d", awardNumber, t[size_t(awardNumber)].award, ape::Frame());
}

// ---------------------------------------------------------------- the save block
namespace save {
namespace {
using Boards = std::array<std::string, kArcades>;
std::vector<uint8_t> g_data;
Boards g_boards;
bool g_loaded = false;
uint32_t g_generation = 0;

ape::TuneRef s_awardsEnable("Game.Awards.enable"), s_games1("Game.Awards.numGamesUnlock1"), s_games2("Game.Awards.numGamesUnlock2"),
    s_qb1("Game.Awards.numQuestionBlocksUnlock1"), s_qb2("Game.Awards.numQuestionBlocksUnlock2"), s_prize1("Game.Awards.numPrizesUnlock1"),
    s_prize2("Game.Awards.numPrizesUnlock2"), s_prize3("Game.Awards.numPrizesUnlock3"), s_prize4("Game.Awards.numPrizesUnlock4"),
    s_tokens1("Game.Awards.numTokens1"), s_tokens2("Game.Awards.numTokens2"), s_high1("Game.Awards.numHighScores1"),
    s_high2("Game.Awards.numHighScores2"), s_masks("Game.Awards.numMasks");

// FUN_00079fd0's table (0xcde5b0: 41 name hashes into kTable + i x 8), as the original's new-game block has them (RPCS3
// prog1's peek of GameApp+0x50 after New Game)
const uint32_t kNewGameTable[41] = {
    0xa70c9716, 0xe3def6b5, 0x467b8c48, 0x2e01e5eb, 0x95841725, 0x2291a3c2,
    0xc201a536, 0x59cc1b15, 0x74c12935, 0xbf4b1637, 0x350d543b, 0x63910843,
    0x716016c8, 0x85ea7462, 0xde07516f, 0x2986d493, 0xf285665b, 0xc9a34d20,
    0xc25ed889, 0xf4596eec, 0x4a2ad4ea, 0xfca16eef, 0xaeae3f00, 0xbc676503,
    0xacaa7e76, 0x1d17219b, 0xfe492072, 0xd44b7705, 0x29e1a78c, 0xa3907718,
    0xe3541252, 0xf69e553b, 0x3feedcaf, 0xfac4f502, 0xc7b84d81, 0x4192876d,
    0x1ad96e63, 0x40556837, 0x46c660f7, 0xa0355efb, 0x0c44f02d,
};

void ensure() {
    if (g_data.size() != kSize) g_data.assign(kSize, 0);
}
size_t recordAt(int arcade, int cell) { return kRecords + (size_t(arcade) * kCells + size_t(cell)) * kRecordSize; }

std::vector<CellDef> g_cells[kArcades];
bool g_cellsLoaded = false;
void loadCells() {
    if (g_cellsLoaded) return;
    g_cellsLoaded = true;
    ape::XmbDoc doc("Scripts/Levels/UI/Frontend/LevelParams.xml");
    if (!doc.Load()) return;
    const ape::XmbNode lp = doc.Root(0);
    const ape::XmbNode mech = lp ? lp.FirstChild("Mechanic") : ape::XmbNode();
    auto str = [](const ape::XmbNode& n, const char* a) {
        const char* s = n.GetString(a);
        return std::string(s ? s : "");
    };
    for (ape::XmbNode ar = mech ? mech.FirstChild("arcade") : ape::XmbNode(); ar; ar = ar.NextSibling("arcade")) {
        int32_t idx = 0;
        ar.GetInt(ape::HashName("ArcadeIndex"), &idx, 0);
        if (idx < 0 || idx >= kArcades) continue;
        std::vector<CellDef>& v = g_cells[idx];
        v.clear();   // (an arcade may appear twice: the last, complete one wins)
        for (ape::XmbNode g = ar.FirstChild("Game"); g; g = g.NextSibling("Game")) {
            CellDef c;
            c.secret = str(g, "Job") == "?";
            int32_t i = 0;
            g.GetInt(ape::HashName("Coins"), &i, 0), c.coins = i;
            g.GetInt(ape::HashName("PrizeCoins"), &i, 0), c.prizeCoins = i;
            g.GetInt(ape::HashName("Locked"), &i, 1), c.locked = i != 0;
            const std::string pkg = str(g, "PrizePackage");
            c.package = pkg.empty() ? 0 : ape::HashName(pkg);
            for (ape::XmbNode ch = g.FirstChild("challenge"); ch; ch = ch.NextSibling("challenge"))
                c.types.push_back(str(ch, "Type")), c.classes.push_back(str(ch, "class")), ++c.challenges;
            v.push_back(c);
        }
    }
}
} // namespace

const std::vector<CellDef>& Cells(int arcade) {
    loadCells();
    static const std::vector<CellDef> none;
    return arcade >= 0 && arcade < kArcades ? g_cells[arcade] : none;
}

std::vector<uint8_t>& Data() {
    ensure();
    return g_data;
}
bool Loaded() { return g_loaded; }
uint32_t Generation() { return g_generation; }
void MarkChanged() { ++g_generation; }
uint8_t U8(size_t off) {
    ensure();
    return off < kSize ? g_data[off] : 0;
}
uint32_t U32(size_t off) {
    ensure();
    if (off + 4 > kSize) return 0;
    return uint32_t(g_data[off]) << 24 | uint32_t(g_data[off + 1]) << 16 | uint32_t(g_data[off + 2]) << 8 | g_data[off + 3];
}
void SetU8(size_t off, uint8_t v) {
    ensure();
    if (off < kSize) g_data[off] = v;
}
void SetU32(size_t off, uint32_t v) {
    ensure();
    if (off + 4 > kSize) return;
    for (int k = 0; k < 4; ++k) g_data[off + size_t(k)] = uint8_t(v >> (24 - 8 * k));
}

// FUN_00079fd0: a new game's block
void New() {
    g_data.assign(kSize, 0);
    g_boards = {};
    static const uint8_t kHead[6] = {0x00, 0x01, 0x00, 0x01, 0x00, 0x01};   // [0] 0xe96e84, [1] 0xd05a60, u16 0xd05a61, u16 1 (RPCS3: 0 1 1 1)
    std::memcpy(g_data.data(), kHead, sizeof kHead);
    static const uint32_t kPartNames[6] = {0x0021c5e0 /* Head */, 0x001f31a2 /* body */, 0x041555c4 /* Hands */,
                                           0x936ff31d /* Thighs */, 0x03c72ba1 /* Boots */, 0x03d69f9c /* Crook */};
    for (int i = 0; i < 6; ++i) SetU32(kParts + size_t(i) * 8, kPartNames[i]);
    for (int i = 0; i < 41; ++i) SetU32(kTable + size_t(i) * 8, kNewGameTable[i]);
    // the local high-score tables: 5000 .. 1000 by BTLY SLYC MURR CARM DIMI; jobs 6 .. 11 their own scores
    static const char* kNames[5] = {"BTLY", "SLYC", "MURR", "CARM", "DIMI"};
    static const uint32_t kSpecial[6][5] = {{25000, 20000, 18000, 15000, 10000}, {20000, 18000, 15000, 12000, 10000},
                                            {4500, 4000, 3500, 3000, 2000},       {4000, 3700, 3500, 3000, 2000},
                                            {1000, 800, 700, 600, 500},          {4500, 4000, 3500, 3000, 2000}};
    for (int b = 0; b < kBoardCount; ++b) {
        const size_t o = kBoards + size_t(b) * kBoardSize;
        for (int k = 0; k < 5; ++k) {
            SetU32(o + size_t(k) * 4, b >= 6 && b <= 11 ? kSpecial[b - 6][k] : uint32_t(5000 - 1000 * k));
            std::memcpy(&g_data[o + 0x14 + size_t(k) * 4], kNames[k], 4);
        }
    }
    g_loaded = true;
    ++g_generation;
}

Record GetRecord(int arcade, int cell) {
    Record r;
    if (arcade < 0 || arcade >= kArcades || cell < 0 || cell >= kCells) return r;
    const size_t o = recordAt(arcade, cell);
    r.bits = U8(o), r.opened = U8(o + 1) != 0, r.coins = U32(o + 4), r.package = U32(o + 8);
    return r;
}
void SetRecord(int arcade, int cell, const Record& r) {
    if (arcade < 0 || arcade >= kArcades || cell < 0 || cell >= kCells) return;
    const size_t o = recordAt(arcade, cell);
    SetU8(o, r.bits), SetU8(o + 1, r.opened ? 1 : 0), SetU32(o + 4, r.coins), SetU32(o + 8, r.package);
}
int Tokens(int arcade) {
    int n = 0;
    for (int c = 0; c < kCells; ++c) {
        const Record r = GetRecord(arcade, c);
        if (r.opened) n += int(r.coins);
        for (int b = 0; b < 5; ++b) n += (r.bits >> b) & 1;
    }
    return n;
}
int TotalTokens() { return Tokens(0) + Tokens(1) + Tokens(2); }
int MaxTokens(int arcade) {
    int n = 0;
    for (const CellDef& c : Cells(arcade)) n += c.challenges + c.prizeCoins;
    return n;
}
bool PrizeUnwrapped(int x, int y) {
    if (x < 0 || x >= kPrizeX || y < 0 || y >= kPrizeY) return false;
    return U8(kPrizeFlags + size_t(x) * 5 + size_t(y)) != 0;
}
void SetPrizeUnwrapped(int x, int y) {
    if (x < 0 || x >= kPrizeX || y < 0 || y >= kPrizeY || PrizeUnwrapped(x, y)) return;
    SetU8(kPrizeFlags + size_t(x) * 5 + size_t(y), 1);
    SetU32(kPrizesUnwrapped, U32(kPrizesUnwrapped) + 1);
    CheckAwards();
}
int PrizesUnwrapped() {
    int n = 0;
    for (int i = 0; i < kPrizeX * kPrizeY; ++i) n += U8(kPrizeFlags + size_t(i)) != 0;
    return n;
}
// FUN_0024a420: (the tokens + the prizes + the basement) / (the tokens there are + 65 prizes + 1) x 100
int CompletionPercent() {
    const double have = TotalTokens() + PrizesUnwrapped() + (U8(kBasementSeen) ? 1 : 0);
    const double all = double(MaxTokens(0) + MaxTokens(1) + MaxTokens(2) + 0x41) + 1.0;
    return all > 0 ? int(have / all * 100.0) : 0;
}
bool HasBasementKey() { return U8(kPrizeFlags + 0x49) != 0; }

void ApplyChallenges(int arcade, int cell, uint8_t bits) {
    Record r = GetRecord(arcade, cell);
    const uint8_t fresh = uint8_t(bits & ~r.bits);
    const auto& cells = Cells(arcade);
    if (cell >= 0 && size_t(cell) < cells.size())
        for (int i = 0; i < cells[size_t(cell)].challenges && i < 8; ++i) {
            if (!((fresh >> i) & 1)) continue;
            if (cells[size_t(cell)].types[size_t(i)] == "Score") SetU32(kHighScores, U32(kHighScores) + 1);
            if (cells[size_t(cell)].types[size_t(i)] == "Collect" && cells[size_t(cell)].classes[size_t(i)] == "Masks")
                SetU32(kMasks, U32(kMasks) + 1);
        }
    r.bits |= bits;
    SetRecord(arcade, cell, r);
    CheckAwards();
}

bool OpenCell(int arcade, int cell, bool questionBlock) {
    Record r = GetRecord(arcade, cell);
    if (r.opened) return false;
    r.opened = true;
    const auto& cells = Cells(arcade);
    if (cell >= 0 && size_t(cell) < cells.size() && cells[size_t(cell)].secret)
        r.coins = uint32_t(std::max(0, cells[size_t(cell)].prizeCoins)), r.package = cells[size_t(cell)].package;
    SetRecord(arcade, cell, r);
    const size_t counter = questionBlock ? kQuestionBlocks : kGamesUnlocked;
    SetU32(counter, U32(counter) + 1);
    CheckAwards();
    return true;
}

// ---------------------------------------------------------------- the file
namespace {
std::filesystem::path filePath(int slot) { return slotDir(slot) / "save.dat"; }
constexpr std::string_view kBoardSignature = "HPB1";
constexpr size_t kBoardLimit = 128 * 1024;  // five entries per stage, with room for older dumps
constexpr size_t kMaxSaveSize = kSize + kBoardSignature.size() + kArcades * (4 + kBoardLimit);

bool readFile(const std::filesystem::path& p, std::vector<uint8_t>& out, Boards* boards = nullptr, bool* hasBoards = nullptr) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec)) return false;
    const auto size = std::filesystem::file_size(p, ec);
    if (ec || size < kSize || size > kMaxSaveSize) return false;
    std::ifstream f(p, std::ios::binary);
    out.resize(size_t(size));
    if (!f.read(reinterpret_cast<char*>(out.data()), std::streamsize(size)) ||
        f.peek() != std::char_traits<char>::eof()) return false;
    if (hasBoards) *hasBoards = false;
    if (size == 0x15d0) {
        // the first builds' file (0x15d0 bytes, the records' coins little endian, no package): as the original's
        out.resize(kSize);
        for (size_t o = kRecords; o + kRecordSize <= kRecords + size_t(kArcades * kCells * kRecordSize); o += kRecordSize)
            std::reverse(out.begin() + long(o + 4), out.begin() + long(o + 8));
    } else if (size != kSize) {
        size_t off = kSize + kBoardSignature.size();
        if (off > out.size() || std::memcmp(out.data() + kSize, kBoardSignature.data(), kBoardSignature.size()) != 0)
            return false;
        for (int arcade = 0; arcade < kArcades; ++arcade) {
            if (off + 4 > out.size()) return false;
            const size_t bytes = (size_t(out[off]) << 24) | (size_t(out[off + 1]) << 16) |
                                 (size_t(out[off + 2]) << 8) | size_t(out[off + 3]);
            off += 4;
            if (bytes > kBoardLimit || bytes > out.size() - off) return false;
            if (boards) (*boards)[arcade].assign(reinterpret_cast<const char*>(out.data() + off), bytes);
            off += bytes;
        }
        if (off != out.size()) return false;
        out.resize(kSize);
        if (hasBoards) *hasBoards = true;
    }
    // Earlier direct stage launches wrote zeroed headers in an otherwise usable block.
    if (size != 0x15d0 && out[1] > 1) return false;
    for (size_t o = kRecords; o < kRecords + size_t(kArcades * kCells * kRecordSize); o += kRecordSize) {
        if (out[o + 1] > 1 || out[o + 4] || out[o + 5]) return false;
    }
    return true;
}

std::filesystem::path makeScratch(const std::filesystem::path& parent) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int i = 0; i < 32; ++i) {
        const auto path = parent / (".write-" + std::to_string(stamp) + "-" + std::to_string(i));
        std::error_code ec;
        if (std::filesystem::create_directory(path, ec)) return path;
        if (ec) break;
    }
    return {};
}

bool writeAtomic(const std::filesystem::path& file, const char* data, size_t size) {
    const auto scratch = makeScratch(file.parent_path());
    if (scratch.empty()) return false;
    const auto temp = scratch / "data";
    std::ofstream f(temp, std::ios::binary);
    f.write(data, std::streamsize(size));
    f.close();
    std::error_code ec;
    if (f) std::filesystem::rename(temp, file, ec);
    const bool ok = f && !ec;
    std::filesystem::remove_all(scratch, ec);
    return ok;
}

void rememberSlot() {
    const std::string text = std::to_string(g_slot) + "\n";
    writeAtomic(savesRoot() / "last_slot.txt", text.data(), text.size());
}

void importLegacyBoards() {
    const auto dir = slotDir(g_slot);
    std::vector<std::filesystem::path> imported;
    for (int arcade = 0; arcade < kArcades; ++arcade) {
        const auto path = dir / kOldBoards[arcade];
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) continue;
        const auto bytes = std::filesystem::file_size(path, ec);
        if (ec || bytes > kBoardLimit) continue;
        std::ifstream f(path, std::ios::binary);
        std::string entries(size_t(bytes), '\0');
        if (!f.read(entries.data(), std::streamsize(bytes))) continue;
        g_boards[arcade] = std::move(entries);
        imported.push_back(path);
    }
    if (!imported.empty() && Store("MigrateLeaderboards"))
        for (const auto& path : imported) {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
}
} // namespace

bool Load(int slot) {
    migrateLegacy();
    if (slot == -1) slot = g_slot >= 0 ? g_slot : LastSlot();
    std::vector<uint8_t> b;
    Boards boards;
    bool hasBoards = false;
    if (slot < 0 || !readFile(filePath(slot), b, &boards, &hasBoards)) {
        ape::TraceCall("Save_Load", "slot %d unreadable", slot);
        return false;
    }
    g_data = std::move(b);
    g_boards = std::move(boards);
    g_loaded = true;
    g_slot = slot;
    ++g_generation;
    rememberSlot();
    if (!hasBoards) importLegacyBoards();
    ape::TraceCall("Save_Load", "slot %d tokens %d prizes %d", g_slot, TotalTokens(), PrizesUnwrapped());
    return true;
}

bool Store(const char* why) {
    ensureSlot();
    ensure();
    std::error_code ec;
    std::filesystem::create_directories(slotDir(g_slot), ec);
    if (ec) return false;
    std::string bytes(reinterpret_cast<const char*>(g_data.data()), g_data.size());
    if (std::any_of(g_boards.begin(), g_boards.end(), [](const auto& board) { return !board.empty(); })) {
        bytes += kBoardSignature;
        for (const auto& board : g_boards) {
            for (int shift : {24, 16, 8, 0}) bytes += char(board.size() >> shift);
            bytes += board;
        }
    }
    if (!writeAtomic(filePath(g_slot), bytes.data(), bytes.size())) return false;
    // (ShadowNet, shadownet/saves.h: the launcher describes the slot from this side file)
    shadownet::saves::writeSide(filePath(g_slot),
                                std::to_string(CompletionPercent()) + "% - " + std::to_string(TotalTokens()) + " tokens, " +
                                    std::to_string(PrizesUnwrapped()) + " prizes",
                                {{"percent", CompletionPercent()}, {"coins", TotalTokens()}, {"prizes", PrizesUnwrapped()}},
                                static_cast<int64_t>(std::time(nullptr)));
    rememberSlot();
    ape::TraceCall("Save_Store", "slot %d %s", g_slot, why ? why : "");
    return true;
}

const std::string& Leaderboard(int arcade) {
    static const std::string empty;
    return arcade >= 0 && arcade < kArcades ? g_boards[arcade] : empty;
}

bool StoreLeaderboard(int arcade, std::string entries) {
    if (arcade < 0 || arcade >= kArcades || entries.size() > kBoardLimit) return false;
    std::swap(g_boards[arcade], entries);
    if (Store("Leaderboard")) return true;
    std::swap(g_boards[arcade], entries);
    return false;
}

std::vector<SlotInfo> Slots() {
    migrateLegacy();
    std::vector<SlotInfo> v;
    std::error_code ec;
    for (auto it = std::filesystem::directory_iterator(savesRoot(), ec); it != std::filesystem::directory_iterator{}; it.increment(ec)) {
        const auto& e = *it;
        const int s = slotOf(e.path());
        if (s < 0) continue;
        const auto file = e.path() / "save.dat";
        const auto status = std::filesystem::symlink_status(file, ec);
        if (status.type() == std::filesystem::file_type::not_found) continue;
        SlotInfo info;
        info.slot = s;
        const auto modified = std::filesystem::last_write_time(file, ec);
        if (!ec) info.modified = modified;
        std::vector<uint8_t> b;
        info.readable = readFile(file, b);
        if (!info.readable) {
            v.push_back(std::move(info));
            continue;
        }
        // the details as FUN_0007a970 fills STR_SAVE_DETAILS (the slot's block swapped in for the counts)
        std::swap(b, g_data);
        info.percent = CompletionPercent(), info.tokens = TotalTokens(), info.prizes = PrizesUnwrapped();
        const int ae = Tokens(2), sr = Tokens(0), sc = Tokens(1);
        for (int arcade = 0; arcade < kArcades; ++arcade) {
            const auto& cells = Cells(arcade);
            for (size_t cell = 0; cell < cells.size() && cell < kCells; ++cell) {
                if (cells[cell].secret) continue;
                const unsigned bits = GetRecord(arcade, int(cell)).bits;
                info.challenges[arcade] += std::popcount(bits);
                const auto& types = cells[cell].types;
                const auto win = std::find(types.begin(), types.end(), "Win");
                if (win != types.end() && win - types.begin() < 8)
                    info.stages[arcade] += (bits >> (win - types.begin())) & 1u;
            }
        }
        std::swap(b, g_data);
        const char* fmt = gui::Strings_Get(ape::HashName("STR_SAVE_DETAILS"));
        if (!fmt) fmt = "Game Complete %d%%\nAlter Ego Tokens %d\nSpark Runner Tokens %d\nSystem Cracker Tokens %d\nPrizes %d";
        const int values[] = {info.percent, ae, sr, sc, info.prizes};
        size_t arg = 0;
        for (const char* p = fmt; *p; ++p) {
            if (*p == '%' && p[1] == 'd' && arg < std::size(values)) {
                info.details += std::to_string(values[arg++]);
                ++p;
            } else {
                // French has a literal single percent sign in the authored template.
                info.details += *p;
                if (*p == '%' && p[1] == '%') ++p;
            }
        }
        v.push_back(std::move(info));
    }
    std::sort(v.begin(), v.end(), [](const SlotInfo& a, const SlotInfo& b) {
        return a.modified != b.modified ? a.modified > b.modified : a.slot < b.slot;
    });
    return v;
}
int CurrentSlot() {
    ensureSlot();
    return g_slot;
}
bool CreateSlot() {
    migrateLegacy();
    std::error_code ec;
    std::filesystem::create_directories(savesRoot(), ec);
    if (ec) return false;
    for (int s = 0; s < std::numeric_limits<int>::max(); ++s) {
        if (!std::filesystem::create_directory(slotDir(s), ec)) {
            if (ec && ec != std::errc::file_exists) return false;
            continue;
        }
        const int previousSlot = g_slot;
        const bool previousLoaded = g_loaded;
        const uint32_t previousGeneration = g_generation;
        auto previousData = std::move(g_data);
        auto previousBoards = std::move(g_boards);
        g_slot = s;
        New();
        if (Store("NewGame")) return true;
        g_slot = previousSlot;
        g_loaded = previousLoaded;
        g_generation = previousGeneration;
        g_data = std::move(previousData);
        g_boards = std::move(previousBoards);
        std::filesystem::remove(slotDir(s), ec);
        return false;
    }
    return false;
}

bool DeleteSlot(int slot) {
    if (slot < 0) return false;
    const auto trash = makeScratch(savesRoot());
    if (trash.empty()) return false;
    std::error_code ec;
    std::filesystem::rename(slotDir(slot), trash / "slot", ec);
    const bool ok = !ec;
    std::filesystem::remove_all(trash, ec);
    if (ok) {
        if (g_slot == slot) {
            g_slot = -1;
            g_loaded = false;
            g_data.clear();
            g_boards = {};
            ++g_generation;
        }
        ape::TraceCall("Save_Delete", "slot %d", slot);
    }
    return ok;
}
int LastSlot() {
    const int last = readLastSlot();
    std::vector<uint8_t> data;
    if (last >= 0 && readFile(filePath(last), data)) return last;
    for (const auto& slot : Slots())
        if (slot.readable) return slot.slot;
    return -1;
}

// ---------------------------------------------------------------- trophies
const std::vector<Trophy>& Trophies() {
    // (the Number of Scripts/Awards.xmb = the trophy id of NPWR04194; the names, details and grades are the user's
    // TROPHY.TRP's, installed beside the game: ape-common/trophies)
    static const std::vector<Trophy> t = {
        {"UnlockGame1", "3 grid games unlocked (Game.Awards.numGamesUnlock1)"},
        {"UnlockGame2", "20 grid games unlocked (numGamesUnlock2)"},
        {"UnlockQuestion1", "1 \"?\" block opened (numQuestionBlocksUnlock1)"},
        {"UnlockPrize1", "1 prize unwrapped at the prize counter (numPrizesUnlock1)"},
        {"UnlockPrize2", "15 prizes unwrapped (numPrizesUnlock2)"},
        {"UnlockPrize3", "30 prizes unwrapped (numPrizesUnlock3)"},
        {"CollectAllTokensOneType", "every token of one arcade"},
        {"HighScoreChallenge1", "10 score challenges (numHighScores1)"},
        {"HighScoreChallenge2", "40 score challenges (numHighScores2)"},
        {"MaskChallenge", "30 mask challenges (numMasks)"},
        {"Tokens1", "100 tokens (numTokens1)"},
        {"UnlockQuestion2", "12 \"?\" blocks opened (numQuestionBlocksUnlock2)"},
        {"Tokens2", "300 tokens (numTokens2)"},
        {"UnlockPrize4", "50 prizes unwrapped (numPrizesUnlock4)"},
        {"RockOn", "the basement band (the FrontEnd director's GiveAward in BasementViewLoop)"},
    };
    return t;
}

void GiveAward(const char* name) {
    if (!name || !s_awardsEnable->b) return;
    const uint32_t h = ape::HashName(name);
    for (const Award& a : Awards())
        if (a.name == h && a.number >= 0) return Achievements_Unlock(a.number);
    // (no Awards.xmb: the built-in table, same numbers)
    const auto& t = Trophies();
    for (size_t i = 0; i < t.size(); ++i)
        if (ape::HashName(t[i].award) == h) return Achievements_Unlock(int(i));
}

void CheckAwards() {
    // FUN_0007ec00 / 0007edf0 / 0007eff0 / 0007f6c8 / 0007f8b8: the block's counters against Game.Awards.*
    if (int(U32(kGamesUnlocked)) >= s_games1->i) GiveAward("UnlockGame1");
    if (int(U32(kGamesUnlocked)) >= s_games2->i) GiveAward("UnlockGame2");
    if (int(U32(kQuestionBlocks)) >= s_qb1->i) GiveAward("UnlockQuestion1");
    if (int(U32(kQuestionBlocks)) >= s_qb2->i) GiveAward("UnlockQuestion2");
    if (int(U32(kPrizesUnwrapped)) >= s_prize1->i) GiveAward("UnlockPrize1");
    if (int(U32(kPrizesUnwrapped)) >= s_prize2->i) GiveAward("UnlockPrize2");
    if (int(U32(kPrizesUnwrapped)) >= s_prize3->i) GiveAward("UnlockPrize3");
    if (int(U32(kPrizesUnwrapped)) >= s_prize4->i) GiveAward("UnlockPrize4");
    if (int(U32(kHighScores)) >= s_high1->i) GiveAward("HighScoreChallenge1");
    if (int(U32(kHighScores)) >= s_high2->i) GiveAward("HighScoreChallenge2");
    if (int(U32(kMasks)) >= s_masks->i) GiveAward("MaskChallenge");
    // FUN_0007f3a0: the tokens, and an arcade whose every token is collected
    const int t = TotalTokens();
    if (t >= s_tokens1->i) GiveAward("Tokens1");
    if (t >= s_tokens2->i) GiveAward("Tokens2");
    for (int a = 0; a < kArcades; ++a)
        if (MaxTokens(a) > 0 && Tokens(a) == MaxTokens(a)) return GiveAward("CollectAllTokensOneType");
}

bool SelfTest() {
    static_assert(kRecords + kArcades * kCells * kRecordSize <= kPrizeFlags, "records");
    static_assert(kPrizeFlags + kPrizeX * kPrizeY <= kBoards, "prizes");
    static_assert(kBoards + kBoardCount * kBoardSize == kTable, "boards");
    static_assert(kTable + 64 * 8 == kTail, "table");
    std::vector<uint8_t> keep = g_data;
    const bool loaded = g_loaded;
    New();
    Record r;
    r.bits = 0x1f, r.opened = true, r.coins = 3, r.package = 0x12345678;
    SetRecord(1, 4, r);
    const Record q = GetRecord(1, 4);
    bool ok = q.bits == 0x1f && q.opened && q.coins == 3 && q.package == 0x12345678 && U8(0x200 + (24 + 4) * 12 + 7) == 3;
    ok = ok && Tokens(1) == 8 && U32(kBoards) == 5000 && std::memcmp(&g_data[kBoards + 0x14], "BTLY", 4) == 0;
    ok = ok && U32(kBoards + 6 * kBoardSize) == 25000 && !HasBasementKey();
    SetU8(kPrizeFlags + 14 * 5 + 3, 1);
    ok = ok && HasBasementKey() && PrizeUnwrapped(14, 3) && PrizesUnwrapped() == 1;
    g_data = std::move(keep);
    g_loaded = loaded;
    return ok;
}

} // namespace save
} // namespace game
