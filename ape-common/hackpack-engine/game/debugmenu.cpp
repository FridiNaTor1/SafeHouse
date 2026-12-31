// See debugmenu.h and notes/DEBUG.md. PC debug tools, not the original game, built as Sly 2's (Sly2-Release/debugmenu.cpp).
// The menu itself (its state, navigation, input filter, free camera / freeze camera / time, the Speed / Free Camera /
// Display / Render pages, the drawing and the test aids) is shared with Sly 4: ape-common/world/debugmenu_core.{h,cpp}.
// This file is the Hackpack's side: its pages (Warps, Minigame, Noclip, Progress, Reset World), its cheats and the
// readout's minigame line. The actions call the game's own entries (the minigames' StartLevel / LeaveToArcade / win,
// the FrontEnd level's states and camera clips, the save's records) and never write the save themselves except where
// marked "[save]".
#include "debugmenu.h"
#include "debug.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/xmb.h"
#include "../middleware/sound.h"
#include "alterego.h"
#include "arcade.h"
#include "game.h"
#include "save.h"
#include "sparkrunner.h"
#include "systemcracker.h"
#include "../world/world.h"

#include "world/debugmenu_core.h"
#include "platform.h"

namespace game {
namespace {
namespace core = ape::debugmenu;
using agl::Mat4;
using cane::debugmenu::Freeze;
using ITEM = core::Item;
using PAGE = core::Page;
std::string StrOnOff(bool f) { return cane::debugmenu::strOnOff(f); }

enum PAGEK { PK_Root, PK_Warps, PK_Hub, PK_Stages, PK_Minigame, PK_Progress, PK_ChalArcades, PK_ChalStages, PK_ChalStage };

// ---------------------------------------------------------------- the arcades (the FrontEnd LevelParams' grids)
struct StageDef {
    std::string level, title;            // "SystemCrackerA", "$STR_..."
    bool secret = false;
    std::vector<arcade::Challenge> challenges;
};
struct ArcadeDef {
    const char* name;                    // the LevelParams arcade ("SystemCracker")
    const char* shown;                   // "System Cracker"
    int index = 0;                       // ArcadeIndex: the save's records
    std::vector<StageDef> cells;         // the grid's 24 cells in order
};
ArcadeDef g_arcades[3] = {{"SystemCracker", "System Cracker", 1, {}}, {"SparkRunner", "Spark Runner", 0, {}}, {"AlterEgo", "Alter Ego", 2, {}}};
struct PrizeDef { int x, y; };
std::vector<PrizeDef> g_prizes;
bool g_defsLoaded = false;

std::string attr(const ape::XmbNode& n, const char* name) {
    const char* s = n.GetString(name);
    return s ? s : "";
}
int iattr(const ape::XmbNode& n, const char* name, int def) {
    int32_t v = def;
    n.GetInt(ape::HashName(name), &v, def);
    return v;
}
void loadDefs() {
    if (g_defsLoaded) return;
    g_defsLoaded = true;
    ape::XmbDoc doc("Scripts/Levels/UI/Frontend/LevelParams.xml");
    if (!doc.Load()) return;
    const ape::XmbNode lp = doc.Root(0);
    const ape::XmbNode mech = lp ? lp.FirstChild("Mechanic") : ape::XmbNode();
    for (ape::XmbNode ar = mech ? mech.FirstChild("arcade") : ape::XmbNode(); ar; ar = ar.NextSibling("arcade"))
        for (ArcadeDef& A : g_arcades) {
            if (attr(ar, "Name") != A.name) continue;
            A.index = iattr(ar, "ArcadeIndex", 0);
            A.cells.clear();   // (an arcade may appear twice: the last, complete one wins, as the arcades' Load)
            for (ape::XmbNode gm = ar.FirstChild("Game"); gm; gm = gm.NextSibling("Game")) {
                StageDef S;
                const std::string job = attr(gm, "Job");
                S.secret = job == "?";
                if (job.rfind("Minigame_", 0) == 0) S.level = job.substr(9);
                S.title = attr(gm, "Title");
                for (ape::XmbNode c = gm.FirstChild("challenge"); c; c = c.NextSibling("challenge")) {
                    arcade::Challenge C;
                    C.msg = attr(c, "msg"), C.type = attr(c, "Type"), C.cls = attr(c, "class");
                    C.count = iattr(c, "count", 0), C.score = iattr(c, "Score", 0);
                    float t = 0;
                    c.GetFloat(ape::HashName("time"), &t, 0);
                    C.time = t;
                    S.challenges.push_back(C);
                }
                A.cells.push_back(S);
            }
        }
    for (ape::XmbNode p = mech ? mech.FirstChild("Prize") : ape::XmbNode(); p; p = p.NextSibling("Prize")) {
        const int x = iattr(p, "X", -1), y = iattr(p, "Y", -1);
        if (x >= 0 && x < save::kPrizeX && y >= 0 && y < save::kPrizeY) g_prizes.push_back({x, y});
    }
}

// the hub's places: the control script's state, the camera clip that ends there (speed > 0: its end; < 0: its start),
// the mechanic's location (notes/DEBUG.md "Warps")
struct HubPlace {
    const char* name;
    const char* state;
    const char* clip;
    float speed;
    const char* location;
};
const HubPlace kHub[] = {
    {"Street (outside)", "Outside", "FrontEnd_Camera_ExteriorView01_To_GeneralView", -1000, "outsideStart"},
    {"Arcade (general view)", "GeneralViewLoop", "FrontEnd_Camera_ExteriorView01_To_GeneralView", 1000, "insideStart"},
    {"Spark Runner cabinet", "SparkRunnerViewLoop", "FrontEnd_Camera_SparkRunner_To_CloseUp", -1000, "insideStart"},
    {"Spark Runner stage grid", "SparkRunnerZoom", "FrontEnd_Camera_SparkRunner_To_CloseUp", 1000, "insideStart"},
    {"Alter Ego cabinet", "AlterEgoViewLoop", "FrontEnd_Camera_AlterEgo_To_CloseUp", -1000, "insideStart"},
    {"Alter Ego stage grid", "AlterEgoZoom", "FrontEnd_Camera_AlterEgo_To_CloseUp", 1000, "insideStart"},
    {"Prize counter", "ArcadePrizesViewLoop", "FrontEnd_Camera_AlterEgo_To_ArcadePrizes", 1000, "insideStart"},
    {"Elevator", "ElevatorViewLoop", "FrontEnd_Camera_ArcadePrizes_To_Elevator", 1000, "insideStart"},
    {"System Cracker cabinet", "SystemCrackerViewLoop", "FrontEnd_Camera_SystemCracker_To_CloseUp", -1000, "insideStart"},
    {"System Cracker stage grid", "SystemCrackerZoom", "FrontEnd_Camera_SystemCracker_To_CloseUp", 1000, "insideStart"},
    {"Basement (Rock Gods)", "BasementViewLoop", "FrontEnd_Camera_Elevator_To_Basement", 1000, "basementStart"},
};


// ---------------------------------------------------------------- state
struct Warp {
    enum Kind { None, Hub, Stage, Title } kind = None;
    int hub = 0;
    std::string level;
    bool leaving = false;
    int waited = 0;
};

struct State {
    bool on = false;
    GameApp* app = nullptr;
    // cheats
    bool invincible = false, autoplay = false, assist = false, noclip = false, unlockSession = false;
    dbg::NoclipInput noclipIn;
    Warp warp;
    int resetConfirm = 0;
};
State S;

void Status(const std::string& s) { core::Status(s); }
void Push(PAGEK k, int arg = 0) { core::Push(k, arg); }
void Close() { core::Close(); }

bool inMinigame() { return sc::Active() || sr::Active() || ae::Active(); }
bool minigameInfo(dbg::MinigameInfo& out) { return sc::Debug_Info(out) || sr::Debug_Info(out) || ae::Debug_Info(out); }

std::string worldName() { return world::Current().Loaded() ? world::Current().Name() : std::string(); }

// ---------------------------------------------------------------- warps
void requestWarp(Warp::Kind kind, int hub = 0, const std::string& level = std::string()) {
    S.warp = Warp{};
    S.warp.kind = kind, S.warp.hub = hub, S.warp.level = level;
    core::CameraOff();
    Close();
}

void stepWarp(GameApp& app) {
    Warp& w = S.warp;
    if (w.kind == Warp::None) return;
    if (LevelWipe_Active()) {
        if (w.leaving) LevelWipe_Hurry();
        return;
    }
    if (inMinigame()) {
        // leave the minigame first (its own LeaveToArcade behind the LevelWipe: the stage and its level unloaded)
        if (!w.leaving) {
            w.leaving = true;
            if (PauseMenu_IsOpen()) PauseMenu_Close();
            if (ae::Active()) ae::LeaveToArcade(app);
            else if (sr::Active()) sr::LeaveToArcade(app);
            else sc::LeaveToArcade(app);
            LevelWipe_Hurry();
        } else if (++w.waited > 60 * 20) {
            ape::Log("debug menu: the minigame did not leave (warp dropped)");
            w = Warp{};
        }
        return;
    }
    if (CabinetGrid_IsOpen()) CabinetGrid_Close();
    switch (w.kind) {
    case Warp::Hub: {
        const HubPlace& h = kHub[w.hub];
        FrontEnd_DebugWarp(app, h.state, h.clip, h.speed, h.location);
        ape::Log("debug menu: warp to %s @%d", h.name, ape::Frame());
        break;
    }
    case Warp::Stage:
        if (app.State(0) != 1) app.SetState(0, 1);
        if (!ae::StartLevel(app, w.level) && !sr::StartLevel(app, w.level)) sc::StartLevel(app, w.level);
        ape::Log("debug menu: warp to %s @%d", w.level.c_str(), ape::Frame());
        break;
    case Warp::Title:
        FrontEnd_DebugTitle(app);
        ape::Log("debug menu: warp to the title @%d", ape::Frame());
        break;
    case Warp::None:
        break;
    }
    w = Warp{};
}

// ---------------------------------------------------------------- progress ([save])
void storeSave(const char* why) {
    const bool ok = save::Store(why);
    save::MarkChanged();   // (the hub's shelf and the grids follow)
    Status(std::string(why) + (ok ? ": saved (slot " + std::to_string(save::CurrentSlot() + 1) + ")" : ": NOT saved"));
}
void ensureSave() {
    if (!save::Loaded()) save::Load();
}
void openAllStages() {
    ensureSave();
    loadDefs();
    for (const ArcadeDef& A : g_arcades) {
        for (size_t c = 0; c < A.cells.size(); ++c)
            if (!A.cells[c].secret) save::OpenCell(A.index, int(c), false);
        for (size_t c = 0; c < A.cells.size(); ++c)
            if (A.cells[c].secret) save::OpenCell(A.index, int(c), true);
    }
    storeSave("every stage and \"?\" block opened");
}
void completeAllChallenges() {
    ensureSave();
    loadDefs();
    for (const ArcadeDef& A : g_arcades)
        for (size_t c = 0; c < A.cells.size(); ++c) {
            const int n = int(std::min<size_t>(A.cells[c].challenges.size(), 8));
            if (n) save::ApplyChallenges(A.index, int(c), uint8_t((1u << n) - 1));
        }
    storeSave("every challenge done");
}
void unwrapAllPrizes() {
    ensureSave();
    loadDefs();
    for (const PrizeDef& p : g_prizes) save::SetPrizeUnwrapped(p.x, p.y);
    storeSave("every prize unwrapped");
}
void giveTokens(int n) {
    // (the tokens are the records' challenge bits plus an opened cell's coins: n more coins on System Cracker's first
    // cell, opened; a debug convenience, the completion may pass 100 %)
    ensureSave();
    save::Record r = save::GetRecord(1, 0);
    r.opened = true;
    r.coins += uint32_t(n);
    save::SetRecord(1, 0, r);
    save::CheckAwards();
    storeSave(("+" + std::to_string(n) + " tokens").c_str());
}
void resetProgress() {
    save::New();
    storeSave("progress reset (a new game's block)");
}
void toggleChallenge(int ai, int cell, int bit) {
    ensureSave();
    const ArcadeDef& A = g_arcades[ai];
    save::Record r = save::GetRecord(A.index, cell);
    if (r.bits & (1u << bit)) {
        r.bits = uint8_t(r.bits & ~(1u << bit));
        save::SetRecord(A.index, cell, r);
    } else {
        save::ApplyChallenges(A.index, cell, uint8_t(1u << bit));
    }
    storeSave("challenge toggled");
}


// ---------------------------------------------------------------- the pages
std::string minigameSummary() {
    dbg::MinigameInfo mi;
    if (!minigameInfo(mi)) return "not in a minigame";
    return mi.level + " (" + mi.mode + ")";
}

std::string challengeLabel(const arcade::Challenge& c) {
    std::string s = arcade::Arcade::ChallengeText(c);
    if (s.empty()) s = c.type + (c.cls.empty() ? "" : " " + c.cls);
    return s;
}

void pageRows(const PAGE& page, core::Rows& rows, std::string* title) {
    auto item = [&](const std::string& label, std::function<void()> pfn, const std::string& value = "", bool fSave = false) {
        return rows.item(label, std::move(pfn), value, fSave);
    };
    auto dim = [&](const std::string& label, const std::string& value = "") { rows.dim(label, value); };
    std::vector<ITEM>& a = rows.items;
    switch (PAGEK(page.kind)) {
    case PK_Root: {
        *title = "Bentley's Hackpack PC Port (in development)";
        item("Warps...", [] { Push(PK_Warps); });
        item("Minigame...", [] { Push(PK_Minigame); }, minigameSummary());
        item("Noclip", [] {
            S.noclip = !S.noclip;
            Status(std::string("noclip: ") + StrOnOff(S.noclip) + " (System Cracker's ship, Spark Runner's ball)");
            if (S.noclip) Close();
        }, StrOnOff(S.noclip));
        item("Progress...", [] { Push(PK_Progress); });
        core::RowSpeed(rows);
        core::RowFreeCam(rows);
        core::RowDisplay(rows);
        core::RowRender(rows);
        dbg::MinigameInfo mi;
        const bool mg = minigameInfo(mi);
        item("Reset World", [mg, mi] {
            if (mg && !mi.level.empty()) requestWarp(Warp::Stage, 0, mi.level), Status("reset: " + mi.level + " again");
            else requestWarp(Warp::Hub, 0), Status("reset: the street");
        }, mg ? mi.level : std::string("the hub: the street"));
        core::RowClose(rows);
        break;
    }
    case PK_Warps:
        *title = "Warps";
        item("Title Screen (front end)", [] { requestWarp(Warp::Title); Status("warp: the title"); });
        item("Hub (Bentley's Arcade)...", [] { Push(PK_Hub); });
        for (int i = 0; i < 3; ++i) item(std::string(g_arcades[i].shown) + "...", [i] { Push(PK_Stages, i); });
        break;
    case PK_Hub:
        *title = "Warps: Hub";
        for (int i = 0; i < int(std::size(kHub)); ++i)
            item(kHub[i].name, [i] { requestWarp(Warp::Hub, i); Status(std::string("warp: ") + kHub[i].name); });
        break;
    case PK_Stages: {
        loadDefs();
        const ArcadeDef& A = g_arcades[page.arg];
        *title = std::string("Warps: ") + A.shown;
        dbg::MinigameInfo mi;
        minigameInfo(mi);
        for (const StageDef& st : A.cells) {
            if (st.secret || st.level.empty()) continue;
            const std::string lv = st.level;
            item(lv, [lv] { requestWarp(Warp::Stage, 0, lv); Status("warp: " + lv); },
                 (lv == mi.level ? "(current) " : "") + st.title);
        }
        if (a.empty()) dim("(no stages in the install's LevelParams)");
        break;
    }
    case PK_Minigame: {
        dbg::MinigameInfo mi;
        const bool mg = minigameInfo(mi);
        *title = mg ? "Minigame: " + mi.level + " (" + mi.mode + ")" : std::string("Minigame (not in one: these apply in the next)");
        item("Invincible (no damage, no death)", [] { S.invincible = !S.invincible; }, StrOnOff(S.invincible));
        item("Noclip (ship / ball through walls)", [] { S.noclip = !S.noclip; }, StrOnOff(S.noclip));
        item("Autoplay (the test autopilots)", [] { S.autoplay = !S.autoplay; }, StrOnOff(S.autoplay));
        item("  Autoplay Assist (Spark Runner)", [] { S.assist = !S.assist; }, StrOnOff(S.assist));
        ITEM* pit = item("Refill Health / Time", [] {
            sc::Debug_Refill(), sr::Debug_Refill(), ae::Debug_Refill();
            Status("health / time refilled");
        });
        pit->fDim = !mg;
        pit = item("Win Stage Now", [] {
            core::Defer([] {
                const bool ok = sc::Debug_Win() || sr::Debug_Win() || ae::Debug_Win();
                Status(ok ? "stage won (its challenges as earned)" : "win: no stage being played");
            });
            Close();
        }, "", true);
        pit->fDim = !mg || !mi.playing;
        pit = item("Restart Stage", [mi] { requestWarp(Warp::Stage, 0, mi.level); }, mi.level);
        pit->fDim = !mg || mi.level.empty();
        pit = item("Leave to the Arcade", [] { requestWarp(Warp::Hub, 1); });
        pit->fDim = !mg;
        break;
    }
    case PK_Progress: {
        *title = "Progress (the current save slot)";
        const bool loaded = save::Loaded();
        dim("Now", loaded ? std::to_string(save::TotalTokens()) + " tokens, " + std::to_string(save::PrizesUnwrapped()) + " prizes, " +
                                std::to_string(save::CompletionPercent()) + " %, slot " + std::to_string(save::CurrentSlot() + 1)
                          : std::string("(no save loaded yet)"));
        item("Unlock Every Stage (this session only)", [] {
            S.unlockSession = !S.unlockSession;
            Status(std::string("every stage playable this session: ") + StrOnOff(S.unlockSession) + " (the save untouched)");
        }, StrOnOff(S.unlockSession));
        item("Open Every Stage and \"?\" Block", [] { openAllStages(); }, "", true);
        item("Complete Every Challenge", [] { completeAllChallenges(); }, "", true);
        item("Challenges...", [] { Push(PK_ChalArcades); }, "", true);
        item("Unwrap Every Prize", [] { unwrapAllPrizes(); }, "", true);
        item("Give 50 Tokens", [] { giveTokens(50); }, "", true);
        item("Reset Progress (a new game)", [] {
            if (S.resetConfirm++ == 0) return Status("Reset Progress: select again to confirm");
            S.resetConfirm = 0;
            resetProgress();
        }, S.resetConfirm ? std::string("select again to confirm") : std::string(), true);
        break;
    }
    case PK_ChalArcades:
        *title = "Challenges";
        for (int i = 0; i < 3; ++i) item(std::string(g_arcades[i].shown) + "...", [i] { Push(PK_ChalStages, i); });
        break;
    case PK_ChalStages: {
        loadDefs();
        const ArcadeDef& A = g_arcades[page.arg];
        *title = std::string("Challenges: ") + A.shown;
        for (size_t c = 0; c < A.cells.size(); ++c) {
            const StageDef& st = A.cells[c];
            if (st.secret || st.challenges.empty()) continue;
            const save::Record r = save::Loaded() ? save::GetRecord(A.index, int(c)) : save::Record{};
            int done = 0;
            for (size_t b = 0; b < st.challenges.size(); ++b) done += (r.bits >> b) & 1;
            const int arg = page.arg * 100 + int(c);
            item(st.level, [arg] { Push(PK_ChalStage, arg); }, std::to_string(done) + " / " + std::to_string(st.challenges.size()) + " done");
        }
        break;
    }
    case PK_ChalStage: {
        const int ai = page.arg / 100, cell = page.arg % 100;
        const ArcadeDef& A = g_arcades[ai];
        if (cell >= int(A.cells.size())) break;
        const StageDef& st = A.cells[size_t(cell)];
        *title = "Challenges: " + st.level;
        const save::Record r = save::Loaded() ? save::GetRecord(A.index, cell) : save::Record{};
        for (size_t b = 0; b < st.challenges.size() && b < 8; ++b) {
            const int bit = int(b);
            item(challengeLabel(st.challenges[b]), [ai, cell, bit] { toggleChallenge(ai, cell, bit); },
                 (r.bits >> b) & 1 ? "Done" : "Not done", true);
        }
        break;
    }    }
}

// ---------------------------------------------------------------- the Hackpack's side of the shared menu
class HackpackDebug final : public core::Game {
public:
    void PageRows(const PAGE& page, core::Rows& rows, std::string* title) override { pageRows(page, rows, title); }
    // the front end past its legal screens (their own sound pause, and the menu's pause would undo it)
    bool CanOpen() override { return S.app && (S.app->State(0) == 1 || S.app->State(1) >= 7); }
    void MenuOpened() override { S.resetConfirm = 0; }
    std::string WorldName() override { return worldName(); }
    void ReadoutLines(std::vector<std::string>& lines) override {
        char b[256];
        dbg::MinigameInfo mi;
        const std::string wn = worldName();
        std::snprintf(b, sizeof b, "level %s   app %d.%d.%d", wn.empty() ? "-" : wn.c_str(), S.app ? S.app->State(0) : 0, S.app ? S.app->State(1) : 0,
                      S.app ? S.app->State(2) : 0);
        lines.push_back(b);
        if (minigameInfo(mi)) {
            std::string s = mi.level + " " + mi.mode;
            if (mi.hasPos) {
                std::snprintf(b, sizeof b, "   pos %.2f %.2f %.2f", mi.pos[0], mi.pos[1], mi.pos[2]);
                s += b;
            }
            if (mi.health >= 0) std::snprintf(b, sizeof b, "   health %.0f / %.0f", mi.health, mi.maxHealth), s += b;
            if (mi.timeLeft >= 0) std::snprintf(b, sizeof b, "   time %.1f", mi.timeLeft), s += b;
            std::snprintf(b, sizeof b, "   score %d", mi.score);
            s += b;
            lines.push_back(s);
        }
    }
    bool CameraWorld(Mat4* out) override {
        if (!world::Current().Loaded()) return false;
        *out = world::Current().Camera().world;
        return true;
    }
    std::string CameraSuffix() override { return S.noclip ? "   noclip" : ""; }
    bool FollowTarget(float pos[3]) override {
        dbg::MinigameInfo mi;
        if (!minigameInfo(mi) || !mi.hasPos) return false;
        std::copy(mi.pos, mi.pos + 3, pos);
        return true;
    }
    void ApplyCheats(const std::string& s) override {
        auto has = [&](const char* n) { return s.find(n) != std::string::npos; };
        S.invincible = has("invincible"), S.noclip = has("noclip"), S.autoplay = has("autoplay"), S.assist = has("assist");
        S.unlockSession = has("unlock");
    }
    // TARGET a stage "SparkRunnerC", "hubN" (the Hub page's row N), "title", or "win": Win Stage Now
    void TestWarp(const std::string& target) override {
        if (target == "title") requestWarp(Warp::Title);
        else if (target.rfind("hub", 0) == 0) requestWarp(Warp::Hub, std::clamp(std::atoi(target.c_str() + 3), 0, int(std::size(kHub)) - 1));
        else if (target == "win") core::Defer([] { sc::Debug_Win() || sr::Debug_Win() || ae::Debug_Win(); });
        else requestWarp(Warp::Stage, 0, target);
    }
    void FrameBegin(float) override {
        if (S.app) stepWarp(*S.app);
    }
    void PauseSounds(bool paused) override { snd::SoundMgr_Pause(paused); }
    void FilterGameInput(const ape::PadState& raw, ape::PadState& p, bool shift, bool ctrl) override {
        // the noclip's flight input (the raw pad; the keyboard: its bindings' stick, E / Q up / down, Shift / Ctrl)
        auto ax = [](uint8_t v) { return std::abs(int(v) - 128) < 24 ? 0.0f : (float(v) - 128.0f) / 127.0f; };
        dbg::NoclipInput& n = S.noclipIn;
        n.x = ax(raw.lx), n.y = -ax(raw.ly);
        n.up = ((raw.buttons & ape::Pad_R2) || core::Key(GLFW_KEY_E) ? 1.0f : 0.0f) - ((raw.buttons & ape::Pad_L2) || core::Key(GLFW_KEY_Q) ? 1.0f : 0.0f);
        n.speed = (raw.buttons & ape::Pad_R1) || shift ? 4.0f : (raw.buttons & ape::Pad_L1) || ctrl ? 0.25f : 1.0f;
        // the noclip's own buttons are not the game's while it flies (System Cracker's beam is on R1 / R2)
        if (S.noclip && inMinigame()) {
            const uint32_t mine = ape::Pad_L1 | ape::Pad_R1 | ape::Pad_L2 | ape::Pad_R2;
            p.buttons &= ~mine, p.pressed &= ~mine;
        }
    }
    void RenderRows(core::Rows& rows) override {
        rows.item("Scene Layers Off (System Cracker)", [] { agl::Debug().layersOff = !agl::Debug().layersOff; }, StrOnOff(agl::Debug().layersOff));
    }
    int RenderOn() override { return int(agl::Debug().layersOff); }
};
HackpackDebug g_game;

void inputFilter(ape::PadState& p, ape::MouseState& m) { core::FilterInput(p, m); }
void viewHookFn(agl::View& v) { core::ViewHook(v); }

}  // namespace

// ---------------------------------------------------------------- the switches the game reads (game/debug.h)
namespace dbg {
bool On() { return S.on; }
bool Invincible() { return S.on && S.invincible; }
bool Autoplay() { return S.on && S.autoplay; }
bool Assist() { return S.on && S.assist; }
bool Noclip() { return S.on && S.noclip && !core::Menu().fOpen; }
bool UnlockSession() { return S.on && S.unlockSession; }
NoclipInput NoclipPad() { return S.on ? S.noclipIn : NoclipInput{}; }
}  // namespace dbg

void DebugMenu_Init() {
    const char* env = std::getenv("BENTLEY_DEBUG");
    if (env && *env) S.on = std::strcmp(env, "0") != 0;
    else if (!ape::Config().userDir.empty()) S.on = cane::debugModeIn(cane::path(ape::Config().userDir) / "Debug Mode.ini");
    core::Setup setup;
    setup.game = &g_game;
    setup.on = S.on;
    setup.envPrefix = "BENTLEY";
    setup.window = [] { return ape::ApeCore_Window(); };
    setup.frame = [] { return ape::Frame(); };
    setup.clock = [] { return ape::Clock_Seconds(); };
    setup.fonts = {"FontDetail", "FontMinigames", "FontBicom", "FontCopyright"};
    setup.userDir = ape::Config().userDir;
    setup.renderEnvHint = "(the BENTLEY_AGL_* variables give the start values)";
    // (the test aids: BENTLEY_DEBUG_OPEN="FRAME:ROW,ROW,...", BENTLEY_DEBUG_WARP="FRAME:TARGET,..." (TARGET a stage
    // "SparkRunnerC", "hubN" (the Hub page's row N), "title", or "win"), BENTLEY_DEBUG_CHEATS="invincible,noclip,
    // autoplay,assist,unlock,perf,readout,hud,freecam,follow,fixed,frozen,speed=2[@FRAME]": debugmenu_core.cpp)
    core::Init(setup);
    if (!S.on) return;
    ape::Log("debug mode: on (F10 / R1 + Select: the debug menu; notes/DEBUG.md)");
    ape::SetInputFilter(inputFilter);
    world::SetViewHook(viewHookFn);
}

bool DebugMenu_On() { return S.on; }

void DebugMenu_Frame(GameApp& app, float dt) {
    if (!S.on) return;
    S.app = &app;
    core::Frame(dt);
}

bool DebugMenu_WorldPaused() { return core::WorldPaused(); }
float DebugMenu_TimeScale() { return core::TimeScale(); }
bool DebugMenu_HudHidden() { return core::HudHidden(); }
void DebugMenu_Draw() { core::Draw(); }

}  // namespace game
