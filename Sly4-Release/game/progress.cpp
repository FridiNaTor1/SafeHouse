// Sly 4's progression state and the original's rules on it. See progress.h and notes/SAVE.md.
#include "progress.h"
#include "awards.h"
#include "data.h"
#include "debug.h"

#include "gui/string_table.h"
#include "name_hash.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace cane::sly4::progress {
namespace {

using json = nlohmann::json;

Catalog g_data;
bool g_ready = false;
State g_state;
bool g_loaded = false;
bool g_dirty = false;

std::string attr(const ape::XmbNode& n, uint32_t hash) {
    const char* v = n.GetString(hash);
    return v ? v : "";
}
std::string attr(const ape::XmbNode& n, const char* name) { return attr(n, ape::HashName(name)); }
// a number attribute (the installed XMB keeps most as strings: cost="100", EpisodeWeight="18")
float number(const ape::XmbNode& n, uint32_t hash, float def) {
    if (const char* s = n.GetString(hash)) {
        char* end = nullptr;
        const float v = std::strtof(s, &end);
        return end != s ? v : def;
    }
    float v = def;
    n.GetFloat(hash, &v, def);
    return v;
}
std::string xmbPath(std::string path) {
    if (path.size() > 4 && path.compare(path.size() - 4, 4, ".xml") == 0) path.back() = 'b';
    return path;
}
std::string squash(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// the episode attributes FUN_002db968 reads (names from their hashes where recovered)
constexpr uint32_t kBottleCount = 0x16c4fd27u;   // default 30 (DAT_00f64c24)
constexpr uint32_t kJobWeight = 0x26046c55u, kMaskWeight = 0xe5505464u, kBottleWeight = 0x6e38d7beu,
                   kTreasureWeight = 0xf2cc49e7u, kSafeWeight = 0x1b345045u;
constexpr uint32_t kMask = 0x0023feecu, kTreasure = 0x811b12afu, kSafe = 0x904bed3cu;
constexpr uint16_t kCostumeFlag = 0x20;   // the episode flags (block 0x1a0 + 4e): its costume unlocked (FUN_002e2740)
constexpr uint32_t kJobLevel = 0x53b55808u, kUpgradeJob = 0xc87d4dfcu;
// the defaults (FUN_002e7a6c: Game.Episode.CompletionFormula.*)
constexpr float kDefJobWeight = 85, kDefMaskWeight = 3, kDefBottleWeight = 8, kDefTreasureWeight = 3, kDefSafeWeight = 1;
constexpr int kDefBottles = 30;

struct Weights {
    float job = kDefJobWeight, mask = kDefMaskWeight, bottle = kDefBottleWeight, treasure = kDefTreasureWeight,
          safe = kDefSafeWeight;
};
std::vector<Weights> g_weights;   // (per episode)

int64_t now() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// a new game's arcade tables (FUN_000ade04: 5000..1000 by BTLY SLYC MURR CARM DIMI; boards 6..11 their own scores)
std::vector<ArcadeBoard> defaultArcade() {
    static const char* kNames[5] = {"BTLY", "SLYC", "MURR", "CARM", "DIMI"};
    static const std::map<int, std::array<uint32_t, 5>> kScores = {
        {6, {25000, 20000, 18000, 15000, 10000}}, {7, {20000, 18000, 15000, 12000, 10000}},
        {8, {4500, 4000, 3500, 3000, 2000}},      {9, {4000, 3700, 3500, 3000, 2000}},
        {10, {1000, 800, 700, 600, 500}},          {11, {4500, 4000, 3500, 3000, 2000}},
    };
    std::vector<ArcadeBoard> boards(64);
    for (size_t b = 0; b < boards.size(); ++b)
        for (int i = 0; i < 5; ++i) {
            boards[b].scores[size_t(i)] = uint32_t(5000 - 1000 * i);
            boards[b].names[size_t(i)] = kNames[i];
            if (auto it = kScores.find(int(b)); it != kScores.end()) boards[b].scores[size_t(i)] = it->second[size_t(i)];
        }
    return boards;
}

EpisodeProgress& ep(const std::string& id) { return g_state.episodes[id]; }

// FUN_002db70c: the episode's jobs in its current group become available, earlier groups' complete
void openGroup(const EpisodeInfo& e) {
    EpisodeProgress& p = ep(e.id);
    if (p.group < 0) return;
    for (int ji : e.jobs) {
        const JobInfo& j = g_data.jobs[size_t(ji)];
        JobState& s = g_state.jobs[j.id];
        if (j.group == p.group) {
            if (s != JobState::Complete) s = JobState::Available;
        } else if (j.group < p.group && s != JobState::Complete) {
            s = JobState::Complete;
        }
    }
}

int popcount(uint64_t v) { return std::popcount(v); }

}  // namespace

ArcadeBoard DefaultArcadeBoard(int board) {
    static const std::vector<ArcadeBoard> boards = defaultArcade();
    return board >= 0 && size_t(board) < boards.size() ? boards[size_t(board)] : ArcadeBoard{};
}

const EpisodeInfo* Catalog::Episode(const std::string& id) const {
    const int i = EpisodeIndex(id);
    return i < 0 ? nullptr : &episodes[size_t(i)];
}
const JobInfo* Catalog::Job(const std::string& id) const {
    const int i = JobIndex(id);
    return i < 0 ? nullptr : &jobs[size_t(i)];
}
int Catalog::EpisodeIndex(const std::string& id) const {
    for (size_t i = 0; i < episodes.size(); ++i)
        if (ape::HashName(episodes[i].id) == ape::HashName(id)) return int(i);
    return -1;
}
int Catalog::JobIndex(const std::string& id) const {
    for (size_t i = 0; i < jobs.size(); ++i)
        if (ape::HashName(jobs[i].id) == ape::HashName(id)) return int(i);
    return -1;
}

void Init(const Assets& assets, int maxCoins) {
    g_data = Catalog{};
    g_weights.clear();
    g_data.maxCoins = maxCoins > 0 ? maxCoins : 999999;
    try {
        // the levels' registry names -> paths
        const auto registry = readXmb(assets, "Scripts/Sly4Levels.xmb");
        for (auto table = registry.FindRoot("AssetBuilderConfig").FirstChild(); table; table = table.NextSibling())
            for (auto l = table.FirstChild("Level"); l; l = l.NextSibling("Level"))
                if (!attr(l, "Name").empty()) g_data.levelPaths[attr(l, "Name")] = attr(l, "path");
        // the episodes in the original's order (Scripts/Episodes.xmb <Episode File GameFlow>)
        const auto master = readXmb(assets, "Scripts/Episodes.xmb");
        for (auto f = master.FindRoot("MasterEpisodes").FirstChild("Episode"); f; f = f.NextSibling("Episode")) {
            const std::string file = xmbPath(attr(f, "File"));
            if (file.empty() || !assets.contains(file)) continue;
            bool flow = true;
            f.GetBool(ape::HashName("GameFlow"), &flow, true);
            const auto doc = readXmb(assets, file);
            for (auto e = doc.FindRoot("Episode"); e; e = e.NextSibling("Episode")) {
                EpisodeInfo info;
                Weights w;
                info.id = attr(e, "iD"), info.title = attr(e, "Name"), info.costume = attr(e, "DisguiseDef");
                info.hideout = attr(e, "LevelHideout"), info.gameFlow = flow;
                info.afterJob = attr(e, 0xc9f8b7b3u), info.hub = attr(e, 0xaf980af1u);
                info.startMovie = attr(e, 0xbfe8d40eu), info.endMovie = attr(e, 0x9642f735u);
                info.timePeriod = attr(e, 0x7cdba6ceu), info.abbrev = attr(e, 0x72ac4ca2u);
                info.weight = number(e, ape::HashName("EpisodeWeight"), 0);
                info.bottles = int(number(e, kBottleCount, float(kDefBottles)));
                if (info.bottles < 0 || info.bottles > 32) info.bottles = kDefBottles;   // (the block keeps 32 bits)
                w.job = number(e, kJobWeight, kDefJobWeight), w.mask = number(e, kMaskWeight, kDefMaskWeight);
                w.bottle = number(e, kBottleWeight, kDefBottleWeight), w.treasure = number(e, kTreasureWeight, kDefTreasureWeight);
                w.safe = number(e, kSafeWeight, kDefSafeWeight);
                for (auto c = e.FirstChild(); c; c = c.NextSibling()) {
                    const uint32_t k = c.NameHash();
                    if (k == ape::HashName("Level")) info.levels.push_back(attr(c, "Name"));
                    else if (k == kMask) info.masks.push_back(attr(c, "SpawnerName"));
                    else if (k == kTreasure) {
                        info.treasures.push_back(attr(c, "SpawnerName"));
                        info.treasureTitles.push_back(attr(c, "Title")), info.treasureDescs.push_back(attr(c, "desc"));
                    } else if (k == kSafe) {
                        info.safe = attr(c, "SpawnerName");
                        info.safeTitle = attr(c, "Title"), info.safeDesc = attr(c, "desc");
                    }
                }
                const int ei = int(g_data.episodes.size());
                for (auto j = e.FirstChild("Job"); j; j = j.NextSibling("Job")) {
                    JobInfo job;
                    job.id = attr(j, "iD"), job.title = attr(j, "Name"), job.character = attr(j, "associatedDef");
                    job.script = xmbPath(attr(j, "jobScript"));
                    job.level = attr(j, kJobLevel);
                    if (job.level.empty() && !info.levels.empty()) job.level = info.levels.front();
                    job.group = int(number(j, ape::HashName("UnlockGroup"), 0));
                    job.next = attr(j, 0xc9f8b7b3u), job.endSpawn = attr(j, 0x41299858u);
                    job.marker = attr(j, "MarkerDef"), job.onComplete = attr(j, 0xa3a3941fu);
                    job.movie = attr(j, 0xef8a6b87u), job.desc = attr(j, "desc");
                    // (the loading screen's job hints, $HINT_<episode abbrev>_<job abbrev>_%03d)
                    job.abbrev = attr(j, 0x72ac4ca2u);
                    job.hints = int(number(j, 0xbe8b7b06u, 0));
                    job.hintChance = float(number(j, 0x74bc9c7bu, 0));
                    job.disguiseLocked = number(j, 0xa66b7cc9u, 0) != 0;
                    for (auto c = j.FirstChild(0x54004dddu); c; c = c.NextSibling(0x54004dddu)) {
                        HideoutCastEntry entry;
                        entry.actor = attr(c, "Name");
                        if (entry.actor.empty()) continue;
                        entry.originalActor = attr(c, "OriginalName");
                        c.GetBool(0xba3bd856u, &entry.selectable, true);
                        c.GetBool(0xb15553d6u, &entry.afterJob, false);
                        if (entry.selectable) job.playable.push_back(entry.actor);
                        job.hideoutCast.push_back(std::move(entry));
                    }
                    job.episode = ei;
                    info.jobs.push_back(int(g_data.jobs.size()));
                    g_data.jobs.push_back(std::move(job));
                }
                g_data.episodes.push_back(std::move(info));
                g_weights.push_back(w);
            }
        }
        const auto up = readXmb(assets, "Scripts/Upgrades.xmb");
        for (auto u = up.FindRoot("Upgrades").FirstChild("Upgrade"); u; u = u.NextSibling("Upgrade")) {
            UpgradeInfo d;
            d.id = attr(u, "iD"), d.type = attr(u, "Type"), d.ability = attr(u, "AbilityID");
            d.title = attr(u, "TitleID"), d.unlockJob = attr(u, kUpgradeJob);
            d.cost = int(number(u, ape::HashName("cost"), 0));
            d.desc = attr(u, "DescID");
            g_data.upgrades.push_back(std::move(d));
        }
        g_ready = !g_data.episodes.empty();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "progress: the game's lists: %s\n", error.what());
    }
}

const Catalog& Data() { return g_data; }
bool Ready() { return g_ready; }

State& Current() { return g_state; }
bool Loaded() { return g_loaded; }
void Changed() { g_dirty = true; }
bool Dirty() { return g_dirty; }
void ClearDirty() { g_dirty = false; }

void Clear() {
    g_state = State{};
    g_loaded = false;
    g_dirty = false;
}

void NewGame() {
    g_state = State{};
    g_state.arcade = defaultArcade();
    g_state.created = now();
    for (const EpisodeInfo& e : g_data.episodes) g_state.episodes[e.id];
    for (const JobInfo& j : g_data.jobs) g_state.jobs[j.id] = JobState::Locked;
    for (const UpgradeInfo& u : g_data.upgrades) g_state.upgrades[u.id] = 0;
    // (the first episode of the story: Paris Prologue, its first job; the hideout of the next episode is the start's
    // hub, as the PS3 save at "autosave warning" holds: episode Paris Prologue, hideout Paris Hideout)
    for (const EpisodeInfo& e : g_data.episodes)
        if (e.gameFlow) {
            OpenEpisode(e.id);
            g_state.episode = e.id;
            g_state.hideout = e.hideout;
            break;
        }
    g_loaded = true;
    g_dirty = true;
}

void Set(State s) {
    g_state = std::move(s);
    // (a save from an older catalog: the lists' new names start empty)
    for (const EpisodeInfo& e : g_data.episodes) g_state.episodes[e.id];
    for (const JobInfo& j : g_data.jobs) g_state.jobs.try_emplace(j.id, JobState::Locked);
    for (const UpgradeInfo& u : g_data.upgrades) g_state.upgrades.try_emplace(u.id, uint8_t(0));
    if (g_state.arcade.size() != 64) g_state.arcade = defaultArcade();
    g_loaded = true;
    g_dirty = false;
}

// ---------------------------------------------------------------- rules
void OpenEpisode(const std::string& id) {
    const EpisodeInfo* e = g_data.Episode(id);
    if (!e) return;
    EpisodeProgress& p = ep(e->id);
    if (p.state == EpisodeState::Complete) return;
    p.state = EpisodeState::Open;
    p.group = 0;
    openGroup(*e);
    Changed();
}

void StartJob(const std::string& id) {
    const JobInfo* j = g_data.Job(id);
    if (!j) return;
    const EpisodeInfo& e = g_data.episodes[size_t(j->episode)];
    g_state.episode = e.id;
    g_state.job = j->id;
    g_state.goal.clear();
    if (!e.hideout.empty()) g_state.hideout = e.hideout;
    // (FUN_002e0008, a job started out of order: the debug menu's job warps) the episodes before it complete, the
    // episode open at the job's group
    EpisodeProgress& p = ep(e.id);
    if (p.state == EpisodeState::Locked) p.state = EpisodeState::Open;
    if (g_state.jobs[j->id] == JobState::Locked) {
        p.group = std::max(p.group, j->group);
        openGroup(e);
        g_state.jobs[j->id] = JobState::Available;
    }
    Changed();
}

void SetGoal(const std::string& goal) {
    if (g_state.goal == goal) return;
    g_state.goal = goal;
    Changed();
}

void CompleteJob(const std::string& id) {
    const JobInfo* j = g_data.Job(id);
    if (!j) return;
    g_state.jobs[j->id] = JobState::Complete;
    // the upgrades this job puts on sale (FUN_0049e0b8: unlocked + new)
    for (const UpgradeInfo& u : g_data.upgrades)
        if (!u.unlockJob.empty() && ape::HashName(u.unlockJob) == ape::HashName(j->id)) {
            uint8_t& bits = g_state.upgrades[u.id];
            if (!(bits & UpgradeOnSale)) bits |= UpgradeOnSale | UpgradeNew;
        }
    const EpisodeInfo& e = g_data.episodes[size_t(j->episode)];
    EpisodeProgress& p = ep(e.id);
    if (g_state.job == j->id) g_state.goal.clear();
    // the episode's costume (FUN_002e5060 / 002e0008: the flag 0x20 set when a job without DisguiseLocked ends:
    // Japan's Samurai armour after Photo Op, Breakout keeps it locked); the hideout's wardrobe shows it
    if (!(p.flags & kCostumeFlag) && !j->disguiseLocked && !e.costume.empty()) p.flags |= kCostumeFlag;
    // the group done: the next group with jobs opens; none left: the episode is complete and the next one opens
    auto groupDone = [&](int group) {
        for (int ji : e.jobs)
            if (g_data.jobs[size_t(ji)].group == group && g_state.jobs[g_data.jobs[size_t(ji)].id] != JobState::Complete) return false;
        return true;
    };
    while (p.group >= 0 && groupDone(p.group)) {
        int next = -1;
        for (int ji : e.jobs)
            if (g_data.jobs[size_t(ji)].group > p.group && (next < 0 || g_data.jobs[size_t(ji)].group < next)) next = g_data.jobs[size_t(ji)].group;
        if (next < 0) {
            p.state = EpisodeState::Complete;
            const int ei = g_data.EpisodeIndex(e.id);
            for (size_t n = size_t(ei) + 1; n < g_data.episodes.size(); ++n)
                if (g_data.episodes[n].gameFlow) {
                    OpenEpisode(g_data.episodes[n].id);
                    break;
                }
            break;
        }
        p.group = next;
        openGroup(e);
    }
    Changed();
}

JobState Job(const std::string& id) {
    if (dbg::AllEpisodes()) return JobState::Available;
    const auto it = g_state.jobs.find(id);
    return it == g_state.jobs.end() ? JobState::Locked : it->second;
}
EpisodeState Episode(const std::string& id) {
    const auto it = g_state.episodes.find(id);
    const EpisodeState s = it == g_state.episodes.end() ? EpisodeState::Locked : it->second.state;
    return dbg::AllEpisodes() && s == EpisodeState::Locked ? EpisodeState::Open : s;
}

int Coins() { return dbg::MaxCoins() ? g_data.maxCoins : g_state.coins; }
void AddCoins(int amount) {
    g_state.coins = std::clamp(g_state.coins + amount, 0, g_data.maxCoins);
    Changed();
}

bool UpgradeOwned(const std::string& id) {
    if (dbg::UpgradeOwned(id)) return true;
    const auto it = g_state.upgrades.find(id);
    return it != g_state.upgrades.end() && (it->second & UpgradeBought);
}
bool CanBuy(const std::string& id) {
    for (const UpgradeInfo& u : g_data.upgrades)
        if (u.id == id) {
            const uint8_t bits = g_state.upgrades[id];
            return (bits & UpgradeOnSale) && !(bits & UpgradeBought) && Coins() >= u.cost;
        }
    return false;
}
bool Buy(const std::string& id) {
    if (!CanBuy(id)) return false;
    for (const UpgradeInfo& u : g_data.upgrades)
        if (u.id == id) {
            if (!dbg::MaxCoins()) g_state.coins -= u.cost;
            g_state.upgrades[id] = uint8_t((g_state.upgrades[id] | UpgradeBought) & ~UpgradeNew);
        }
    Changed();
    // (FUN_0049e15c's trophies: the first purchase, every upgrade bought; game/awards.h)
    int bought = 0;
    for (const UpgradeInfo& u : g_data.upgrades) bought += (g_state.upgrades[u.id] & UpgradeBought) ? 1 : 0;
    awards::ThiefNetBought(bought, int(g_data.upgrades.size()));
    return true;
}

void CollectBottle(const std::string& episode, int index) {
    const EpisodeInfo* e = g_data.Episode(episode);
    if (!e || index < 0 || index >= std::max(e->bottles, 1) || index >= 32) return;
    ep(e->id).bottles |= 1u << index;
    Changed();
}
void CollectMask(const std::string& episode, const std::string& spawner) {
    if (const EpisodeInfo* e = g_data.Episode(episode)) ep(e->id).masks.insert(spawner), Changed();
    size_t masks = 0;   // (FUN_002e58c8's trophies: the masks of every episode; game/awards.h)
    for (const auto& [id, p] : g_state.episodes) masks += p.masks.size();
    awards::MasksCollected(int(masks));
}
void CollectTreasure(const std::string& episode, const std::string& spawner) {
    if (const EpisodeInfo* e = g_data.Episode(episode)) ep(e->id).treasures.insert(spawner), Changed();
    size_t treasures = 0;   // (FUN_002e6320's trophy)
    for (const auto& [id, p] : g_state.episodes) treasures += p.treasures.size();
    awards::TreasuresStolen(int(treasures));
}
void SetSafe(const std::string& episode, int state) {
    if (const EpisodeInfo* e = g_data.Episode(episode)) ep(e->id).safe = state & 7, Changed();   // (the award: the safe's open script, game/job.cpp openSafe)
}
namespace {
constexpr const char* kModifiers = "PlayerModifiers";   // (State::values: the block's +0xfb0 word)
constexpr const char* kModifierNames[5]{"LessWaterDamage", "CoinIncrease", "BinocucomBottleVisible", "IncreaseAutoCollectDist",
                                        "IncreaseDefense"};
}
int ModifierIndex(const std::string& name) {
    for (int i = 0; i < 5; ++i)
        if (ape::HashName(name) == ape::HashName(kModifierNames[i])) return i;
    return -1;
}
bool Modifier(int index) {
    if (index < 0 || index >= 5) return false;
    const auto it = g_state.values.find(kModifiers);
    const uint64_t word = it == g_state.values.end() ? 0 : uint64_t(it->second);
    return ((word >> (index * 2)) & 3) == 1;
}
void SetModifierBit(int index, int bit, bool on) {
    if (index < 0 || index >= 5 || bit < 0 || bit > 1) return;
    int64_t& word = g_state.values[kModifiers];
    const int64_t mask = int64_t(1) << (index * 2 + bit);
    const int64_t next = on ? (word | mask) : (word & ~mask);
    if (next != word) word = next, Changed();
}
void SeeMovie(const std::string& movie) {
    if (g_state.movies.insert(movie).second) Changed();
}
bool NotifyFlag(const std::string& flag, int set) {
    if (set < 0) return g_state.notifyFlags.count(flag) != 0;
    const bool changed = set ? g_state.notifyFlags.insert(flag).second : g_state.notifyFlags.erase(flag) != 0;
    if (changed) Changed();
    return set != 0;
}
bool CostumeUnlocked(const std::string& costume) {
    if (dbg::AllCostumes() || g_state.costumes.count(costume)) return true;
    for (const EpisodeInfo& e : g_data.episodes)
        if (!costume.empty() && e.costume == costume) {
            const auto it = g_state.episodes.find(e.id);
            return it != g_state.episodes.end() && (it->second.flags & kCostumeFlag);
        }
    return false;
}

void UnlockEveryUpgrade() {
    for (const UpgradeInfo& u : g_data.upgrades) g_state.upgrades[u.id] = UpgradeOnSale | UpgradeBought;
    Changed();
}
void UnlockEveryEpisode() {
    for (const EpisodeInfo& e : g_data.episodes) {
        EpisodeProgress& p = ep(e.id);
        if (p.state == EpisodeState::Locked) p.state = EpisodeState::Open;
        int last = 0;
        for (int ji : e.jobs) last = std::max(last, g_data.jobs[size_t(ji)].group);
        p.group = std::max(p.group, last);
        for (int ji : e.jobs) {
            JobState& s = g_state.jobs[g_data.jobs[size_t(ji)].id];
            if (s == JobState::Locked) s = JobState::Available;
        }
    }
    Changed();
}
void UnlockEveryCostume() {
    for (const EpisodeInfo& e : g_data.episodes)
        if (!e.costume.empty()) g_state.costumes.insert(e.costume);
    Changed();
}
void MaxCoins() {
    g_state.coins = g_data.maxCoins;
    Changed();
}

// ---------------------------------------------------------------- the details' numbers
Completion Percentages(const State& s) {
    Completion c;
    const auto& eps = g_data.episodes;
    float weightSum = 0, gameSum = 0;
    int bottles = 0, bottleTotal = 0, treasures = 0, treasureTotal = 0, safes = 0, safeTotal = 0, masks = 0, maskTotal = 0;
    for (size_t i = 0; i < eps.size(); ++i) {
        const EpisodeInfo& e = eps[i];
        const Weights& w = g_weights[i];
        const auto it = s.episodes.find(e.id);
        const EpisodeProgress empty;
        const EpisodeProgress& p = it == s.episodes.end() ? empty : it->second;
        // FUN_002db040: the episode's own completion
        float total = 0, done = 0;
        if (!e.jobs.empty()) {
            int complete = 0;
            for (int ji : e.jobs) {
                const auto js = s.jobs.find(g_data.jobs[size_t(ji)].id);
                complete += js != s.jobs.end() && js->second == JobState::Complete;
            }
            total += w.job, done += float(complete) / float(e.jobs.size()) * w.job;
        }
        int maskCount = 0;
        for (const std::string& m : e.masks) maskCount += p.masks.count(m) ? 1 : 0;
        if (!e.masks.empty()) total += w.mask, done += float(maskCount) / float(e.masks.size()) * w.mask;
        const int bottleCount = popcount(p.bottles);
        if (e.bottles > 0) total += w.bottle, done += float(bottleCount) / float(e.bottles) * w.bottle;
        int treasureCount = 0;
        for (const std::string& t : e.treasures) treasureCount += p.treasures.count(t) ? 1 : 0;
        if (!e.treasures.empty()) {
            total += w.treasure + w.safe;
            done += float(treasureCount) / float(e.treasures.size()) * w.treasure + ((p.safe & 7) == 3 ? w.safe : 0.0f);
        }
        const float epPercent = total > 0 ? done / total * 100.0f : 0.0f;
        c.episodes[e.id] = epPercent;
        // FUN_002e3188: weighted by EpisodeWeight
        weightSum += e.weight, gameSum += epPercent * e.weight * 0.01f;
        bottles += bottleCount, bottleTotal += e.bottles;
        treasures += treasureCount, treasureTotal += int(e.treasures.size());
        if (!e.treasures.empty()) safeTotal += 1, safes += (p.safe & 7) == 3;
        if (e.gameFlow || !e.masks.empty()) masks += maskCount, maskTotal += int(e.masks.size());
    }
    auto pct = [](int n, int d) { return d > 0 ? float(n) / float(d) * 100.0f : 0.0f; };
    c.game = weightSum > 0 ? gameSum / weightSum * 100.0f : 0.0f;
    c.bottles = pct(bottles, bottleTotal);
    c.treasures = pct(treasures, treasureTotal);
    c.safes = pct(safes, safeTotal);
    c.masks = pct(masks, maskTotal);
    return c;
}

namespace {
std::string lookup(const gui::StringTable& strings, const std::string& key, const std::string& fallback) {
    std::string k = key;
    if (!k.empty() && k[0] == '$') k.erase(0, 1);
    if (k.empty()) return fallback;
    const char* s = strings.Find(ape::HashName(k));
    return s && *s ? s : fallback;
}
// printf with the string table's format and our ints (the original passes floor()ed values; %d only)
std::string format(const std::string& fmt, const std::vector<int>& values) {
    std::string out;
    size_t v = 0;
    for (size_t i = 0; i < fmt.size(); ++i) {
        if (fmt[i] == '%' && i + 1 < fmt.size()) {
            if (fmt[i + 1] == '%') {
                out += '%', ++i;
                continue;
            }
            if (fmt[i + 1] == 'd' || fmt[i + 1] == 'i' || fmt[i + 1] == 'u') {
                out += std::to_string(v < values.size() ? values[v] : 0), ++v, ++i;
                continue;
            }
        }
        out += fmt[i];
    }
    return out;
}
}  // namespace

std::string Title(const State& s, const gui::StringTable& strings) {
    const EpisodeInfo* e = g_data.Episode(s.episode);
    if (!e) return lookup(strings, "UnknownTitleName", "Unknown Location");
    const std::string episode = lookup(strings, e->title, e->id);
    const JobInfo* j = g_data.Job(s.job);
    return j ? episode + " - " + lookup(strings, j->title, j->id) : episode;
}

std::string Details(const State& s, const gui::StringTable& strings) {
    const Completion c = Percentages(s);
    const std::string fmt = lookup(strings, "STR_SAVE_DETAILS",
                                   "Game Complete %d%%\nCoins %d - Bottles %d%% - Treasures %d%%\nSafes %d%% - Masks %d%%");
    auto fl = [](float f) { return int(std::floor(f)); };
    return format(fmt, {fl(c.game), s.coins, fl(c.bottles), fl(c.treasures), fl(c.safes), fl(c.masks)});
}

// ---------------------------------------------------------------- JSON (the body of save.dat)
json ToJson(const State& s) {
    json j;
    j["resume"] = {{"episode", s.episode}, {"hideout", s.hideout}, {"job", s.job}, {"goal", s.goal}};
    j["coins"] = s.coins;
    json eps = json::object();
    for (const auto& [id, p] : s.episodes) {
        json e = {{"state", int(p.state)}, {"group", p.group}, {"flags", p.flags}, {"bottles", p.bottles}, {"safe", p.safe},
                  {"items", p.items}};
        e["masks"] = std::vector<std::string>(p.masks.begin(), p.masks.end());
        e["treasures"] = std::vector<std::string>(p.treasures.begin(), p.treasures.end());
        eps[id] = std::move(e);
    }
    j["episodes"] = std::move(eps);
    json jobs = json::object();
    for (const auto& [id, st] : s.jobs) jobs[id] = int(st);
    j["jobs"] = std::move(jobs);
    json ups = json::object();
    for (const auto& [id, bits] : s.upgrades) ups[id] = bits;
    j["upgrades"] = std::move(ups);
    j["movies"] = std::vector<std::string>(s.movies.begin(), s.movies.end());
    j["notify_flags"] = std::vector<std::string>(s.notifyFlags.begin(), s.notifyFlags.end());
    j["costume"] = s.costume;
    j["costumes"] = std::vector<std::string>(s.costumes.begin(), s.costumes.end());
    j["values"] = s.values;
    json arcade = json::array();
    for (const ArcadeBoard& b : s.arcade) arcade.push_back({{"scores", b.scores}, {"names", b.names}});
    j["arcade"] = std::move(arcade);
    j["play_time"] = s.playTime;
    j["created"] = s.created;
    j["saves"] = s.saves;
    return j;
}

bool FromJson(const json& j, State& s, std::string* why) {
    auto fail = [why](const char* w) {
        if (why) *why = w;
        return false;
    };
    if (!j.is_object()) return fail("not an object");
    try {
        State out;
        const json& r = j.at("resume");
        out.episode = r.value("episode", ""), out.hideout = r.value("hideout", ""), out.job = r.value("job", "");
        out.goal = r.value("goal", "");
        out.coins = std::clamp(j.value("coins", 0), 0, 999999999);
        // (named: value() returns a copy, and items() of a temporary would outlive it)
        const json none = json::object();
        const json& episodesJ = j.contains("episodes") && j["episodes"].is_object() ? j["episodes"] : none;
        const json& jobsJ = j.contains("jobs") && j["jobs"].is_object() ? j["jobs"] : none;
        const json& upgradesJ = j.contains("upgrades") && j["upgrades"].is_object() ? j["upgrades"] : none;
        const json& valuesJ = j.contains("values") && j["values"].is_object() ? j["values"] : none;
        for (const auto& [id, e] : episodesJ.items()) {
            EpisodeProgress p;
            p.state = EpisodeState(std::clamp(e.value("state", 0), 0, 2));
            p.group = e.value("group", -1), p.flags = e.value("flags", uint16_t(0));
            p.bottles = e.value("bottles", uint32_t(0)), p.safe = e.value("safe", 0) & 7, p.items = e.value("items", uint8_t(0));
            for (const auto& m : e.value("masks", json::array())) p.masks.insert(m.get<std::string>());
            for (const auto& t : e.value("treasures", json::array())) p.treasures.insert(t.get<std::string>());
            out.episodes[id] = std::move(p);
        }
        for (const auto& [id, v] : jobsJ.items()) out.jobs[id] = JobState(std::clamp(v.get<int>(), 0, 2));
        for (const auto& [id, v] : upgradesJ.items()) out.upgrades[id] = uint8_t(v.get<int>() & 7);
        for (const auto& m : j.value("movies", json::array())) out.movies.insert(m.get<std::string>());
        for (const auto& f : j.value("notify_flags", json::array())) out.notifyFlags.insert(f.get<std::string>());
        out.costume = j.value("costume", "");
        for (const auto& c : j.value("costumes", json::array())) out.costumes.insert(c.get<std::string>());
        for (const auto& [k, v] : valuesJ.items()) out.values[k] = v.get<int64_t>();
        for (const auto& b : j.value("arcade", json::array())) {
            ArcadeBoard board;
            const auto scores = b.value("scores", std::vector<uint32_t>{});
            const auto names = b.value("names", std::vector<std::string>{});
            for (size_t i = 0; i < 5; ++i) {
                if (i < scores.size()) board.scores[i] = scores[i];
                if (i < names.size()) board.names[i] = names[i].substr(0, 4);
            }
            out.arcade.push_back(std::move(board));
        }
        out.playTime = std::max(0.0, j.value("play_time", 0.0));
        out.created = j.value("created", int64_t(0));
        out.saves = j.value("saves", uint32_t(0));
        s = std::move(out);
        return true;
    } catch (const std::exception& error) {
        if (why) *why = error.what();
        return false;
    }
}

}  // namespace cane::sly4::progress
