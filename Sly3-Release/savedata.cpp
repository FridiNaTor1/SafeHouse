#include "savedata.h"
#include "../platform/save_profile.h"
#include "region.h"
#include "worldglobals.h"

#include "sw.h"
#include "transition.h"
#include "task.h"
#include "trophies.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <unordered_map>

GAMESAVE g_gamesave;
// (debug: a slot's offset in the block; the original's block is D_00468D30, so +0x468D30 is its address there)
unsigned UOffsetInGameSave(const void* pv) { return pv ? unsigned(static_cast<const uint8_t*>(pv) - g_gamesave.ab) : 0u; }

namespace
{
// a trie node (10 bytes in the world file)
struct PENT
{
    int16_t ch;       // the path element's symbol
    int8_t kind;      // -1 inner node; 0, 1, 2, 9, 10 S32, 3 F32, 4 bool (bits when indexed), 5 VECTOR, 6 4 x S32, 7 2 x S32, 8 3 x S32
    uint8_t fIndexed; // the next path element indexes it
    uint16_t ib;      // the value's offset in the save
    uint16_t iChild, iSibling;
};

struct LAYOUT
{
    std::vector<std::pair<int, std::string>> aname;
    std::vector<PENT> aent;
    std::vector<uint8_t> abRecords;
    std::unordered_map<std::string, int> mpnamesym;   // (each name's first symbol in aname: SymFromName's answer)
} s_layout;
WORLD_VALUE(s_layout);   // (PC: moved aside while a kept world loads, worldglobals.h)

// orig 0x1D8720 / 0x233800: a path element's symbol (a name, else a number; the original scans the names for the
// first of the same hash (0x1D8640: h * 33 + toupper) and spelling)
int SymFromName(const std::string& s)
{
    // (the original's scan for the first name of the same hash and spelling, as a lookup: the scripts ask every frame)
    if (const auto it = s_layout.mpnamesym.find(s); it != s_layout.mpnamesym.end()) return it->second;
    return static_cast<int16_t>(std::atoi(s.c_str()));
}

// orig 0x1D7DA0 (the key: the path's symbols, as an option of kind 22 keeps them)
bool FFindEntryKey(const std::vector<int>& akey, const PENT** ppe, int* pn)
{
    const std::vector<PENT>& ae = s_layout.aent;
    if (ae.empty() || ae[0].iChild == 0 || akey.empty()) return false;
    const PENT* pe = &ae[ae[0].iChild];
    *pn = 0;
    std::size_t i = 0;
    for (int guard = 0; guard < 100000; ++guard)
    {
        if (pe->ch == static_cast<int16_t>(akey[i]))
        {
            ++i;
            if (i == akey.size()) { *ppe = pe; return true; }
            if (pe->fIndexed)
            {
                *ppe = pe;
                *pn = akey[i++];
                return i == akey.size();
            }
            if (pe->kind != -1 || !pe->iChild || pe->iChild >= ae.size()) return false;
            pe = &ae[pe->iChild];
        }
        else
        {
            if (!pe->iSibling || pe->iSibling >= ae.size()) return false;
            pe = &ae[pe->iSibling];
        }
    }
    return false;
}

bool FFindEntry(const std::vector<std::string>& apath, const PENT** ppe, int* pn)
{
    std::vector<int> akey;
    for (const std::string& s : apath) akey.push_back(SymFromName(s));
    return FFindEntryKey(akey, ppe, pn);
}

template <typename T> T Rd(std::size_t ib)
{
    T v{};
    if (ib + sizeof(T) <= CB_PROGRESS) std::memcpy(&v, g_gamesave.ab + ib, sizeof(T));
    return v;
}
template <typename T> void Wr(std::size_t ib, const T& v)
{
    if (ib + sizeof(T) <= CB_PROGRESS) std::memcpy(g_gamesave.ab + ib, &v, sizeof(T));
}
}

void SetProgressLayout(const PROGRESS& progress)
{
    s_layout.aname = progress.aname;
    s_layout.mpnamesym.clear();
    for (const auto& [n, name] : s_layout.aname) s_layout.mpnamesym.emplace(name, n);   // (the first one wins)
    if (std::getenv("SLY2N_SYMNAMES"))  // debug: the progress symbols (a task's is its oid)
        for (const auto& [n, name] : progress.aname) std::printf("sym %d %s\n", n, name.c_str());
    s_layout.abRecords = progress.abRecords;
    s_layout.aent.resize(progress.abRecords.size() / 10);
    for (std::size_t i = 0; i < s_layout.aent.size(); ++i)
    {
        const uint8_t* p = progress.abRecords.data() + i * 10;
        PENT& e = s_layout.aent[i];
        std::memcpy(&e.ch, p, 2);
        e.kind = static_cast<int8_t>(p[2]);
        e.fIndexed = p[3];
        std::memcpy(&e.ib, p + 4, 2);
        std::memcpy(&e.iChild, p + 6, 2);
        std::memcpy(&e.iSibling, p + 8, 2);
    }
}

// orig3: 0x21C0F0 ValidateGameSave (Sly 2 0x1D7C80; the same code with the Sly 3 sizes)
void ValidateGameSave()
{
    const std::vector<uint8_t>& ab = s_layout.abRecords;
    if (ab.size() < 10) return;
    int32_t sum = 0;
    for (uint8_t b : ab) sum += b;
    uint16_t n16;
    std::memcpy(&n16, ab.data() + ab.size() - 6, 2);
    const int32_t n = n16;
    int32_t nSave, sumSave;
    std::memcpy(&nSave, g_gamesave.ab + CB_PROGRESS, 4);
    std::memcpy(&sumSave, g_gamesave.ab + CB_PROGRESS + 4, 4);
    if (n == nSave && sum == sumSave) return;
    std::memset(g_gamesave.ab, 0, CB_PROGRESS);
    std::memcpy(g_gamesave.ab + CB_PROGRESS, &n, 4);
    std::memcpy(g_gamesave.ab + CB_PROGRESS + 4, &sum, 4);
}

// orig3: 0x21C198 (the block's identity: the layout's record count and checksum at +0x6800 / +0x6804)
bool FGameSaveIdentityValid(const GAMESAVE& gs)
{
    const std::vector<uint8_t>& ab = s_layout.abRecords;
    if (ab.size() < 10) return false;
    int32_t sum = 0;
    for (uint8_t b : ab) sum += b;
    uint16_t n16;
    std::memcpy(&n16, ab.data() + ab.size() - 6, 2);
    int32_t nSave, sumSave;
    std::memcpy(&nSave, gs.ab + CB_PROGRESS, 4);
    std::memcpy(&sumSave, gs.ab + CB_PROGRESS + 4, 4);
    return int32_t(n16) == nSave && sum == sumSave;
}

// orig3: 0x21D010 (the game record reset: a new game from the title 0x184968 (retain 0), the slot select / commit
// 0x1D1470 / 0x1D1568 (retain 1), a fresh block written 0x1D0478 (retain 0)): with retain and a valid block the 7
// settings keys bound by 0x25B1B8 (SW +0x4198..+0x41B0) are kept, the values cleared (0x6800 bytes), the pads' rumble
// states re-applied (0x18AD58: the caller's ApplyVibrationSetting), then the language (SW +0x4194, "flags" "lang") set to
// the running one (D_0036B120). The pads' camera / vibration keys are not kept (natively they were, menu.cpp before
// audit 4 CORE-12). The block's identity (+0x6800) is left as it was, then stamped (ValidateGameSave).
// (s3-bootfix) gs may be g_gamesave itself (the title's reset, frontend.cpp): the record is then not restored at the
// end. Before, `gs = g_gamesave; g_gamesave = saved` put the old record back: the reset did nothing, the boot's m_ext
// (and Quit Game's) ran with the played game's record (Saves/save1, read at the start): no intro, no title.
void ResetGameSave3(GAMESAVE& gs, bool fRetain)
{
    static const char* const s_asz[7] = {"fAutosaveWarned", "nMixerMode", "uMusicVolume", "uEffectsVolume",
                                         "fUseHeadset", "dxScreenCenter", "dyScreenCenter"};
    const bool fSelf = &gs == &g_gamesave;
    const GAMESAVE saved = g_gamesave;
    g_gamesave = gs;
    CRef akept[7];
    const bool fKeep = fRetain && FGameSaveIdentityValid(g_gamesave);
    if (fKeep)
        for (int i = 0; i < 7; ++i) akept[i] = RefGetProgress({"flags", s_asz[i]});
    std::memset(g_gamesave.ab, 0, CB_PROGRESS);
    ValidateGameSave();
    if (fKeep)
        for (int i = 0; i < 7; ++i)
            if (akept[i].m_tagk != TAGK_Nil) FSetProgress({"flags", s_asz[i]}, akept[i]);
    CRef rLang;
    rLang.SetS32(g_nLang);
    FSetProgress({"flags", "lang"}, rLang);
    if (fSelf) return;
    gs = g_gamesave;
    g_gamesave = saved;
}

namespace
{
CRef RefGetEntry(const PENT* pe, int n)
{
    CRef ref;
    const std::size_t ib = pe->ib;
    switch (pe->kind)
    {
    case 0: case 1: case 2: case 10: case 9: ref.SetS32(Rd<int32_t>(ib + 4u * n)); break;
    case 3: ref.SetF32(Rd<float>(ib + 4u * n)); break;
    case 4:
        // (orig3 0x21C338: a bit of an indexed bool; a non-indexed bool is a whole int (4 bytes: saves written natively
        // with one byte read the same, the other three bytes being 0))
        if (pe->fIndexed) ref.SetBool((Rd<uint8_t>(ib + n / 8) >> (n % 8)) & 1);
        else ref.SetBool(Rd<int32_t>(ib) != 0);
        break;
    case 5: ref.SetVector(glm::vec3(Rd<float>(ib + 16u * n), Rd<float>(ib + 16u * n + 4), Rd<float>(ib + 16u * n + 8))); break;
    // (orig3 0x21C338 cases 6 / 7 / 8: a CLQ (16 bytes, tag 0x1A), an LM (8, 0x1B), an SMP (12, 0x1C))
    case 6: ref.SetClq({Rd<float>(ib + 16u * n), Rd<float>(ib + 16u * n + 4), Rd<float>(ib + 16u * n + 8), Rd<float>(ib + 16u * n + 12)}); break;
    case 7: ref.SetLm({Rd<float>(ib + 8u * n), Rd<float>(ib + 8u * n + 4)}); break;
    case 8: ref.SetSmp({Rd<float>(ib + 12u * n), Rd<float>(ib + 12u * n + 4), Rd<float>(ib + 12u * n + 8)}); break;
    default: break;   // (the original leaves the ref nil)
    }
    return ref;
}

bool FSetEntry(const PENT* pe, int n, const CRef& ref)
{
    const std::size_t ib = pe->ib;
    switch (pe->kind)
    {
    case 0: case 1: case 2: case 9: case 10:
    {
        const int32_t nNew = ref.RefCoerceS32().m_n;
        if (Rd<int32_t>(ib + 4u * n) != nNew) TrophiesChanged();
        Wr<int32_t>(ib + 4u * n, nNew);
        return true;
    }
    case 3: Wr<float>(ib + 4u * n, ref.m_tagk == TAGK_F32 ? ref.m_g : static_cast<float>(ref.m_n)); return true;
    case 4:
    {
        const bool f = ref.m_tagk == TAGK_Bool ? ref.m_bool != 0 : ref.m_n != 0;
        if (pe->fIndexed)
        {
            uint8_t b = Rd<uint8_t>(ib + n / 8);
            if (((b >> (n % 8)) & 1) != int(f)) TrophiesChanged();
            b = f ? (b | (1u << (n % 8))) : (b & ~(1u << (n % 8)));
            Wr<uint8_t>(ib + n / 8, b);
        }
        else
        {
            if ((Rd<int32_t>(ib) != 0) != f) TrophiesChanged();
            Wr<int32_t>(ib, f ? 1 : 0);   // (orig3 0x21C528: the whole int)
        }
        return true;
    }
    case 5:
    {
        const glm::vec3 v = ref.GetVector();
        Wr<float>(ib + 16u * n, v.x);
        Wr<float>(ib + 16u * n + 4, v.y);
        Wr<float>(ib + 16u * n + 8, v.z);
        return true;
    }
    // (orig3 0x21C528 cases 6 / 7 / 8: the value's 16 / 8 / 12 bytes copied)
    case 6:
        for (int i = 0; i < 4; ++i) Wr<float>(ib + 16u * n + 4u * i, ref.m_vector[i]);
        return true;
    case 7:
        for (int i = 0; i < 2; ++i) Wr<float>(ib + 8u * n + 4u * i, ref.m_vector[i]);
        return true;
    case 8:
        for (int i = 0; i < 3; ++i) Wr<float>(ib + 12u * n + 4u * i, ref.m_vector[i]);
        return true;
    default: return false;
    }
}

std::vector<int> AkeyFromS16(const std::vector<int16_t>& an) { return std::vector<int>(an.begin(), an.end()); }
}

// orig 0x001D7ED8
CRef RefGetProgress(const std::vector<std::string>& apath)
{
    const PENT* pe = nullptr;
    int n = 0;
    if (!FFindEntry(apath, &pe, &n) || pe->kind == -1) return CRef();
    return RefGetEntry(pe, n);
}

CRef RefGetProgressKey(const std::vector<int16_t>& akey)
{
    const PENT* pe = nullptr;
    int n = 0;
    if (!FFindEntryKey(AkeyFromS16(akey), &pe, &n) || pe->kind == -1) return CRef();
    return RefGetEntry(pe, n);
}

// orig 0x001D8C10 (0x1D7E80: the address of a path's value in the save; null when the path does not resolve or the
// value is not an int / float: for the players' counters "hpCur" / "mpCur")
int32_t* PnProgressSlot(const std::vector<std::string>& apath)
{
    const PENT* pe = nullptr;
    int n = 0;
    if (!FFindEntry(apath, &pe, &n) || pe->kind == -1) return nullptr;
    switch (pe->kind)
    {
    case 0: case 1: case 2: case 3: case 9: case 10:
        return reinterpret_cast<int32_t*>(g_gamesave.ab + pe->ib + 4u * static_cast<unsigned>(n));
    default: return nullptr;
    }
}

// orig 0x001D80C8
bool FSetProgress(const std::vector<std::string>& apath, const CRef& ref)
{
    const PENT* pe = nullptr;
    int n = 0;
    if (!FFindEntry(apath, &pe, &n) || pe->kind == -1) return false;
    return FSetEntry(pe, n, ref);
}

bool FSetProgressKey(const std::vector<int16_t>& akey, const CRef& ref)
{
    const PENT* pe = nullptr;
    int n = 0;
    if (!FFindEntryKey(AkeyFromS16(akey), &pe, &n) || pe->kind == -1) return false;
    return FSetEntry(pe, n, ref);
}

bool FLoadGameSave(const std::string& path, std::string& error)
{
    std::ifstream in(cane::path(path), std::ios::binary);
    if (!in) { error = "cannot open " + path; return false; }
    GAMESAVE save;
    in.read(reinterpret_cast<char*>(save.ab), CB_GAMESAVE);
    if (in.gcount() != CB_GAMESAVE || in.peek() != std::char_traits<char>::eof()) { error = path + " is not a Sly 3 save slot (0x6808 bytes)"; return false; }
    g_gamesave = save;
    std::printf("flow: save loaded %s\n", path.c_str());   // (tools/progression3.py)
    return true;
}

bool FWriteGameSave(const std::string& path, std::string& error)
{
    return FWriteGameSaveBlock(path, g_gamesave, error);
}

int NSymProgress(const std::string& name) { return SymFromName(name); }

int NGamePercent(const GAMESAVE& gs)
{
    static const int aw[9] = {13, 86, 97, 147, 141, 160, 106, 182, 166};   // (0x2C2DC0)
    static const char* const asz[9] = {"intro", "nightclub", "palace", "temple", "prison", "castle", "train", "sawmill", "blimp"};
    GAMESAVE saved = g_gamesave;
    g_gamesave = gs;
    int sum = 0, total = 0;
    for (int i = 0; i < 9; ++i)
    {
        total += aw[i] * 100;
        const CRef r = RefGetProgress({"episode", asz[i], "percent_complete"});
        if (r.m_tagk == TAGK_S32) sum += r.m_n * aw[i];
    }
    total += 0xD0;
    const int k = SymFromName("fVault");
    for (const PENT& e : s_layout.aent)
    {
        if (e.kind != 4 || e.ch != k) continue;
        const uint8_t* pv = gs.ab + e.ib;
        if (e.fIndexed)
        {
            for (int j = 0; j < e.fIndexed; ++j)
                if (e.ib + j / 8 < CB_GAMESAVE && (pv[j / 8] & (1 << (j % 8)))) sum += 0x1A;
        }
        else if (e.ib < CB_GAMESAVE && *pv) sum += 0x1A;
    }
    g_gamesave = saved;
    if (sum == 0) return 0;
    if (sum == total) return 100;
    return std::max(1, std::min(sum * 100 / total, 99));
}

bool UpdateGameTimers3(float dt);   // game/task3.cpp (false: not Sly 3's scripts)
// orig: 0x00161478 func_00161478 (UpdateTasks, from UpdateClock 0x14D0B8 when not paused): the play times
void UpdateGameTimers(float dt)
{
    const CRef r = RefGetProgress({"dt"});
    if (r.m_tagk == TAGK_F32)
    {
        CRef w;
        w.SetF32(r.m_g + dt);
        FSetProgress({"dt"}, w);
    }
    // (Sly 3, orig3 0x185088: the episode's "dt" under Sly 3's names (0x150600: "Intro" .. "Isle"), not in the
    // two-player games (D_0036DBE0 == 2) nor in world 0; the current job's "time_played" (+0xA8) while a pad is in use
    // (game/task3.cpp UpdateJobTime3). The Sly 2 names below have no key in Sly 3's layout: no episode's time counted.)
    if (UpdateGameTimers3(dt)) return;
    // the current episode's (SW +0x3B58[i]: "episode" <name> "dt")
    static const char* const s_asz[9] = {"intro", "nightclub", "palace", "temple", "prison", "castle", "train", "sawmill", "blimp"};
    const unsigned i = static_cast<unsigned>(IepisodeCur());
    if (i < 9)
    {
        const CRef re = RefGetProgress({"episode", s_asz[i], "dt"});
        if (re.m_tagk == TAGK_F32)
        {
            CRef w;
            w.SetF32(re.m_g + dt);
            FSetProgress({"episode", s_asz[i], "dt"}, w);
        }
    }
    // the current job's time (SW +0x3B0C +0xA4 while JOY +0x1020, the seconds since the pad was used, is under 10)
    UpdateJobTimer(dt);
}

// orig: 0x001D84B0 func_001D84B0: the record copied for a card slot, every "from_memcard" value set (the tasks
// loaded from a card know it)
void CopyGameSaveForSlot(GAMESAVE& gs)
{
    gs = g_gamesave;
    int k = -1;
    for (const auto& [n, name] : s_layout.aname)
        if (name == "from_memcard") k = n;
    if (k == -1) return;
    for (const PENT& e : s_layout.aent)
        if (e.ch == k && e.ib < CB_GAMESAVE) gs.ab[e.ib] = 1;
}

bool FWriteGameSaveBlock(const std::string& path, const GAMESAVE& gs, std::string& error, bool createOnly)
{
    namespace fs = std::filesystem;
    const auto file = cane::path(path);
    const auto folder = file.parent_path();
    std::error_code ec;
    if (!folder.empty()) fs::create_directories(folder, ec);
    if (ec) { error = "cannot create save folder for " + path; return false; }

    if (!createOnly) cane::setAsideOtherGameSave(file, 0x5408, cane::GameId::Sly2);
    // Never open the destination for truncation. An unreadable slot is not an empty slot.
    const auto status = fs::symlink_status(file, ec);
    const bool fresh = status.type() == fs::file_type::not_found;
    if (!fresh && (ec || createOnly || !fs::is_regular_file(status)
                   || fs::file_size(file, ec) != CB_GAMESAVE || ec))
    {
        error = "existing save left intact: " + path;
        return false;
    }

    // Stage on the same volume. Only remove files inside a folder we just created.
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto stage = folder / (".slot-" + std::to_string(stamp));
    const auto temporary = stage / "block";
    if (!fs::create_directory(stage, ec)) { error = "cannot stage " + path; return false; }
    std::ofstream out(temporary, std::ios::binary);
    out.write(reinterpret_cast<const char*>(gs.ab), CB_GAMESAVE);
    out.close();
    bool ok = out && fs::file_size(temporary, ec) == CB_GAMESAVE && !ec;
    if (ok && fresh)
    {
        // A second process may have created the slot since the card was scanned.
#ifdef _WIN32
        ok = MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
#elif defined(__SWITCH__)
        ok = !fs::exists(file, ec) && !ec && cane::atomicReplace(temporary, file);
#else
        fs::create_hard_link(temporary, file, ec);
        ok = !ec;
        // Android's shared storage and exFAT/FAT cards have no hard links: check for the slot, then rename.
        if (!ok && ec != std::errc::file_exists)
            ok = !fs::exists(file, ec) && !ec && cane::atomicReplace(temporary, file);
#endif
    }
    else if (ok) ok = cane::atomicReplace(temporary, file);
    fs::remove(temporary, ec);
    fs::remove(stage, ec);
    if (!ok) { error = "cannot commit save " + path; return false; }
    std::printf("flow: save written %s\n", path.c_str());   // (tools/progression3.py)
    return true;
}

std::string StrProgressKey(const std::vector<int16_t>& akey)
{
    std::string str;
    for (int16_t n : akey)
    {
        std::string name = std::to_string(n);
        for (const auto& [k, sz] : s_layout.aname)
            if (k == n) name = sz;
        str += (str.empty() ? "" : ".") + name;
    }
    return str;
}

// (QoL Replay Jobs: savedata.h)
void MergeProgressKeepDone(GAMESAVE& gs, const GAMESAVE& gsKeep)
{
    const std::vector<PENT>& ae = s_layout.aent;
    if (ae.empty() || ae[0].iChild == 0 || ae[0].iChild >= ae.size()) return;
    auto name = [](int16_t ch) -> std::string {
        for (const auto& [n, str] : s_layout.aname)
            if (static_cast<int16_t>(n) == ch) return str;
        return std::string();
    };
    auto rd32 = [](const GAMESAVE& g, size_t ib) { int32_t n = 0; if (ib + 4 <= CB_PROGRESS) std::memcpy(&n, g.ab + ib, 4); return n; };
    auto wr32 = [](GAMESAVE& g, size_t ib, int32_t n) { if (ib + 4 <= CB_PROGRESS) std::memcpy(g.ab + ib, &n, 4); };
    auto fInt = [](const PENT& e) { return !e.fIndexed && (e.kind == 0 || e.kind == 1 || e.kind == 2 || e.kind == 9 || e.kind == 10); };
    auto maxInt = [&](const PENT& e) { if (fInt(e)) wr32(gs, e.ib, std::max(rd32(gs, e.ib), rd32(gsKeep, e.ib))); };
    auto keepInt = [&](const PENT& e) { if (fInt(e)) wr32(gs, e.ib, rd32(gsKeep, e.ib)); };
    auto orBool = [&](const PENT& e) { if (e.kind == 4 && !e.fIndexed) wr32(gs, e.ib, (rd32(gs, e.ib) || rd32(gsKeep, e.ib)) ? 1 : 0); };   // (a 4-byte bool)
    auto forChildren = [&](const PENT& e, const std::function<void(const PENT&, const std::string&)>& fn) {
        if (e.kind != -1 || e.fIndexed || !e.iChild || e.iChild >= ae.size()) return;
        for (size_t i = e.iChild, guard = 0; i && i < ae.size() && guard < ae.size(); i = ae[i].iSibling, ++guard) fn(ae[i], name(ae[i].ch));
    };
    for (size_t i = ae[0].iChild, guard = 0; i && i < ae.size() && guard < ae.size(); i = ae[i].iSibling, ++guard)
    {
        const PENT& e = ae[i];
        const std::string str = name(e.ch);
        if (str.size() > 3 && (str[0] == 't' || str[0] == 'm') && std::isdigit(static_cast<unsigned char>(str[1])) && str[2] == '_')
            forChildren(e, [&](const PENT& c, const std::string& s) {
                if (s == "state" || s == "complete_count" || s == "focus_count") maxInt(c);
                else if (s == "is_complete") orBool(c);
            });
        else if (str == "episode")
            forChildren(e, [&](const PENT& ep, const std::string&) {
                forChildren(ep, [&](const PENT& c, const std::string& s) { if (s == "percent_complete") maxInt(c); });
            });
        else if (str == "episodeBest") maxInt(e);
        else if (str == "widCurrent" || str == "episodeCurrent" || str == "oidPoCurrent") keepInt(e);
    }
}

// orig3: 0x21C860 (the challenge start 0x283BB0's reset of the save: every entry named focus_count / complete_count /
// state / time_played / suck_value (4 bytes) and is_complete / from_memcard (1 byte) zeroed; the rest kept)
void ClearProgressTaskFields(GAMESAVE& gs)
{
    auto sym = [](const char* sz) {
        const auto it = s_layout.mpnamesym.find(sz);
        return it == s_layout.mpnamesym.end() ? -2 : it->second;
    };
    const int focus = sym("focus_count"), complete = sym("is_complete"), time = sym("time_played"), suck = sym("suck_value");
    const int completions = sym("complete_count"), state = sym("state"), fromCard = sym("from_memcard");
    for (const PENT& e : s_layout.aent)
    {
        if (e.ch == -1) continue;
        const bool f4 = e.ch == focus || e.ch == completions || e.ch == state || e.ch == time || e.ch == suck;
        const bool f1 = e.ch == complete || e.ch == fromCard;
        if (f4 && e.ib + 4 <= CB_PROGRESS) std::memset(gs.ab + e.ib, 0, 4);
        else if (f1 && e.ib < CB_PROGRESS) gs.ab[e.ib] = 0;
    }
}
