// The Hackpack's engine as a guest in another game (ape-common/minigames/hackpack_guest.h): Sly 4's hacking missions
// run the shared System Cracker on this engine layer, on Sly 4's own install (the same install format, the same
// level registry and XMB formats). The host keeps its window, Agl session and audio output; Begin mounts the host's
// install for the engine's file layer and loads what the minigame reads at the Hackpack's boot (tuning, strings and
// GUI_Common, the level registry); a mission's frame is the Hackpack front end's minigame frame (FrontEnd_Update /
// Game_Draw with a minigame active).
#include "../../minigames/hackpack_guest.h"

#include "../ape/apefs.h"
#include "../ape/core.h"
#include "../ape/leveldef.h"
#include "../ape/tune.h"
#include "../middleware/sound.h"
#include "../ui/gui_render.h"
#include "../ui/gui_widget.h"
#include "../world/world.h"
#include "../world/hud3d.h"
#include "director.h"
#include "display.h"
#include "freezescreen.h"
#include "game.h"
#include "gui.h"
#include "systemcracker.h"
#include "alterego.h"
#include "sparkrunner.h"
#include "minigame_mission.h"

#include "agl/agl.h"
#include "agl/render2d.h"
#include "platform.h"
#include "world/death_sequence.h"
#include "pad_state.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <cstring>
#include <map>
#include <vector>

namespace hackpack::guest {
namespace {

struct Session {
    Options options;
    bool started = false;
    bool active = false;
    game::GameApp* app = nullptr;
} g;

void log(const std::string& line) {
    if (g.options.log) g.options.log(line);
    ape::Log("%s", line.c_str());
}

}  // namespace

bool Begin(const Options& options, std::string* why) {
    if (g.started) return true;
    g.options = options;
    ape::ApeCoreConfig& c = ape::Config();
    c.dataDir = options.dataDir;
    c.userDir = options.userDir;
    c.fixedStep = options.fixedStep;
    c.language = options.language;
    ape::ApeCore_GuestBegin(options.window);
    r2d::Adopt(options.window);   // (the host's Agl session draws the engine's 2D)
    // the host's install through the engine's file layer (its asset versions are the host's own)
    if (!ape::Fs().Mount(cane::path(options.dataDir), why, false)) return false;
    ape::Tuning_LoadXml("Scripts/Tuning.xml", false);
    // the strings and GUI_Common (the minigame's prompts, fonts and the freeze screen's frames), the level registry
    gui::GuiSys_LoadCommon(options.language.c_str());
    ape::ApeLevelDef_LoadLevelList(options.levelList.c_str());
    // (the host's audio output is running: the SoundMgr plays through it)
    snd::SoundMgr_InitGuest(options.language.c_str());
    game::Game& game = game::TheGame();
    if (!game.app) game.app = new game::GameApp();
    g.app = game.app;
    g.app->SetState(0, 1);
    g.started = true;
    log("hackpack guest: mounted " + options.dataDir + ", " + std::to_string(ape::ApeLevelDef_Count()) + " levels");
    return true;
}

bool Started() { return g.started; }

const PauseMenu* ActivePauseMenu() {
    const PauseMenu& menu = g.options.pause;
    return g.active && menu.open && menu.update && menu.close ? &menu : nullptr;
}

namespace {
// the minigame a level is: its LevelParams <Mechanic Type> (the original's level load creates that mechanic):
// "SystemCracker", "Marble" (Spark Runner), "AlterEgo"; read once per level from its cooked pack
enum class Kind { None, SystemCracker, SparkRunner, AlterEgo };
Kind kindOf(const std::string& level) {
    static std::map<uint32_t, Kind> cache;
    if (level.empty()) return Kind::None;
    const uint32_t key = ape::HashName(level);
    if (const auto it = cache.find(key); it != cache.end()) return it->second;
    Kind kind = Kind::None;
    if (ape::ApeLevelDef* def = ape::ApeLevelDef_Find(key)) {
        ape::ApeLevelDef_LoadLevelXml(*def);
        ape::ApeLevel lvl;
        if (ape::ApeLevel_Load(*def, lvl))
            for (const game::LevelXmb& x : game::Level_LoadXmbs(lvl))
                if (std::memcmp(x.kind, "LVLF", 4) == 0)
                    if (const ape::XmbNode lp = x.doc->Root(0))
                        if (const char* t = lp.FirstChild("Mechanic").GetString("Type")) {
                            const uint32_t h = ape::HashName(t);
                            kind = h == ape::HashName("SystemCracker") ? Kind::SystemCracker
                                   : h == ape::HashName("Marble")      ? Kind::SparkRunner
                                   : h == ape::HashName("AlterEgo")    ? Kind::AlterEgo
                                                                       : Kind::None;
                        }
    }
    cache[key] = kind;
    return kind;
}
const char* kindName(Kind k) {
    switch (k) {
    case Kind::SystemCracker: return "System Cracker";
    case Kind::SparkRunner: return "Spark Runner";
    case Kind::AlterEgo: return "Alter Ego";
    default: return "-";
    }
}

std::string attr(const ape::XmbNode& n, const char* a) {
    const char* v = n.GetString(a);
    return v ? v : "";
}

// the mission: the job's goals, the run, its parts (one per level, in the run's order)
struct Run {
    std::unique_ptr<ape::XmbDoc> doc;
    std::vector<ape::XmbNode> tops;   // the job's top-level GoalSets
    size_t begin = 0, end = 0;        // the run: tops[begin, end)
    std::vector<game::mission::Part> parts;
    std::vector<size_t> partBegin;    // each part's first goal in tops
    int part = -1;
    Kind kind = Kind::None;
    std::string next;                 // after the run: the job's goal to go on from
    bool joinNote = false;            // the seat-2 note is up (Update)
    long checkpoint = -1;             // the job's checkpoint: the last activated goal with a checkPoint (tops index)
    // the loss (a part's MissionState() == mission::kLost): GameApp's level state 5 as Sly 4 runs it after the death
    struct Lost {
        enum class Phase { Idle, Desaturate, Wipe, FadeIn, FadeOut };
        Phase phase = Phase::Idle;
        float time = 0;
        size_t goal = 0;   // the goal the level is loaded again at
    } lost;
    bool reloadFailed = false;
    Mission mission;                  // (the arcade's RestartJob plays the same job again)
    // Sly 4's arcade high-score board (the ScoreMenu HUD: the mechanics' states 5 / 6, the run's arcade board)
    struct Board {
        int index = -1;               // LevelParams ArcadeLevel of the run's first level (-1: not an arcade run)
        std::string restartJob, winJob;
        bool up = false;              // state 5: the table, X Play / O Quit, the play held
        bool entry = false;           // state 6: the name entry ($STR_HIGHSCORE_PROMPT)
        bool done = false;            // the run's end handled (the job restarts or ends)
        int rank = -1, letter = 0;
        uint32_t score = 0;
        char name[5] = "    ";
        float blink = 0.6f;
        std::array<uint32_t, 5> scores{};
        std::array<std::string, 5> names;
    } board;
    ArcadeExit arcadeExit;
    int runScore = 0;                 // the score the last part ended with (ContinueScoring carries it)
    ape::XmbNode goal;                // the part's goal activated last (the debug readout)
} r;

bool loadGoals(const std::string& path) {
    r.doc = std::make_unique<ape::XmbDoc>(path);
    r.tops.clear();
    if (!r.doc->Load()) return false;
    const ape::XmbNode root = r.doc->Root(0);
    for (ape::XmbNode gs = root ? root.FirstChild("GoalSet") : ape::XmbNode(); gs; gs = gs.NextSibling("GoalSet")) r.tops.push_back(gs);
    return !r.tops.empty();
}
int topIndex(const std::string& name) {
    for (size_t i = 0; i < r.tops.size(); ++i)
        if (ape::HashName(attr(r.tops[i], "Name")) == ape::HashName(name)) return int(i);
    return -1;
}
int topOfLevel(const std::string& level) {
    for (size_t i = 0; i < r.tops.size(); ++i)
        if (ape::HashName(attr(r.tops[i], "AssociatedLevel")) == ape::HashName(level)) return int(i);
    return -1;
}

// a level without its own goals: the MiniGames episode's job that plays it (Alter Ego06b: Minigame_AlterEgo06)
bool findJobFor(const std::string& level, std::string* goalsPath) {
    ape::XmbDoc episode("Scripts/Levels/MiniGames/Jobs/Episode.xml");
    if (!episode.Load()) return false;
    for (ape::XmbNode ep = episode.Root(0); ep; ep = ep.NextSibling())
        for (ape::XmbNode j = ep.FirstChild("Job"); j; j = j.NextSibling("Job")) {
            const std::string path = attr(j, "jobScript");
            if (path.empty() || !loadGoals(path) || topOfLevel(level) < 0) continue;
            *goalsPath = path;
            return true;
        }
    return false;
}

void endPart() {
    r.joinNote = false;   // (the level's HUDs go with it)
    switch (r.kind) {
    case Kind::SystemCracker: game::sc::EndMission(); break;
    case Kind::SparkRunner: game::sr::EndMission(); break;
    case Kind::AlterEgo: game::ae::EndMission(); break;
    default: break;
    }
    r.kind = Kind::None;
    game::mission::SetCurrent(nullptr);
}

int partState() {
    switch (r.kind) {
    case Kind::SystemCracker: return game::sc::MissionState();
    case Kind::SparkRunner: return game::sr::MissionState();
    case Kind::AlterEgo: return game::ae::MissionState();
    default: return 2;
    }
}

// a level's LevelParams scoring flags (FUN_00481aa8: DoScoring bit 21, ContinueScoring bit 20 of +0x15c4; ArcadeLevel
// +0x15cc the save's board; RestartJob +0x158c, WinJob +0x1590, QuitLevel +0x159c)
struct LevelScoring {
    bool doScoring = false, continueScoring = false;
    int arcade = -1;
    std::string restartJob, winJob, quitLevel;
};
LevelScoring scoringOf(const std::string& level) {
    static std::map<uint32_t, LevelScoring> cache;
    const uint32_t key = ape::HashName(level);
    if (const auto it = cache.find(key); it != cache.end()) return it->second;
    LevelScoring s;
    if (ape::ApeLevelDef* def = ape::ApeLevelDef_Find(key)) {
        ape::ApeLevelDef_LoadLevelXml(*def);
        ape::ApeLevel lvl;
        if (ape::ApeLevel_Load(*def, lvl))
            for (const game::LevelXmb& x : game::Level_LoadXmbs(lvl))
                if (std::memcmp(x.kind, "LVLF", 4) == 0)
                    if (const ape::XmbNode lp = x.doc->Root(0)) {
                        int32_t v = 0;
                        lp.GetInt(ape::HashName("DoScoring"), &v, 0), s.doScoring = v != 0;
                        lp.GetInt(ape::HashName("ContinueScoring"), &v, 0), s.continueScoring = v != 0;
                        lp.GetInt(ape::HashName("ArcadeLevel"), &v, -1), s.arcade = v;
                        s.restartJob = attr(lp, "RestartJob"), s.winJob = attr(lp, "WinJob");
                        s.quitLevel = attr(lp, "QuitLevel");
                    }
    }
    cache[key] = s;
    return s;
}
int partScore() {
    switch (r.kind) {
    case Kind::SystemCracker: return game::sc::MissionScore();
    case Kind::SparkRunner: return game::sr::MissionScore();
    case Kind::AlterEgo: return game::ae::MissionScore();
    default: return 0;
    }
}

// the ScoreMenu HUD (InGame.3DElements.HighScore; its 3DTextObjects in order: Title, RankTitle, ScoreTitle,
// NameTitle, then Rank / Score / Name for rows 1..5 (4 + 3 x row ..), MenuOne 0x13, MenuTwo 0x14): FUN_00367530 sets a
// text object's string by index, FUN_0036bfac its visibility
constexpr const char* kScoreMenu = "ScoreMenu";
void boardText(size_t index, const std::string& text) {
    game::Hud* h = game::Hud_Find(kScoreMenu);
    if (!h || index >= h->texts.size() || !h->texts[index].frame) return;
    if (gui::Widget* label = h->texts[index].frame->Find(h->texts[index].text2D)) label->SetString(text);
}
void boardShowItem(size_t index, bool on) {
    game::Hud* h = game::Hud_Find(kScoreMenu);
    if (!h || index >= h->texts.size() || !h->texts[index].frame) return;
    h->texts[index].frame->visible = on;
    if (gui::Widget* label = h->texts[index].frame->Find(h->texts[index].text2D)) label->visible = on;
}
std::string entryName() {
    // (FUN_003f1868: the letter being entered blinks, a space shown as '.' while lit)
    std::string n(r.board.name, 4);
    if (r.board.blink > 0.3f && n[size_t(r.board.letter)] == ' ') n[size_t(r.board.letter)] = '.';
    else if (r.board.blink <= 0.3f) n[size_t(r.board.letter)] = ' ';
    return n;
}
void boardRows() {
    Run::Board& b = r.board;
    for (size_t i = 0; i < 5; ++i) {
        boardText(4 + 3 * i, std::to_string(i + 1) + ".");
        boardText(5 + 3 * i, std::to_string(b.scores[i]));
        boardText(6 + 3 * i, b.entry && int(i) == b.rank ? entryName() : b.names[i]);
    }
}
// state 5 (Alter Ego FUN_003f22f8 / FUN_003f2ba0, System Cracker FUN_003dee58, Spark Runner FUN_003e6058): the pause
// screen's blur and tint over the level, the ScoreMenu HUD with the save's board and "$BUTTON_X $ArcadePlay", MenuTwo
// (O Quit) shown; the play waits
void boardOpen() {
    Run::Board& b = r.board;
    b.scores = {}, b.names = {};
    if (!g.options.readBoard || !g.options.readBoard(b.index, b.scores, b.names) || !game::Hud_Find(kScoreMenu)) {
        b.index = -1;   // (no board: the run plays as a mission)
        return;
    }
    b.up = true, b.entry = false, b.done = false, b.rank = -1;
    game::mission::SetBoardHold(true);
    static const uint8_t kWhite[4] = {255, 255, 255, 255};
    game::ScreenFx_PauseOn(kWhite);
    game::Hud_Show(kScoreMenu);
    boardRows();
    boardText(0x13, "$BUTTON_X $ArcadePlay");
    boardShowItem(0x14, true);
    ape::TraceCall("Guest_Board", "%d up @%d", b.index, ape::Frame());
    log("hackpack guest: arcade board " + std::to_string(b.index) + " up");
}
void boardClose() {
    r.board.up = r.board.entry = false;
    game::mission::SetBoardHold(false);
    game::ScreenFx_PauseOff();
    game::Hud_Hide(kScoreMenu);
}
// the run's end in an arcade level (won, or the player lost: the mechanic's states 6 / 7): FUN_003f123c puts the score
// in the board when it beats a row (the lower rows move down, the name "    "), the name entry with
// $STR_HIGHSCORE_PROMPT and MenuTwo hidden; else straight on (state 7)
bool boardEnd() {
    Run::Board& b = r.board;
    b.done = true;
    b.score = uint32_t(std::max(0, partScore()));
    // TEST AID (developers, never in normal play): BENTLEY_GUEST_ARCADE_SCORE=N ends the run with that score (the
    // autopilots score nothing in System Cracker08), to reach the name entry in tests
    if (const char* t = std::getenv("BENTLEY_GUEST_ARCADE_SCORE")) b.score = uint32_t(std::max(0, std::atoi(t)));
    b.rank = -1;
    for (int i = 0; i < 5 && b.rank < 0; ++i)
        if (b.scores[size_t(i)] < b.score) b.rank = i;
    ape::TraceCall("Guest_Board", "%d end score %u rank %d @%d", b.index, b.score, b.rank, ape::Frame());
    log("hackpack guest: arcade run over, score " + std::to_string(b.score) + " rank " + std::to_string(b.rank));
    if (b.rank < 0) return false;
    for (int i = 4; i > b.rank; --i) b.scores[size_t(i)] = b.scores[size_t(i - 1)], b.names[size_t(i)] = b.names[size_t(i - 1)];
    b.scores[size_t(b.rank)] = b.score;
    std::memcpy(b.name, "    ", 4), b.letter = 0, b.blink = 0.6f;
    b.names[size_t(b.rank)] = "    ";
    b.up = true, b.entry = true;
    game::mission::SetBoardHold(true);
    static const uint8_t kWhite[4] = {255, 255, 255, 255};
    game::ScreenFx_PauseOn(kWhite);
    game::Hud_Show(kScoreMenu);
    boardText(0x13, "$STR_HIGHSCORE_PROMPT");
    boardShowItem(0x14, false);
    boardRows();
    return true;
}
// the name entry (FUN_003f1868): X the next letter (after the fourth: done), O back one (the letter cleared), up / down
// the letter (' ' -> A .. Z -> ' '); each press puts the HUD's lifetime in "highscorebutton" (.HighScore_Menu)
bool boardEntryUpdate(float dt, uint32_t pressed) {
    Run::Board& b = r.board;
    if (pressed & (ape::Pad_Cross | ape::Pad_Circle | ape::Pad_Up | ape::Pad_Down)) game::Hud_LifetimeSounds(kScoreMenu, "highscorebutton");
    char& c = b.name[b.letter];
    if (pressed & ape::Pad_Up) c = c == ' ' ? 'A' : c == 'Z' ? ' ' : char(c + 1), b.blink = 0.6f;
    if (pressed & ape::Pad_Down) c = c == ' ' ? 'Z' : c == 'A' ? ' ' : char(c - 1), b.blink = 0.6f;
    if ((pressed & ape::Pad_Circle) && b.letter > 0) b.name[b.letter--] = ' ', b.blink = 0.6f;
    if (pressed & ape::Pad_Cross) {
        if (++b.letter == 4) {
            b.names[size_t(b.rank)] = std::string(b.name, 4);
            if (g.options.writeBoard) g.options.writeBoard(b.index, b.scores, b.names);
            ape::TraceCall("Guest_HighScore", "%d %u %s rank %d @%d", b.index, b.score, b.names[size_t(b.rank)].c_str(), b.rank, ape::Frame());
            log("hackpack guest: high score " + b.names[size_t(b.rank)] + " " + std::to_string(b.score));
            return true;
        }
        b.blink = 0.6f;
    }
    if ((b.blink -= dt) <= 0) b.blink = 0.6f;
    boardText(6 + 3 * size_t(b.rank), entryName());
    boardShowItem(0x14, false);   // (the HUD's own show turns its frames on as it comes in: MenuTwo stays hidden)
    return false;
}

// the part with the goal tops[goal] (in the run), from that goal (`reload`: GameApp's reload after a loss, under its
// DeathWipe: no hacking transition)
bool startPart(size_t goal, bool reload = false) {
    for (size_t k = 0; k < r.parts.size(); ++k) {
        const size_t b = r.partBegin[k];
        if (goal < b || goal >= b + r.parts[k].goals.size()) continue;
        game::mission::Part& p = r.parts[k];
        p.first = goal - b;
        r.part = int(k);
        r.kind = kindOf(p.level);
        ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(p.level));
        if (!def || r.kind == Kind::None) {
            log("hackpack guest: no minigame level " + p.level);
            return false;
        }
        ape::ApeLevelDef_LoadLevelXml(*def);
        game::mission::SetCurrent(&p);
        const LevelScoring scoring = scoringOf(p.level);
        r.arcadeExit = {scoring.doScoring, scoring.quitLevel, {}};
        r.board.restartJob = scoring.restartJob;
        r.board.winJob = scoring.winJob;
        game::mission::SetCarriedScore(scoring.continueScoring ? r.runScore : 0);
        log("hackpack guest: part " + std::to_string(k + 1) + "/" + std::to_string(r.parts.size()) + " " + kindName(r.kind) + " " + p.level + " at \"" +
            attr(r.tops[goal], "Name") + "\"");
        ape::TraceCall("Guest_Part", "%s %s @%d", p.level.c_str(), attr(r.tops[goal], "Name").c_str(), ape::Frame());
        switch (r.kind) {
        case Kind::SystemCracker: game::sc::StartMission(*g.app, p.level); break;
        case Kind::SparkRunner: game::sr::StartMission(*g.app, p.level); break;
        case Kind::AlterEgo: game::ae::StartMission(*g.app, p.level); break;
        default: break;
        }
        // an arcade level (DoScoring without ContinueScoring, an ArcadeLevel board): the mechanic's state 5 first
        if (scoring.doScoring && !scoring.continueScoring && scoring.arcade >= 0 && partState() != 2) {
            r.board.index = scoring.arcade;
            boardOpen();
        }
        if (!reload && partState() != 2 && game::Hud_Find("HackingWipe")) {
            game::Hud_Show("HackingWipe");
            // GameApp reveals the loaded level with the authored outro. The
            // guest's load is synchronous and has finished when StartMission returns.
            world::Hud3D_SkipIntro("HackingWipe");
            game::Hud_Hide("HackingWipe");
            ape::TraceCall("Guest_Wipe", "out @%d", ape::Frame());
        }
        return partState() != 2;
    }
    return false;
}
float deathFadeDuration() {
    static ape::TuneRef fade("Game.LevelFadeTime");
    return fade->f;
}

size_t checkpointGoal() {
    if (r.checkpoint >= long(r.begin) && r.checkpoint < long(r.end)) return size_t(r.checkpoint);
    return r.partBegin[size_t(r.part)] + r.parts[size_t(r.part)].first;
}

bool reloadCheckpoint() {
    const size_t goal = r.lost.goal;
    r.lost = {};
    game::ScreenFx_FadesClear();
    endPart();
    game::mission::SetReloading(true);
    const bool ok = startPart(goal, true);
    game::mission::SetReloading(false);
    r.reloadFailed = !ok;
    return ok;
}

// GameApp level state 5 starts the desaturation at entry. State 6 begins
// when the wipe reports that it covers the old level (FUN_00491730).
void lostUpdate(float dt) {
    using Phase = Run::Lost::Phase;
    Run::Lost& lost = r.lost;
    switch (lost.phase) {
    case Phase::Idle:
    case Phase::Wipe:
        return;
    case Phase::Desaturate:
        lost.time += dt;
        if (lost.time < world::kDeathDesaturationTime) return;
        if (game::Hud_Find("DeathWipe")) {
            if (!game::LevelWipe_Start(reloadCheckpoint, nullptr, true, "DeathWipe")) return;
            lost.phase = Phase::Wipe;
            ape::TraceCall("Guest_Lost", "wipe @%d", ape::Frame());
        } else {
            lost.phase = Phase::FadeIn;
            lost.time = 0;
        }
        return;
    case Phase::FadeIn:
        if (lost.time < deathFadeDuration()) {
            lost.time += dt;
            return;
        }
        if (reloadCheckpoint()) r.lost.phase = Phase::FadeOut;
        return;
    case Phase::FadeOut:
        lost.time += dt;
        if (lost.time >= deathFadeDuration()) lost = {};
        return;
    }
}
}  // namespace

bool StartMission(const Mission& m) {
    if (!g.started) return false;
    r.mission = m;
    r.board = Run::Board{}, r.runScore = 0;
    r.arcadeExit = {};
    r.goal = {};
    // (the host's HUD, GUI and action services give way to the engine's while the mission runs)
    game::Hud_InstallHost();
    gui::InstallGuiHost();
    gui::Gui_SetAnchor3D(game::Hud_Anchor);
    // the HUDs' geometries and the text locators' projections (world/hud3d.cpp); Sly 4's prefabs with their own lights
    world::Hud3D_Install(true);
    // the director's broadcasts: the minigames' (System Cracker's warps and win, Alter Ego's, Spark Runner's fences)
    game::Director_SetBroadcast([](const std::string& group, const std::string& ev, const ape::XmbNode& action, int sender) {
        if (game::sc::Broadcast(group, ev, action, sender)) return;
        if (game::ae::Broadcast(group, ev, action)) return;
        game::sr::Broadcast(group, ev, action);
    });
    // the job's objective ticker over the minigame (the Ticker HUD of the level's UI: RPCS3 sr01 / sc03 show the goal's
    // Text scrolling in it as the part starts), for the goals that show their objective (h_cbba30ad)
    game::mission::SetGoalHook([](const ape::XmbNode& goal) {
        r.goal = goal;
        int32_t show = 0;
        goal.GetInt(0xcbba30adu, &show, 0);
        std::string text = attr(goal, "Text");
        if (show != 1 || text.empty() || !game::Hud_Find("Ticker")) return;
        if (text[0] == '$')
            if (const char* t = gui::Strings_Get(ape::HashName(text.substr(1)))) text = t;
        const ape::TuneVar* time = ape::Tune_Find("Goal.Ticker.DisplayTime");
        ape::TraceCall("Guest_Ticker", "%s @%d", text.c_str(), ape::Frame());
        game::Hud_Show("Ticker", text, time && time->f > 0 ? time->f : 8.0f);
    });
    // the goals: the job's, or the level's own, or the MiniGames episode's job that plays the level
    std::string path = m.goalsPath, first = m.firstGoal;
    if (path.empty()) {
        ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(m.level));
        if (!def) {
            log("hackpack guest: no level " + m.level);
            return false;
        }
        path = "Scripts/Levels/" + def->path + "/Goals.xml";
        if (!loadGoals(path) || topOfLevel(m.level) < 0) {
            path.clear();
            if (!findJobFor(m.level, &path)) {
                log("hackpack guest: no goals for " + m.level);
                return false;
            }
        }
    } else if (!loadGoals(path)) {
        log("hackpack guest: no goals " + path);
        return false;
    }
    int at = first.empty() ? topOfLevel(m.level) : topIndex(first);
    if (at < 0 && first.empty()) {   // (the first minigame goal of the document)
        for (size_t i = 0; i < r.tops.size() && at < 0; ++i)
            if (kindOf(attr(r.tops[i], "AssociatedLevel")) != Kind::None) at = int(i);
    }
    if (at < 0 || kindOf(attr(r.tops[size_t(at)], "AssociatedLevel")) == Kind::None) {
        log("hackpack guest: no minigame goal " + first + " in " + path);
        return false;
    }
    // the run: the goals from the first one on whose level is a minigame's (an Alter Ego07x goal inside 07's run
    // included); the parts: each stretch of one level. A level's own goals start at its first goal (a job's run
    // before it, e.g. 06A's in Minigame_AlterEgo06 when 06b is asked for, is left out)
    r.begin = size_t(at);
    r.end = r.begin;
    while (r.end < r.tops.size() && kindOf(attr(r.tops[r.end], "AssociatedLevel")) != Kind::None) ++r.end;
    if (!first.empty() || m.goalsPath.empty()) {
        // (a run that starts mid-way: back to its first goal, the parts' goals as the job lists them)
        while (r.begin > 0 && kindOf(attr(r.tops[r.begin - 1], "AssociatedLevel")) != Kind::None) --r.begin;
    }
    r.parts.clear(), r.partBegin.clear();
    r.checkpoint = -1, r.lost = {}, r.reloadFailed = false;
    for (size_t i = r.begin; i < r.end; ++i) {
        const std::string level = attr(r.tops[i], "AssociatedLevel");
        if (r.parts.empty() || ape::HashName(r.parts.back().level) != ape::HashName(level)) {
            r.parts.push_back({level, {}, 0});
            r.partBegin.push_back(i);
        }
        r.parts.back().goals.push_back(r.tops[i]);
    }
    r.next = r.end < r.tops.size() ? attr(r.tops[r.end], "Name") : std::string();
    log("hackpack guest: mission " + path + " from \"" + attr(r.tops[size_t(at)], "Name") + "\": " + std::to_string(r.end - r.begin) + " goals in " +
        std::to_string(r.parts.size()) + " parts, then \"" + r.next + "\"");
    g.active = startPart(size_t(at));
    if (!g.active) endPart();
    return g.active;
}

bool StartSystemCracker(const std::string& levelName) { return StartMission(Mission{{}, {}, levelName, {}}); }

std::string NextGoal() { return r.next; }

std::string CurrentCheckpointGoal() {
    if (!g.active || r.kind == Kind::None) return {};
    return attr(r.tops[checkpointGoal()], "Name");
}

ArcadeExit CurrentArcadeExit() { return r.arcadeExit; }

std::string CurrentLevel() { return r.part >= 0 && r.kind != Kind::None ? r.parts[size_t(r.part)].level : std::string(); }

int Players() {
    if (!g.active) return 1;
    switch (r.kind) {
    case Kind::SystemCracker: return game::sc::Players();
    case Kind::AlterEgo: return game::ae::Players();
    default: return 1;
    }
}

Result Update(float dt, const ape::PadState& pad, const ape::PadState* pad2) {
    if (!g.active) return Result::Quit;
    ape::ApeCore_GuestFrame(dt, pad, pad2);
    const float step = ape::Clock_FrameDt();
    const ape::PadState& p = ape::Pad(0);
    // the Hackpack front end's frame with a minigame active (FrontEnd_Update)
    game::Director_UpdateAll(step);
    switch (r.kind) {
    case Kind::SystemCracker: game::sc::Update(*g.app, step, p.pressed, p.buttons); break;
    case Kind::SparkRunner: game::sr::Update(*g.app, step, p.pressed, p.buttons); break;
    case Kind::AlterEgo: game::ae::Update(*g.app, step, p.pressed, p.buttons); break;
    default: break;
    }
    // the job's checkpoint follows the part's goals (mission::CheckpointGoal); a loss: GameApp's state 5 (lostUpdate)
    if (r.part >= 0 && r.kind != Kind::None)
        if (const int c = game::mission::CheckpointGoal(); c >= 0) r.checkpoint = long(r.partBegin[size_t(r.part)] + size_t(c));
    // the arcade's board (state 5): X plays, O quits to the level the arcade was started from (LevelParams QuitLevel:
    // that hideout; the host's mission end goes back there); the run's end (state 6): the name entry, then the job
    // again (RestartJob) or its WinJob
    bool arcadeOver = false;
    if (r.board.up && !r.board.entry) {
        if (p.pressed & ape::Pad_Cross) {
            ape::TraceCall("Guest_Board", "play @%d", ape::Frame());
            log("hackpack guest: arcade board: play");
            boardClose();
        } else if (p.pressed & ape::Pad_Circle) {
            ape::TraceCall("Guest_Board", "quit @%d", ape::Frame());
            log("hackpack guest: arcade board: quit");
            boardClose();
            endPart();
            g.active = false;
            return Result::Quit;
        }
    } else if (r.board.entry) {
        arcadeOver = boardEntryUpdate(step, p.pressed);
    } else if (r.board.index >= 0 && !r.board.done && r.kind != Kind::None &&
               (partState() == game::mission::kLost || (partState() == 1 && size_t(r.part) + 1 == r.parts.size()))) {
        arcadeOver = !boardEnd();
    }
    if (arcadeOver) {
        boardClose();
        ape::TraceCall("Guest_Board", "%d over: restart %s win %s @%d", r.board.index, r.board.restartJob.c_str(), r.board.winJob.c_str(), ape::Frame());
        const std::string& nextJob = partState() == 1 && !r.board.winJob.empty() ? r.board.winJob : r.board.restartJob;
        if (!nextJob.empty()) {
            if (r.mission.job.empty() || ape::HashName(nextJob) == ape::HashName(r.mission.job)) {
                Mission again = r.mission;
                again.firstGoal.clear();
                again.level = r.parts.front().level;
                endPart();
                g.active = StartMission(again);
                return g.active ? Result::Running : Result::Quit;
            }
            r.arcadeExit.nextJob = nextJob;
        }
        endPart();
        g.active = false;
        return Result::Won;
    }
    if (r.board.done && r.board.index >= 0) {
        // (the end's board is up: the level stays as it is under it)
        game::Hud_Update(step);
        game::ScreenFx_Update(step);
        gui::Gui_Update(step);
        snd::SoundMgr_Update(step);
        ape::Frame_Advance();
        return Result::Running;
    }
    if (r.lost.phase == Run::Lost::Phase::Idle && r.kind != Kind::None && partState() == game::mission::kLost) {
        r.lost.phase = Run::Lost::Phase::Desaturate;
        static constexpr uint8_t white[4] = {255, 255, 255, 255};
        game::ScreenFx_Fade(0, 1, world::kDeathDesaturationTime, white);
        r.lost.goal = checkpointGoal();
        ape::TraceCall("Guest_Lost", "back to %s @%d", attr(r.tops[r.lost.goal], "Name").c_str(), ape::Frame());
    }
    if (r.lost.phase == Run::Lost::Phase::Idle && partState() == game::mission::kRestartCheckpoint) {
        r.lost.goal = checkpointGoal();
        if (game::Hud_Find("RestartWipe")) {
            if (game::LevelWipe_Start(reloadCheckpoint, nullptr, true, "RestartWipe")) {
                r.lost.phase = Run::Lost::Phase::Wipe;
                ape::TraceCall("Guest_Restart", "%s @%d", attr(r.tops[r.lost.goal], "Name").c_str(), ape::Frame());
            }
        } else {
            reloadCheckpoint();
        }
    }
    lostUpdate(step);
    // (our own addition, not the original's: the original's 2-player jobs are unused content and its second player is the
    // PS3's second pad, so it never asks for one) a 2-player part whose second seat waits for a device shows it in the
    // level's own button-info HUD (RightButtonInfoPrimary: the bottom-right bar the game's control hints use, out of the
    // play's way) until a device takes the seat
    {
        static const bool scripted = std::getenv("BENTLEY_INPUT2") != nullptr;
        const bool waiting = Players() >= 2 && !pad2 && !scripted;
        if (waiting != r.joinNote) {
            r.joinNote = waiting;
            if (waiting) game::Hud_Show("RightButtonInfoPrimary", "Player 2: press a button", 0);   // (the bar's width: ~25 characters)
            else game::Hud_Hide("RightButtonInfoPrimary");
        }
    }
    game::Hud_Update(step);
    game::ScreenFx_Update(step);   // (GameApp's blur and colour fades: the pause screen's, the loss's grey-out)
    game::FreezeScreen_Update(step);
    gui::Gui_Update(step);
    game::LevelWipe_Update(step);
    snd::SoundMgr_Update(step);
    ape::Frame_Advance();
    if (r.reloadFailed) {
        g.active = false;
        return Result::Quit;
    }
    const int state = partState();
    if (state == game::mission::kReturnToTitle) return Result::ReturnToTitle;
    if (state == 2) return Result::Quit;
    if (state != 1) return Result::Running;
    // the part ended: the goal a script asked for (CompleteTo), else the next part; past the run the mission is won
    uint32_t jump = 0;
    size_t nextGoal = r.partBegin[size_t(r.part)] + r.parts[size_t(r.part)].goals.size();
    if (game::mission::TakeJump(&jump)) {
        nextGoal = r.tops.size();
        for (size_t i = 0; i < r.tops.size(); ++i)
            if (ape::HashName(attr(r.tops[i], "Name")) == jump) nextGoal = i;
        r.next = nextGoal < r.tops.size() ? attr(r.tops[nextGoal], "Name") : std::string();
    }
    r.runScore = partScore();
    endPart();
    // (tests, BENTLEY_GUEST_ONE_PART=1: the first part's end ends the run, a level checked on its own)
    static const bool onePart = std::getenv("BENTLEY_GUEST_ONE_PART") != nullptr;
    if (onePart) {
        r.next = nextGoal < r.tops.size() ? attr(r.tops[nextGoal], "Name") : std::string();
        g.active = false;
        ape::TraceCall("Guest_PartWon", "then %s @%d", r.next.c_str(), ape::Frame());
        return Result::Won;
    }
    if (nextGoal >= r.begin && nextGoal < r.end) {
        if (startPart(nextGoal)) return Result::Running;
        return Result::Quit;
    }
    if (nextGoal != r.end) r.next = nextGoal < r.tops.size() ? attr(r.tops[nextGoal], "Name") : std::string();
    g.active = false;
    ape::TraceCall("Guest_MissionWon", "then %s @%d", r.next.c_str(), ape::Frame());
    return Result::Won;
}

void Draw(int width, int height) {
    if (!g.active) return;
    // (Game_Draw: the world, then the GUI over the picture)
    if (r.kind == Kind::SparkRunner) game::sr::QueueTrail();
    const bool world = game::World_Draw(width, height);
    float sx = 1, sy = 1;
    if (world) {
        const float aspect = float(width) / float(height), wide = 16.0f / 9.0f;
        sx = std::max(1.0f, aspect / wide), sy = std::max(1.0f, wide / aspect);
    }
    gui::SetScreenScale(sx, sy);
    r2d::SetSpaceScale(sx, sy);
    r2d::BeginFrame(world ? width : 0, world ? height : 0);
    gui::GuiRenderer& gr = gui::Renderer();
    gr.Begin();
    gui::Gui_Draw(gui::Gui_Find("Common"));
    gui::Gui_Draw(gui::Gui_Find("InGame"));
    game::sc::Draw();
    game::ae::Draw();
    game::sr::Draw();
    gr.End();
    if (world) game::LevelWipe_DrawLoadingIcon();
    using LostPhase = Run::Lost::Phase;
    const LostPhase lost = r.lost.phase;
    if (lost == LostPhase::FadeIn || lost == LostPhase::FadeOut) {
        const float duration = deathFadeDuration();
        const float t = duration > 0 ? std::min(1.0f, r.lost.time / duration) : 1.0f;
        const float alpha = lost == LostPhase::FadeIn ? t : 1.0f - t;
        const uint8_t black[4]{0, 0, 0, uint8_t(std::lround(255.0f * alpha))};
        r2d::DrawQuad(0, 640, 360, 1280 * sx, 720 * sy, black);
    }
}

void End() {
    if (r.kind != Kind::None) {
        game::PauseMenu_Close(false);
        endPart();
    }
    g.active = false;
}

bool Active() { return g.active; }
bool Debug(DebugInfo& out) {
    out = DebugInfo{};
    if (!g.active || r.kind == Kind::None) return false;
    out.game = kindName(r.kind);
    out.level = CurrentLevel();
    if (const ape::ApeLevelDef* def = out.level.empty() ? nullptr : ape::ApeLevelDef_Find(ape::HashName(out.level))) out.path = def->path;
    if (r.goal) {
        out.goal = attr(r.goal, "Name");
        out.player = attr(r.goal, "associatedPlayer");
        if (out.player.empty()) out.player = attr(r.goal, "associatedDef");
    }
    game::dbg::MinigameInfo mi;
    if (game::sc::Debug_Info(mi) || game::sr::Debug_Info(mi) || game::ae::Debug_Info(mi)) {
        out.mode = mi.mode;
        out.hasPos = mi.hasPos;
        std::copy(mi.pos, mi.pos + 3, out.pos);
        out.health = mi.health, out.maxHealth = mi.maxHealth, out.timeLeft = mi.timeLeft, out.score = mi.score;
    }
    if (world::Current().Loaded()) {
        out.hasCamera = true;
        out.camera = world::Current().Camera().world.m;
    }
    return true;
}

bool SystemCrackerView(ScPilotView& out) {
    out = ScPilotView{};
    if (!g.active || r.kind != Kind::SystemCracker) return false;
    game::sc::PilotView v;
    if (!game::sc::Pilot_View(v)) return false;
    out.playing = v.playing, out.hasTarget = v.hasTarget, out.foes = std::move(v.foes), out.clear = std::move(v.clear);
    for (int i = 0; i < 3; ++i) out.ship[i] = v.ship[i], out.right[i] = v.right[i], out.up[i] = v.up[i], out.target[i] = v.target[i];
    return true;
}

}  // namespace hackpack::guest
