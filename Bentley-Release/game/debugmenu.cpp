// See debugmenu.h and notes/DEBUG.md. PC debug tools, not the original game, built as Sly 2's (Sly2-Release/debugmenu.cpp;
// the pages / navigation / sliders: platform/debug_menu.h, the free camera / freeze camera / time keys:
// platform/debug_freeze.h, shared by the four games). The actions call the game's own entries (the minigames'
// StartLevel / LeaveToArcade / win, the FrontEnd level's states and camera clips, the save's records) and never write
// the save themselves except where marked "[save]".
#include "debugmenu.h"
#include "debug.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/xmb.h"
#include "../middleware/sound.h"
#include "../ui/gui_render.h"
#include "../ui/gui_widget.h"
#include "alterego.h"
#include "arcade.h"
#include "game.h"
#include "save.h"
#include "sparkrunner.h"
#include "systemcracker.h"
#if BENTLEY_AGL
#include "../agl/agl.h"
#include "../world/world.h"
#endif

#include "debug_freeze.h"
#include "debug_menu.h"
#include "controller_family.h"
#include "platform.h"

#if !BENTLEY_AGL
namespace agl {   // (no render layer: the Render page's switches do nothing)
struct View;
struct DebugFlags {
    bool lod0 = false, pvsOff = false, faceCullOff = false, maskOff = false, layersOff = false;
};
inline DebugFlags& Debug() {
    static DebugFlags d;
    return d;
}
}  // namespace agl
#endif

namespace game {
namespace {
#if BENTLEY_AGL
using agl::Mat4;
#endif

using cane::debugmenu::Freeze;
using ITEM = cane::debugmenu::Item;
using PAGE = cane::debugmenu::Page;
std::string StrOnOff(bool f) { return cane::debugmenu::strOnOff(f); }

enum PAGEK { PK_Root, PK_Warps, PK_Hub, PK_Stages, PK_Minigame, PK_Progress, PK_ChalArcades, PK_ChalStages, PK_ChalStage,
             PK_Speed, PK_FreeCam, PK_Display, PK_Render };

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

// ---------------------------------------------------------------- the camera (y up; the view looks down -z)
struct Cam {
    float pos[3] = {0, 0, 0};
    float yaw = 0, pitch = 0;   // degrees: yaw 0 looks along +z, 90 along +x; pitch up positive
    float fov = 55;
};
constexpr float kDeg = 57.29577951f;
#if BENTLEY_AGL
Cam camFromWorld(const Mat4& m, float fov) {
    Cam c;
    for (int i = 0; i < 3; ++i) c.pos[i] = m.at(i, 3);
    const float fx = -m.at(0, 2), fy = -m.at(1, 2), fz = -m.at(2, 2);
    c.yaw = std::atan2(fx, fz) * kDeg;
    c.pitch = std::asin(std::clamp(fy / std::max(1e-6f, std::sqrt(fx * fx + fy * fy + fz * fz)), -1.0f, 1.0f)) * kDeg;
    c.fov = fov;
    return c;
}
Mat4 camWorld(const Cam& c) {
    const float y = c.yaw / kDeg, p = c.pitch / kDeg;
    const float f[3] = {std::sin(y) * std::cos(p), std::sin(p), std::cos(y) * std::cos(p)};
    const float z[3] = {-f[0], -f[1], -f[2]};
    float x[3] = {z[2], 0, -z[0]};   // (up = +y: x = up x z)
    const float xl = std::max(1e-6f, std::sqrt(x[0] * x[0] + x[2] * x[2]));
    x[0] /= xl, x[2] /= xl;
    const float u[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    Mat4 m;
    for (int r = 0; r < 3; ++r) m.at(r, 0) = x[r], m.at(r, 1) = u[r], m.at(r, 2) = z[r], m.at(r, 3) = c.pos[r];
    return m;
}
#endif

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
    cane::debugmenu::Menu menu;
    std::vector<std::function<void()>> deferred;   // (run at the next frame, outside the menu's navigation)
    // input (pad 1 as read: the keyboard's bindings and the menu keys are in it), before the filter
    ape::PadState raw;
    uint32_t rawPrev = 0, rawPressed = 0, menuPrev = 0;
    ape::MouseState mouse;
    bool f10Prev = false, f11Prev = false, f1Prev = false, f8Prev = false;
    double mxPrev = -1, myPrev = -1;
    // tools
    bool hudHidden = false, perf = false, readout = false;
    float speed = 1;
    bool timeFrozen = false;
    bool freeCam = false, freeCamInit = false;
    Cam fc;
    Freeze freeze = Freeze::Off;
    bool freezeHave = false;
    Cam frozen;
    cane::debugmenu::FollowAim aim;
    std::string freezeWorld;   // (the world it was chosen in: a level change turns it off)
    cane::debugmenu::Note note;
    // cheats
    bool invincible = false, autoplay = false, assist = false, noclip = false, unlockSession = false;
    dbg::NoclipInput noclipIn;
    Warp warp;
    int resetConfirm = 0;
    // the readout
    double fps = 0, frameMs = 0, tPrev = 0;
    // (the layout of the panel drawn last: the mouse's rows)
    float x0 = 0, x1 = 0, yFirst = 0, rowH = 0;
    int crow = 0;
    // test aid: BENTLEY_DEBUG_OPEN
    int openFrame = -1;
    std::vector<int> openRows;
    // test aid: BENTLEY_DEBUG_WARP
    std::vector<std::pair<int, std::string>> warps;
    std::string cheats;   // BENTLEY_DEBUG_CHEATS
    int cheatsFrame = -1;
};
State S;

void Status(const std::string& s) { S.menu.status(s); }
void Push(PAGEK k, int arg = 0) { S.menu.push(k, arg); }
void Close() { S.menu.close(S.raw.buttons); }

bool inMinigame() { return sc::Active() || sr::Active() || ae::Active(); }
bool minigameInfo(dbg::MinigameInfo& out) { return sc::Debug_Info(out) || sr::Debug_Info(out) || ae::Debug_Info(out); }

// may the menu open (the front end past its legal screens: their own sound pause, and the menu's pause would undo it)
bool canOpen() {
    if (!S.app) return false;
    return S.app->State(0) == 1 || S.app->State(1) >= 7;
}

// ---------------------------------------------------------------- the free camera, the freeze camera, the time
void setFreeCam(bool on) {
    if (on == S.freeCam) return;
    S.freeCam = on;
    S.freeCamInit = false;
    if (on && S.freeze != Freeze::Off) S.freeze = Freeze::Off;
    S.note.show(std::string("Free Camera: ") + StrOnOff(on));
}
std::string worldName() {
#if BENTLEY_AGL
    return world::Current().Loaded() ? world::Current().Name() : std::string();
#else
    return std::string();
#endif
}
void setFreeze(Freeze f) {
    if (S.freeze == Freeze::Off || f == Freeze::Off) S.freezeHave = false;
    if (S.freeze == Freeze::Off) S.freezeWorld = worldName();
    S.freeze = f;
    S.note.show(std::string("Freeze Camera: ") + cane::debugmenu::freezeName(f));
}
void setTimeFrozen(bool f) {
    S.timeFrozen = f;
    S.note.show(f ? "Time frozen" : "Time: " + cane::debugmenu::strSpeed(S.speed));
}
void setSpeed(float r) {
    S.speed = r;
    S.timeFrozen = false;
    S.note.show("Speed " + cane::debugmenu::strSpeed(r));
}

// ---------------------------------------------------------------- warps
void requestWarp(Warp::Kind kind, int hub = 0, const std::string& level = std::string()) {
    S.warp = Warp{};
    S.warp.kind = kind, S.warp.hub = hub, S.warp.level = level;
    S.freeCam = false;
    S.freeze = Freeze::Off;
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
const float kSpeedStops[] = {0.1f, 0.25f, 0.5f, 1.0f, 1.5f, 2.0f, 4.0f};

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

std::vector<ITEM> pageItems(const PAGE& page, std::string* title) {
    std::vector<ITEM> a;
    auto item = [&](const std::string& label, std::function<void()> pfn, const std::string& value = "", bool fSave = false) {
        ITEM it;
        it.label = label, it.value = value, it.fSave = fSave, it.pfn = std::move(pfn);
        a.push_back(std::move(it));
        return &a.back();
    };
    auto dim = [&](const std::string& label, const std::string& value = "") { item(label, nullptr, value)->fDim = true; };
    GameApp* app = S.app;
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
        item("Speed...", [] { Push(PK_Speed); }, S.timeFrozen ? std::string("Frozen") : cane::debugmenu::strSpeed(S.speed));
        item("Free Camera...", [] { Push(PK_FreeCam); },
             S.freeCam ? std::string("Free Camera") : S.freeze != Freeze::Off ? std::string("Freeze: ") + cane::debugmenu::freezeName(S.freeze) : std::string("Off"));
        item("Display...", [] { Push(PK_Display); });
        {
            const agl::DebugFlags& d = agl::Debug();
            const int c = int(d.lod0) + int(d.pvsOff) + int(d.faceCullOff) + int(d.maskOff) + int(d.layersOff);
            item("Render...", [] { Push(PK_Render); }, c ? std::to_string(c) + " on" : std::string("Normal"));
        }
        dbg::MinigameInfo mi;
        const bool mg = minigameInfo(mi);
        item("Reset World", [mg, mi] {
            if (mg && !mi.level.empty()) requestWarp(Warp::Stage, 0, mi.level), Status("reset: " + mi.level + " again");
            else requestWarp(Warp::Hub, 0), Status("reset: the street");
        }, mg ? mi.level : std::string("the hub: the street"));
        item("Close", [] { Close(); });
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
            S.deferred.push_back([] {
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
    }
    case PK_Speed: {
        *title = "Speed (game time scale)";
        item(std::string("Freeze Time (") + cane::debugmenu::kKeyFreezeTime + ")", [] {
            setTimeFrozen(!S.timeFrozen);
            if (S.timeFrozen) Close();
        }, StrOnOff(S.timeFrozen));
        for (float r : cane::debugmenu::kSpeedStops) {
            const std::string str = cane::debugmenu::strSpeed(r);
            item(str, [r, str] { setSpeed(r); Status("speed " + str); S.menu.apage.pop_back(); },
                 r == S.speed ? "(current)" : r == 1.0f ? "(normal)" : "");
        }
        dim("Keys", std::string(cane::debugmenu::kKeyFaster) + " faster, " + cane::debugmenu::kKeySlower + " slower");
        break;
    }
    case PK_FreeCam: {
        *title = "Free Camera";
        item(std::string("Free Camera (") + cane::debugmenu::kKeyFreeCam + ")", [] {
            setFreeCam(!S.freeCam);
            if (S.freeCam) Close();
        }, StrOnOff(S.freeCam) + "  (W A S D, Q E, right mouse; pad: sticks, R2 / L2, Select)");
        ITEM* pit = item(std::string("Freeze Camera (") + cane::debugmenu::kKeyFreezeCam + ")", [] {
            setFreeze(cane::debugmenu::freezeNext(S.freeze));
            if (S.freeze != Freeze::Off) Close();
        }, std::string("<  ") + cane::debugmenu::freezeName(S.freeze) + "  >");
        pit->pfnAdjust = [](int dir) {
            setFreeze(dir > 0 ? cane::debugmenu::freezeNext(S.freeze) : cane::debugmenu::freezeNext(cane::debugmenu::freezeNext(S.freeze)));
        };
        dim("  Fixed: the view stays. Follow: it turns to the player");
        dim("  You keep the controls; a new level turns it off");
        break;
    }
    case PK_Display:
        *title = "Display";
        item("Hide HUD (F11)", [] { S.hudHidden = !S.hudHidden; }, StrOnOff(S.hudHidden));
        item("Perf Display (FPS, Frame Time)", [] { S.perf = !S.perf; }, StrOnOff(S.perf));
        item("Position / Level Readout", [] { S.readout = !S.readout; }, StrOnOff(S.readout));
        break;
    case PK_Render: {
        *title = "Render (developers)";
        agl::DebugFlags& d = agl::Debug();
        item("LOD 0 Only", [] { agl::Debug().lod0 = !agl::Debug().lod0; }, StrOnOff(d.lod0));
        item("PVS Culling Off", [] { agl::Debug().pvsOff = !agl::Debug().pvsOff; }, StrOnOff(d.pvsOff));
        item("Back-Face Culling Off", [] { agl::Debug().faceCullOff = !agl::Debug().faceCullOff; }, StrOnOff(d.faceCullOff));
        item("Additive Mask Off", [] { agl::Debug().maskOff = !agl::Debug().maskOff; }, StrOnOff(d.maskOff));
        item("Scene Layers Off (System Cracker)", [] { agl::Debug().layersOff = !agl::Debug().layersOff; }, StrOnOff(d.layersOff));
        item("Draw Dump (next frame)", [] {
#if BENTLEY_AGL
            const std::string dir = (ape::Config().userDir.empty() ? std::string(".") : ape::Config().userDir) + "/debug";
            std::error_code ec;
            std::filesystem::create_directories(cane::path(dir), ec);
            const std::string file = dir + "/draws_" + std::to_string(ape::Frame()) + ".json";
            agl::RequestDrawDump(file);
            Status("draw dump: " + file);
#endif
        }, "<user-dir>/debug/");
        dim("  (the BENTLEY_AGL_* variables give the start values)");
        break;
    }
    }
    (void)app;
    return a;
}

// ---------------------------------------------------------------- input
bool key(int k) {
    GLFWwindow* w = ape::ApeCore_Window();
    return w && glfwGetKey(w, k) == GLFW_PRESS;
}

void applyCheats(const std::string& s) {
    auto has = [&](const char* n) { return s.find(n) != std::string::npos; };
    S.invincible = has("invincible"), S.noclip = has("noclip"), S.autoplay = has("autoplay"), S.assist = has("assist");
    S.unlockSession = has("unlock"), S.perf = has("perf"), S.readout = has("readout"), S.hudHidden = has("hud");
    if (has("freecam")) setFreeCam(true);
    if (has("frozen")) setTimeFrozen(true);
    if (has("follow")) setFreeze(Freeze::Follow);
    else if (has("fixed")) setFreeze(Freeze::Fixed);
    if (const size_t at = s.find("speed="); at != std::string::npos) setSpeed(float(std::atof(s.c_str() + at + 6)));
}

void inputFilter(ape::PadState& p, ape::MouseState& m) {
    S.raw = p;
    S.rawPressed = p.buttons & ~S.rawPrev;
    S.rawPrev = p.buttons;
    S.mouse = m;
    const bool f10 = key(GLFW_KEY_F10), f11 = key(GLFW_KEY_F11), f1 = key(GLFW_KEY_F1), f8 = key(GLFW_KEY_F8);
    const bool shift = key(GLFW_KEY_LEFT_SHIFT) || key(GLFW_KEY_RIGHT_SHIFT);
    const bool ctrl = key(GLFW_KEY_LEFT_CONTROL) || key(GLFW_KEY_RIGHT_CONTROL);
    const bool f10Pressed = f10 && !S.f10Prev, f11Pressed = f11 && !S.f11Prev;
    S.f10Prev = f10, S.f11Prev = f11;
    if (f11Pressed) S.hudHidden = !S.hudHidden, S.note.show(std::string("HUD: ") + (S.hudHidden ? "hidden" : "shown"));
    const bool combo = (p.buttons & ape::Pad_R1) && (S.rawPressed & ape::Pad_Select);   // R1 + Select (Sly 2's)
    bool take = S.menu.fOpen;
    if (f10Pressed || combo) {
        if (S.menu.fOpen) Close();
        else if (canOpen()) {
            S.menu.open();
            S.freeCam = false;   // (the free camera takes the window's input: the menu needs it)
            S.menuPrev = p.buttons;
            S.mxPrev = S.myPrev = -1;
            S.resetConfirm = 0;
        }
        take = true;
        if (!S.menu.fOpen) S.menu.grfMaskRelease = p.buttons;
    }
    // F1 / Shift+F1 / F8 / Shift+F8 / Ctrl+F8 (platform/debug_freeze.h; the menu closed)
    {
        using cane::debugmenu::TimeCamKey;
        const TimeCamKey k = S.menu.fOpen ? TimeCamKey::None : cane::debugmenu::timeCamKey(f1 && !S.f1Prev, f8 && !S.f8Prev, shift, ctrl);
        S.f1Prev = f1, S.f8Prev = f8;
        switch (k) {
        case TimeCamKey::FreeCam: setFreeCam(!S.freeCam); break;
        case TimeCamKey::FreezeCam: setFreeze(cane::debugmenu::freezeNext(S.freeze)); break;
        case TimeCamKey::FreezeTime: setTimeFrozen(!S.timeFrozen); break;
        case TimeCamKey::Faster: setSpeed(cane::debugmenu::speedFaster(S.speed)); break;
        case TimeCamKey::Slower: setSpeed(cane::debugmenu::speedSlower(S.speed)); break;
        case TimeCamKey::None: break;
        }
    }
    // the noclip's flight input (the raw pad; the keyboard: its bindings' stick, E / Q up / down, Shift / Ctrl)
    {
        auto ax = [](uint8_t v) { return std::abs(int(v) - 128) < 24 ? 0.0f : (float(v) - 128.0f) / 127.0f; };
        dbg::NoclipInput& n = S.noclipIn;
        n.x = ax(p.lx), n.y = -ax(p.ly);
        n.up = ((p.buttons & ape::Pad_R2) || key(GLFW_KEY_E) ? 1.0f : 0.0f) - ((p.buttons & ape::Pad_L2) || key(GLFW_KEY_Q) ? 1.0f : 0.0f);
        n.speed = (p.buttons & ape::Pad_R1) || shift ? 4.0f : (p.buttons & ape::Pad_L1) || ctrl ? 0.25f : 1.0f;
    }
    if (S.freeCam || S.timeFrozen) take = true;
    if (take) {
        p.buttons = p.pressed = 0;
        p.lx = p.ly = p.rx = p.ry = 128;
        m.clicked = m.rightClicked = m.moved = false;
        return;
    }
    // the noclip's own buttons are not the game's while it flies (System Cracker's beam is on R1 / R2)
    if (S.noclip && inMinigame()) {
        const uint32_t mine = ape::Pad_L1 | ape::Pad_R1 | ape::Pad_L2 | ape::Pad_R2;
        p.buttons &= ~mine, p.pressed &= ~mine;
    }
    // (a button held when the menu closed reaches the game only once released)
    const uint32_t g = S.menu.gate(p.buttons);
    p.pressed &= g;
    p.buttons = g;
}

void viewHookFn(agl::View& v);

// ---------------------------------------------------------------- the free camera's movement (each frame, real time)
void stepFreeCam(float dt) {
    if (!S.freeCam || !S.freeCamInit) return;
    const ape::PadState& p = S.raw;
    // Select leaves (R1 + Select opens the menu instead)
    if ((S.rawPressed & ape::Pad_Select) && !(p.buttons & ape::Pad_R1)) {
        setFreeCam(false);
        S.menu.grfMaskRelease |= p.buttons;
        return;
    }
    auto ax = [](uint8_t v) { return std::abs(int(v) - 128) < 20 ? 0.0f : (float(v) - 128.0f) / 127.0f; };
    float mx = ax(p.lx), my = -ax(p.ly), lx = ax(p.rx), ly = -ax(p.ry);
    float up = ((p.buttons & ape::Pad_R2) || key(GLFW_KEY_E) ? 1.0f : 0.0f) - ((p.buttons & ape::Pad_L2) || key(GLFW_KEY_Q) ? 1.0f : 0.0f);
    float speed = 12.0f;   // m/s
    if ((p.buttons & ape::Pad_R1) || key(GLFW_KEY_LEFT_SHIFT)) speed *= 5.0f;
    if ((p.buttons & ape::Pad_L1) || key(GLFW_KEY_LEFT_CONTROL)) speed *= 0.25f;
    // the look: the right stick, or the mouse while its right button is held
    if (GLFWwindow* w = ape::ApeCore_Window()) {
        double x = 0, y = 0;
        glfwGetCursorPos(w, &x, &y);
        static double px = -1, py = -1;
        if (glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS && px >= 0) {
            S.fc.yaw -= float(x - px) * 0.15f;
            S.fc.pitch -= float(y - py) * 0.15f;
        }
        px = x, py = y;
    }
    S.fc.yaw -= lx * cane::debugmenu::kFreeCamYawRate * dt;
    S.fc.pitch = std::clamp(S.fc.pitch + ly * cane::debugmenu::kFreeCamPitchRate * dt, -89.0f, 89.0f);
    const float y = S.fc.yaw / kDeg, pt = S.fc.pitch / kDeg;
    const float f[3] = {std::sin(y) * std::cos(pt), std::sin(pt), std::cos(y) * std::cos(pt)};
    const float r[3] = {-std::cos(y), 0, std::sin(y)};   // (the view's right: f x up)
    for (int i = 0; i < 3; ++i) S.fc.pos[i] += (f[i] * my + r[i] * mx + (i == 1 ? up : 0.0f)) * speed * dt;
}

// the freeze camera's / free camera's view put in (world::SetViewHook)
#if BENTLEY_AGL
void viewHookFn(agl::View& v) {
    if (!S.on) return;
    const Mat4 game = v.view.inverse();
    if (S.freeze != Freeze::Off && worldName() != S.freezeWorld) {
        S.freeze = Freeze::Off;   // (a new level: its own camera)
        S.note.show("Freeze Camera: Off (new level)");
    }
    if (S.freeze != Freeze::Off) {
        if (!S.freezeHave) {
            S.frozen = S.freeCam && S.freeCamInit ? S.fc : camFromWorld(game, v.fovY);
            S.freezeHave = true;
            S.aim.reset(90.0f - S.frozen.yaw, S.frozen.pitch);
            S.freeCam = false;
        }
        if (S.freeze == Freeze::Follow) {
            dbg::MinigameInfo mi;
            static double tPrev = 0;
            const double t = ape::Clock_Seconds();
            const float dt = tPrev > 0 ? float(std::clamp(t - tPrev, 0.0, 0.25)) : 1.0f / 60.0f;
            tPrev = t;
            if (minigameInfo(mi) && mi.hasPos) {
                // (FollowAim's yaw is about its third axis: ours is y, so x / z / y in, and its yaw 90 - ours)
                S.aim.step(S.frozen.pos[0], S.frozen.pos[2], S.frozen.pos[1], mi.pos[0], mi.pos[2], mi.pos[1], dt);
                S.frozen.yaw = 90.0f - S.aim.yaw;
                S.frozen.pitch = S.aim.pitch;
            }
        }
        v.view = camWorld(S.frozen).inverse();
        v.fovY = S.frozen.fov;
        return;
    }
    if (S.freeCam) {
        if (!S.freeCamInit) S.fc = camFromWorld(game, v.fovY), S.freeCamInit = true;
        v.view = camWorld(S.fc).inverse();
        v.fovY = S.fc.fov;
    }
}
#endif

// ---------------------------------------------------------------- the menu's frame
void updateMenu(float dt) {
    if (!S.menu.fOpen || S.menu.apage.empty()) return;
    const uint32_t pressed = S.raw.buttons & ~S.menuPrev;
    S.menuPrev = S.raw.buttons;
    PAGE& page = S.menu.apage.back();
    std::string title;
    std::vector<ITEM> items = pageItems(page, &title);
    if (items.empty()) {
        if (pressed & (ape::Pad_Circle | ape::Pad_Triangle | ape::Pad_Start)) {
            S.menu.apage.pop_back();
            if (S.menu.apage.empty()) Close();
        }
        return;
    }
    auto ax = [](uint8_t v) { return (float(v) - 128.0f) / 127.0f; };
    const float sy = ax(S.raw.ly), sx = ax(S.raw.lx);
    cane::debugmenu::NavInput in;
    in.dirUpDown = (S.raw.buttons & ape::Pad_Up) || sy < -0.5f ? -1 : (S.raw.buttons & ape::Pad_Down) || sy > 0.5f ? 1 : 0;
    in.dirLeftRight = (S.raw.buttons & ape::Pad_Right) || sx > 0.5f ? 1 : (S.raw.buttons & ape::Pad_Left) || sx < -0.5f ? -1 : 0;
    in.fRightPressed = (pressed & ape::Pad_Right) != 0;
    in.fLeftPressed = (pressed & ape::Pad_Left) != 0;
    in.fSelect = (pressed & ape::Pad_Cross) != 0;
    in.fBack = (pressed & (ape::Pad_Circle | ape::Pad_Triangle | ape::Pad_Start)) != 0;
    // the mouse: the row under it once it moves; a left click selects that row, a right click goes back
    const ape::MouseState& m = S.mouse;
    if (m.x >= 0 && S.crow > 0) {
        const bool over = m.x >= S.x0 && m.x < S.x1 && m.y >= S.yFirst && m.y < S.yFirst + S.rowH * float(S.crow);
        if (over && (m.x != S.mxPrev || m.y != S.myPrev) && S.mxPrev >= 0) in.irowMouse = page.itop + int((m.y - S.yFirst) / S.rowH);
        if (over && m.clicked) in.irowMouse = page.itop + int((m.y - S.yFirst) / S.rowH), in.fSelect = true;
        S.mxPrev = m.x, S.myPrev = m.y;
    }
    if (m.rightClicked) in.fBack = true;
    // (the Square binding is the left mouse button by default: a click is not also Cross)
    S.menu.navigate(items, in, dt, S.raw.buttons);
}

// ---------------------------------------------------------------- drawing (the GUI space, 1280 x 720 + the window's sides)
struct Text {
    std::unique_ptr<gui::Widget> root;
    gui::Widget* label = nullptr;
};
Text g_text;
gui::Font* font() {
    static gui::Font* f = nullptr;
    if (!f)
        for (const char* n : {"FontDetail", "FontMinigames", "FontBicom", "FontCopyright"})
            if ((f = gui::Font_Find(n))) break;
    return f;
}
bool textReady() {
    if (!font()) return false;
    if (!g_text.root) {
        g_text.root = std::make_unique<gui::Widget>();
        g_text.root->name = "DebugMenu";
        auto w = std::make_unique<gui::Widget>();
        w->kind = gui::WidgetKind::Label;
        w->align = gui::detail_ParseAlign("TL");
        w->anchor = gui::detail_ParseAlign("TL");
        w->leading = 0.5f;
        w->parent = g_text.root.get();
        g_text.label = w.get();
        g_text.root->children.push_back(std::move(w));
    }
    g_text.label->font = font();
    return true;
}
float textScale(float size) { return size / float(std::max(1, font()->LineHeight())); }
float textWidth(const std::string& s, float size) {
    if (!textReady() || s.empty()) return 0;
    gui::Widget& w = *g_text.label;
    w.string = s;
    w.scale[0] = w.scale[1] = textScale(size);
    float wd = 0, ht = 0;
    gui::Label_Measure(w, &wd, &ht);
    return wd * w.scale[0];
}
void drawText(const std::string& s, float x, float y, float size, const uint8_t c[4]) {
    if (!textReady() || s.empty()) return;
    gui::Widget& w = *g_text.label;
    w.SetString(s);
    w.position[0] = x, w.position[1] = y;
    w.scale[0] = w.scale[1] = textScale(size);
    std::memcpy(w.color, c, 4);
    gui::Gui_Draw(g_text.root.get());
}
void rect(float x0, float y0, float x1, float y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const uint8_t c[4] = {r, g, b, a};
    gui::DrawRect(0, x0, y0, x1, y1, c);
}

// the colours (Sly 2's, from the prototype: a grey title, green rows, the selected one light green; "[save]" orange)
const uint8_t kTitle[4] = {200, 200, 200, 255}, kItem[4] = {40, 150, 40, 255}, kSel[4] = {170, 255, 170, 255},
              kDim[4] = {84, 100, 84, 255}, kValue[4] = {130, 150, 130, 255}, kSave[4] = {255, 150, 40, 255},
              kHint[4] = {170, 170, 170, 255}, kNote[4] = {255, 255, 255, 255}, kTime[4] = {240, 220, 120, 255};

void drawPerf(float sx0, float sx1, float sy1) {
    std::vector<std::string> lines;
    char b[256];
    if (S.perf) {
        std::snprintf(b, sizeof b, "%.0f FPS  %.2f ms", S.fps, S.frameMs);
        lines.push_back(b);
    }
    if (S.readout) {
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
#if BENTLEY_AGL
        if (world::Current().Loaded()) {
            const Mat4& c = world::Current().Camera().world;
            const bool fc = S.freeCam && S.freeCamInit;
            std::snprintf(b, sizeof b, "camera %.2f %.2f %.2f%s%s", fc ? S.fc.pos[0] : c.at(0, 3), fc ? S.fc.pos[1] : c.at(1, 3), fc ? S.fc.pos[2] : c.at(2, 3),
                          fc ? "   (free camera)" : S.freeze != Freeze::Off ? "   (game camera; frozen view)" : "", S.noclip ? "   noclip" : "");
            lines.push_back(b);
        }
#endif
    }
    if (lines.empty()) return;
    const float size = 20.0f, dy = 24.0f;
    float w = 0;
    for (const std::string& l : lines) w = std::max(w, textWidth(l, size));
    const float x = sx1 - 16.0f - w, y = sy1 - 16.0f - dy * float(lines.size());
    rect(x - 10, y - 6, sx1 - 8, sy1 - 10, 0, 0, 0, 150);
    for (size_t i = 0; i < lines.size(); ++i) drawText(lines[i], x, y + dy * float(i), size, kValue);
    (void)sx0;
}

void drawNotes(float sx0, float sx1, float sy1) {
    if (S.note.shown() && !S.menu.fOpen) {
        const float size = 26.0f, w = textWidth(S.note.text, size), a = S.note.alpha();
        const float x = (sx0 + sx1) * 0.5f - w * 0.5f, y = 150.0f;
        rect(x - 14, y - 6, x + w + 14, y + size + 8, 0, 0, 0, uint8_t(150 * a));
        const uint8_t c[4] = {kNote[0], kNote[1], kNote[2], uint8_t(255 * a)};
        drawText(S.note.text, x, y, size, c);
    }
    const std::string ti = S.hudHidden ? std::string() : cane::debugmenu::strTimeIndicator(S.speed, S.timeFrozen);
    if (!ti.empty()) {
        const float size = 20.0f, w = textWidth(ti, size), x = sx0 + 20.0f, y = sy1 - 52.0f;
        rect(x - 8, y - 4, x + w + 8, y + size + 6, 0, 0, 0, 150);
        drawText(ti, x, y, size, kTime);
    }
}

void drawMenu(float sx0) {
    if (!S.menu.fOpen || S.menu.apage.empty()) return;
    const PAGE& page = S.menu.apage.back();
    std::string title;
    const std::vector<ITEM> items = pageItems(page, &title);
    constexpr float kTitleSize = 30.0f, kItemSize = 30.0f, kRow = 37.0f, kTop = 22.0f, kValueSize = 24.0f, kHintSize = 22.0f;
    const float x0 = sx0 + 22.0f, xText = x0 + 16.0f;
    const int crow = std::min<int>(cane::debugmenu::kRowsShown, int(items.size()) - page.itop);
    const std::string strSave = "  [save]";
    float w = textWidth(title, kTitleSize);
    for (int r = 0; r < crow; ++r) {
        const ITEM& it = items[size_t(page.itop + r)];
        float dx = textWidth(it.label, kItemSize);
        if (!it.value.empty()) dx += textWidth("   " + it.value, kValueSize);
        if (it.fSave) dx += textWidth(strSave, kValueSize);
        w = std::max(w, dx);
    }
    // the close keys as the active controller's icons ($BUTTON_*: the GUI's prompt glyphs)
    const bool keyboard = !cane::input::tracker().lastWasGamepad();
    const std::string hint = keyboard ? "$BUTTON_X Select    $BUTTON_CIRCLE Back    F10 Close"
                                      : "$BUTTON_X Select    $BUTTON_CIRCLE Back    $BUTTON_RTRIG1+$BUTTON_SELECT Close";
    w = std::max({w, textWidth(hint, kHintSize), 480.0f});
    const float yFirst = kTop + 12.0f + kRow + 6.0f;
    const float yHint = yFirst + kRow * float(crow) + 10.0f;
    const bool status = S.menu.fStatusShown();
    const float yStatus = yHint + 32.0f;
    const float y1 = (status ? yStatus : yHint) + 34.0f;
    S.x0 = x0, S.x1 = x0 + w + 32.0f, S.yFirst = yFirst, S.rowH = kRow, S.crow = crow;
    rect(x0, kTop, x0 + w + 32.0f, y1, 0, 0, 0, 190);
    drawText(title, xText, kTop + 10.0f, kTitleSize, kTitle);
    for (int r = 0; r < crow; ++r) {
        const int i = page.itop + r;
        const ITEM& it = items[size_t(i)];
        const float y = yFirst + kRow * float(r);
        const bool sel = i == page.isel;
        if (sel) rect(x0 + 6, y - 3, x0 + w + 26, y + kRow - 5, 60, 140, 60, 70);
        drawText(it.label, xText, y, kItemSize, it.fDim ? kDim : sel ? kSel : kItem);
        float x = xText + textWidth(it.label, kItemSize);
        if (!it.value.empty()) {
            const std::string s = "   " + it.value;
            drawText(s, x, y + 4.0f, kValueSize, sel ? kSel : kValue);
            x += textWidth(s, kValueSize);
        }
        if (it.fSave) drawText(strSave, x, y + 4.0f, kValueSize, kSave);
    }
    std::string h = hint;
    if (int(items.size()) > cane::debugmenu::kRowsShown) h += "    " + std::to_string(page.isel + 1) + " / " + std::to_string(items.size());
    if (page.isel >= 0 && page.isel < int(items.size()) && items[size_t(page.isel)].pfnAdjust) h += "    Left / Right: adjust";
    drawText(h, xText, yHint, kHintSize, kHint);
    if (status) drawText(S.menu.strStatus, xText, yStatus, kHintSize, kValue);
}

}  // namespace

// ---------------------------------------------------------------- the switches the game reads (game/debug.h)
namespace dbg {
bool On() { return S.on; }
bool Invincible() { return S.on && S.invincible; }
bool Autoplay() { return S.on && S.autoplay; }
bool Assist() { return S.on && S.assist; }
bool Noclip() { return S.on && S.noclip && !S.menu.fOpen; }
bool UnlockSession() { return S.on && S.unlockSession; }
NoclipInput NoclipPad() { return S.on ? S.noclipIn : NoclipInput{}; }
}  // namespace dbg

void DebugMenu_Init() {
    const char* env = std::getenv("BENTLEY_DEBUG");
    if (env && *env) S.on = std::strcmp(env, "0") != 0;
    else if (!ape::Config().userDir.empty()) S.on = cane::debugModeIn(cane::path(ape::Config().userDir) / "Debug Mode.ini");
    if (!S.on) return;
    ape::Log("debug mode: on (F10 / R1 + Select: the debug menu; notes/DEBUG.md)");
    ape::SetInputFilter(inputFilter);
#if BENTLEY_AGL
    world::SetViewHook(viewHookFn);
#endif
    // test aid: BENTLEY_DEBUG_OPEN="FRAME:ROW,ROW,..."
    if (const char* o = std::getenv("BENTLEY_DEBUG_OPEN"); o && *o) {
        S.openFrame = std::atoi(o);
        for (const char* p = std::strchr(o, ':'); p && *p; p = std::strchr(p + 1, ',')) S.openRows.push_back(std::atoi(p + 1));
    }
    // test aid: BENTLEY_DEBUG_WARP="FRAME:TARGET,..." (TARGET a stage "SparkRunnerC", "hubN" (the Hub page's row N),
    // "title", or "win": the menu's warps / Win Stage Now at those main-loop frames)
    if (const char* wv = std::getenv("BENTLEY_DEBUG_WARP"); wv && *wv) {
        const std::string s = wv;
        for (size_t i = 0; i < s.size();) {
            size_t e = s.find(',', i);
            if (e == std::string::npos) e = s.size();
            const std::string item = s.substr(i, e - i);
            if (const size_t c = item.find(':'); c != std::string::npos) S.warps.emplace_back(std::atoi(item.c_str()), item.substr(c + 1));
            i = e + 1;
        }
    }
    // test aids: BENTLEY_DEBUG_CHEATS="invincible,noclip,autoplay,assist,unlock,perf,readout,hud,freecam,follow,fixed,frozen,
    // speed=2[@FRAME]": the switches set at the start, or at main-loop frame FRAME
    if (const char* c = std::getenv("BENTLEY_DEBUG_CHEATS")) {
        S.cheats = c;
        const size_t at = S.cheats.find('@');
        S.cheatsFrame = at == std::string::npos ? -1 : std::atoi(S.cheats.c_str() + at + 1);
        if (S.cheatsFrame < 0) applyCheats(S.cheats);
    }
}

bool DebugMenu_On() { return S.on; }

void DebugMenu_Frame(GameApp& app, float dt) {
    if (!S.on) return;
    S.app = &app;
    // the readout's numbers (real time)
    const double t = ape::Clock_Seconds();
    if (S.tPrev > 0 && t > S.tPrev) {
        const double ft = t - S.tPrev;
        S.frameMs = S.frameMs > 0 ? S.frameMs * 0.9 + ft * 100.0 : ft * 1000.0;
        S.fps = S.frameMs > 0 ? 1000.0 / S.frameMs : 0;
    }
    S.tPrev = t;
    // (the test aid: open and walk the rows)
    if (S.openFrame >= 0 && ape::Frame() >= S.openFrame) {
        const int k = ape::Frame() - S.openFrame;
        if (k == 0 && !S.menu.fOpen) S.menu.open();
        else if (k >= 1 && k <= int(S.openRows.size()) && S.menu.fOpen) {
            PAGE& page = S.menu.apage.back();
            std::string title;
            std::vector<ITEM> items = pageItems(page, &title);
            const int r = S.openRows[size_t(k - 1)];
            if (r >= 0 && r < int(items.size())) {
                page.isel = r;
                page.itop = std::max(0, r - cane::debugmenu::kRowsShown + 1);
                if (k < int(S.openRows.size()) && items[size_t(r)].pfn) items[size_t(r)].pfn();   // (the last row: selected only)
            }
        }
        if (k > int(S.openRows.size())) S.openFrame = -1;
    }
    if (S.cheatsFrame >= 0 && ape::Frame() == S.cheatsFrame) applyCheats(S.cheats);
    for (const auto& [f, target] : S.warps) {
        if (f != ape::Frame()) continue;
        ape::Log("debug menu (test): %s @%d", target.c_str(), f);
        if (target == "title") requestWarp(Warp::Title);
        else if (target.rfind("hub", 0) == 0) requestWarp(Warp::Hub, std::clamp(std::atoi(target.c_str() + 3), 0, int(std::size(kHub)) - 1));
        else if (target == "win") S.deferred.push_back([] { sc::Debug_Win() || sr::Debug_Win() || ae::Debug_Win(); });
        else requestWarp(Warp::Stage, 0, target);
    }
    std::vector<std::function<void()>> d;
    d.swap(S.deferred);
    for (auto& f : d) f();
    stepWarp(app);
    updateMenu(dt);
    stepFreeCam(std::clamp(dt, 0.0f, 0.1f));
    // (Freeze Time ends at a level change, as Sly 2's)
    static std::string lastWorld;
    if (const std::string wn = worldName(); wn != lastWorld) {
        if (S.timeFrozen && !lastWorld.empty()) S.timeFrozen = false, S.note.show("Time: " + cane::debugmenu::strSpeed(S.speed) + " (new level)");
        lastWorld = wn;
    }
    S.note.tick(dt);
    S.menu.tick(dt);
    // (the sounds wait while the world does: the menu open or the time frozen)
    static bool paused = false;
    const bool want = DebugMenu_WorldPaused();
    if (want != paused) snd::SoundMgr_Pause(want), paused = want;
}

bool DebugMenu_WorldPaused() { return S.on && (S.menu.fOpen || S.timeFrozen); }
float DebugMenu_TimeScale() { return S.on ? S.speed : 1.0f; }
bool DebugMenu_HudHidden() { return S.on && S.hudHidden; }

void DebugMenu_Draw() {
    if (!S.on) return;
    const bool any = S.menu.fOpen || S.perf || S.readout || S.note.shown() || S.timeFrozen || S.speed != 1.0f;
    if (!any || !textReady()) return;
    float sx0, sy0, sx1, sy1;
    gui::ScreenRect(&sx0, &sy0, &sx1, &sy1);
    gui::GuiRenderer& r = gui::Renderer();
    r.Begin();
    drawPerf(sx0, sx1, sy1);
    drawNotes(sx0, sx1, sy1);
    drawMenu(sx0);
    r.End();
    (void)sy0;
}

}  // namespace game
