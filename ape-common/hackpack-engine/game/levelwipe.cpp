// The loading screen between two levels (notes/GUI.md "The LevelWipe"): GameApp vf24's level change (L1 3 / 1:
// FUN_0028d2a8 shows the old level's "LevelWipe" HUD, FUN_00374110 / FUN_00373fa4 its hint and counters; the new level's
// "LevelWipe" is shown at its idle and FUN_0028d390 plays its outro once the level is in). The wipe HUD class is
// C8e0e08 (Entities.xmb h_e131e1a4; ctor FUN_0027dc48): the FrontEnd's is Wipes/Death (STATIC_DeathWipe: the diagonal stripes, the Sly
// mask, the coins and the present), a System Cracker stage's Wipes/Hacking (STATIC_HackingWipe: the green code).
#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/rng.h"
#include "../ape/tune.h"
#include "../ui/gui_widget.h"
#include "save.h"
#include "director.h"
#include "game.h"
#include "gui.h"
#include "alterego.h"
#include "sparkrunner.h"
#include "systemcracker.h"
#if BENTLEY_AGL
#include "../world/hud3d.h"
#endif

namespace game {
namespace {
enum class Phase { Off, In, Load, Hold, Out };
struct State {
    Phase phase = Phase::Off;
    float time = 0, covered = 0;
    float hold = 2.1f;   // the outro's start after the press (the original's load time of the new level)
    bool restart = false;   // FUN_0028d46c's restart: no hint or counters, the outro right after the intro
    bool pulseIcon = false;
    double loadStarted = 0;
    bool hurry = false;     // (the debug menu's warps: no hold for the original's load time)
    std::function<bool()> load;
    std::function<void()> revealed;
    std::string hint;
    std::string hud = "LevelWipe";   // the wipe HUD (GameApp's restart after a loss: "DeathWipe")
    int counts[4]{};   // SR coins, AE coins, SC coins, presents (FUN_002c9de8 / 2c9ad0 / 2c9c54 / 2ec20c)
} g;

// FUN_00373c38: a job's hints ($HINT_<game>_<level>_<job>_%03d) or a level's ($HINT_<game>_<level>_%03d) when the
// episode / job gives a chance (h_74bc9c7b) and a count: the Hackpack's three Episode.xml give none, so the general
// ones: Game.LoadingScreen.TextPrefix (HINT_GENERAL_) + 1 .. Game.LoadingScreen.NumText, the game RNG's state modulo
// the count (then a step)
std::string pickHint() {
    static ape::TuneRef num("Game.LoadingScreen.NumText"), prefix("Game.LoadingScreen.TextPrefix");
    int n = num->i;
    const std::string pre = prefix->s.empty() ? "HINT_GENERAL_" : prefix->s;
    // (the tuning's count, else as many as the string table has)
    if (n <= 0) {
        char key[64];
        while (n < 999) {
            std::snprintf(key, sizeof key, "%s%03d", pre.c_str(), n + 1);
            if (!gui::Strings_Get(ape::HashName(key))) break;
            ++n;
        }
    }
    if (n <= 0) return "";
    const uint32_t k = ape::GameRng().Mod(uint32_t(n));
    char key[64];
    std::snprintf(key, sizeof key, "$%s%03d", pre.c_str(), int(k) + 1);
    return key;
}

// the counters (FUN_002c9de8 / 2c9ad0 / 2c9c54 / 2ec20c): each arcade's tokens (ArcadeIndex 0 Spark Runner, 1 System
// Cracker, 2 Alter Ego) and the presents unwrapped at the prize counter (the save's)
void counts(int out[4]) {
    out[0] = save::Tokens(0), out[1] = save::Tokens(2), out[2] = save::Tokens(1);
    out[3] = int(save::PrizesUnwrapped());
}

// FUN_00373fa4: the texts of the level's wipe (its 3DTextObjects Hint, SRCoins, AECoins, SCCoins, Presents)
void setTexts() {
    Hud* h = Hud_Find(g.hud);
    if (!h) return;
    // (a restart's page: no texts at all, the counters' "0"s neither -- RPCS3 hub2c restart_004762)
    auto n = [](int k) { return g.restart ? std::string() : std::to_string(k); };
    const std::string v[5] = {g.hint, n(g.counts[0]), n(g.counts[1]), n(g.counts[2]), n(g.counts[3])};
    static const char* ids[5] = {".Hint", ".SRCoins", ".AECoins", ".SCCoins", ".Presents"};
    for (HudText& t : h->texts) {
        if (!t.frame || t.text2D.empty()) continue;
        for (int k = 0; k < 5; ++k) {
            const std::string& pf = t.parentFrame;
            const size_t n = std::char_traits<char>::length(ids[k]);
            if (pf.size() < n || pf.compare(pf.size() - n, n, ids[k]) != 0) continue;
            if (gui::Widget* label = t.frame->Find(t.text2D)) label->SetString(v[k]);
        }
    }
}

// C8e0e08::vf1c with the HUD's h_2ec1584c set (the "DeathWipe" entity GameApp's restart shows through
// FUN_00287e3c("DeathWipe") / FUN_0028d46c): the hint's and the counters' handles hidden (STATIC_DW* / STATIC_HW*
// Hint / SRCoins / AECoins / SCCoins / PresentsHandle, FUN_0027dc48), so a restart's page shows neither the texts nor
// the coins and the present (RPCS3 srS_boards play_005592..5610). Ours shows the level's LevelWipe for both: the
// handles hidden for a restart, shown again for a level change.
// Sly 4's wipe class (vtable 0xb1f840, ctor FUN_0035a5b0) looks up its own six by name hash: STATIC_DWHintHandle,
// Bottle, Treasure, Safe, Mask, Trophy (+0xbc .. +0xd0: the death page's stats; RPCS3 sc01die: none on a restart)
void restartHandles(bool hidden) {
#if BENTLEY_AGL
    static const char* kHandles[] = {"Hint", "SRCoins", "AECoins", "SCCoins", "Presents", "Bottle", "Treasure", "Safe", "Mask", "Trophy"};
    for (const char* pre : {"STATIC_DW", "STATIC_HW"})
        for (const char* h : kHandles) world::Hud3D_SetPartHidden(g.hud, std::string(pre) + h + "Handle", hidden, true);
#else
    (void)hidden;
#endif
}

void hideWipeLogo(bool hidden) {
#if BENTLEY_AGL
    // Each wipe has three sibling handles for the logo and its two trails.
    for (const char* part : {"STATIC_DeathWipeCHandle", "STATIC_DeathWipeDHandle", "STATIC_DeathWipeEHandle",
                             "STATIC_HWCHandle", "STATIC_HWDHandle", "STATIC_HWEHandle"})
        world::Hud3D_SetPartHidden(g.hud, part, hidden, true);
#else
    (void)hidden;
#endif
}

int phase3D() {
#if BENTLEY_AGL
    return world::Hud3D_Phase(g.hud);
#else
    return -1;
#endif
}
} // namespace

bool LevelWipe_Start(std::function<bool()> load, std::function<void()> revealed, bool restart, const char* hud) {
    if (g.phase != Phase::Off) return false;
    g = State{};
    if (hud && Hud_Find(hud)) g.hud = hud;
    g.load = std::move(load), g.revealed = std::move(revealed);
    g.restart = restart;
    // (a restart's page has no texts: FUN_0028d46c puts the wipe at its idle without FUN_00373fa4; RPCS3 srS_boards
    // play_005592..5610: the black page with the Sly mask only)
    if (!restart) g.hint = pickHint(), counts(g.counts);
    ape::TraceCall("LevelWipe", "in %s @%d", g.hint.c_str(), ape::Frame());
    Hud_Show(g.hud);
    restartHandles(restart);
    setTexts();
    g.phase = Phase::In;
    return true;
}

bool LevelWipe_Active() { return g.phase != Phase::Off; }
void LevelWipe_Hurry() { g.hurry = true; }
bool LevelWipe_Covered() { return g.phase == Phase::In || g.phase == Phase::Load || g.phase == Phase::Hold; }

void LevelWipe_Update(float dt) {
    if (g.phase == Phase::Off) return;
    g.time += dt;
    // (the black's length: the time the original takes to load the new level; ours loads at once, so the page holds
    // until then: a stage, RPCS3's outro 130-165 frames after the press (gui4_a, gui3_b): 2.1 s; the FrontEnd (back to
    // the arcade), the outro ~425 frames after the press (gui4_a exit_*: covered at 5576, the page until ~5965, the
    // press at 5540): 7.1 s)
    // (the intro: until its clip ends (FUN_0058230c: the wipe's state 3) -- the hacking code's is 2.467 s, the
    // DeathWipe's 1 s; kIn only guards a wipe without a clip)
    static const float kIn = 4.0f, kStageHold = 2.1f, kFrontEndHold = 7.1f;
    switch (g.phase) {
    case Phase::In: {
        // the old level's wipe: its intro (the stripes) until the screen is covered
        const int p = phase3D();
        if (p == 3 || p <= 0 || g.time > kIn) g.phase = Phase::Load;
        break;
    }
    case Phase::Load: {
        // the new level behind it (the caller's load: the world, the directors, the HUDs); then its own wipe at idle
        g.loadStarted = ape::Clock_Seconds();
        const bool ok = g.load ? g.load() : true;
        g.load = nullptr;
        if (!ok) ape::Log("levelwipe: the load failed");
        g.hold = g.restart || g.hurry ? 0.0f : sc::Active() || sr::Active() || ae::Active() ? kStageHold : kFrontEndHold;
        Hud_Show(g.hud);
        restartHandles(g.restart);
        // LoadingScreen_Begin(0) keeps the boot icon bound while the original loads over the hint page.
        // Hide the wipe's mesh during that handoff. Its authored intro and outro still use the mesh.
        const Hud* h = Hud_Find(g.hud);
        g.pulseIcon = h && h->has3D && LoadingScreen_HasIcon();
        if (g.pulseIcon) hideWipeLogo(true);
#if BENTLEY_AGL
        world::Hud3D_HoldAtOutroStart(g.hud, true);
#endif
        setTexts();
        g.covered = 0;
        g.phase = Phase::Hold;
        ape::TraceCall("LevelWipe", "loaded @%d", ape::Frame());
        break;
    }
    case Phase::Hold:
        g.covered += dt;
        if (g.time >= g.hold && (g.restart || g.covered >= 0.25f)) {
            // FUN_0028d390: the outro (the hacking code / the stripes out); the level under it
            if (g.pulseIcon) hideWipeLogo(false);
#if BENTLEY_AGL
            world::Hud3D_HoldAtOutroStart(g.hud, false);
#endif
            Hud_Hide(g.hud);
            g.phase = Phase::Out;
            ape::TraceCall("LevelWipe", "out @%d", ape::Frame());
            // the level's menu under the outro: the new level's mechanic runs from the load's end (GameApp vf24 state 1
            // plays FUN_0028d390 and the level's update starts with it), so its ChallengeMenu HUD (FUN_002d1f30 /
            // FUN_002e08a0 / FUN_002beb18) plays its intro under the wipe and the outro reveals it whole (RPCS3
            // gui4_a load_5301, gui4_b srload_6830: the menu complete the first frame after the green code); its buttons
            // wait for the wipe's end (LevelWipe_Active)
            if (g.revealed) {
                auto f = std::move(g.revealed);
                g.revealed = nullptr;
                f();
            }
        }
        break;
    case Phase::Out: {
        const Hud* h = Hud_Find(g.hud);
        if (!h || (!h->shown && !h->busy3D && h->alpha <= 0)) {
            g.phase = Phase::Off;
            ape::TraceCall("LevelWipe", "done @%d", ape::Frame());
        }
        break;
    }
    case Phase::Off:
        break;
    }
}

void LevelWipe_DrawLoadingIcon() {
    if (g.phase != Phase::Hold || !g.pulseIcon) return;
    const double elapsed = ape::Config().fixedStep ? double(g.covered) : ape::Clock_Seconds() - g.loadStarted;
    LoadingScreen_DrawIcon(elapsed);
}

} // namespace game
