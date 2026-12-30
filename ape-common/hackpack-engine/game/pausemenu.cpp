// The minigames' pause menu (notes/GUI.md "The pause menu"): GameApp's HUD state 4 (FUN_00332df0: the level's HUD menu
// "PauseMenu", STATIC_PauseMenu, state "Main"; the pause blur and tint FUN_00332c14) with Common.3DElements.Pause.Menu:
// Restart (Reset, $STR_RESTART_CHECKPOINT) / Options / Challenges (Progress) / Exit (Quit). Load is available in the hub.
// (QoL) Trophies above Exit, Exit Game under it.
// Save and More Sly are hidden (the original's fifth stage row, RPCS3 gui3_b "pause_*": the CrossSellMenu ad for the PSN store,
// whose × opens the store: dead for the port; user decision 2026-11-25: the row removed, the others moved up as the
// original's FUN_003438a0 does when it hides MoreSly -- Quit takes the hidden row's place, the same spacing). Options opens the Game page (the main menu's
// Options, game/frontend.cpp) in the same HUD menu (its state Options_Game: the frame widens). Challenges (HUD state 11,
// FUN_003438a0's "Progress" -> FUN_002cea48) shows the stage's ChallengePause HUD (the ChallengeMenu prefab: the
// challenges, the won rows' tokens, each row's progress in its Bonus text). Shared by the three minigames.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../middleware/sound.h"
#include "../ui/gui_widget.h"
#include "arcade.h"
#include "director.h"
#include "game.h"
#include "gui.h"
#include "hackpack_guest.h"
#include "minigame_mission.h"
#include "qol.h"
#include "trophies/trophies.h"
#if BENTLEY_AGL
#include "../world/hud3d.h"
#endif

namespace game {
namespace {
const char* kHud = "PauseMenu";
const char* kChallenges = "ChallengePause";
// every HUD the game shows (the corner prompts, Spark Runner's Timer / PointCounter, the meters ...) is hidden under the
// pause menu and back after it (FUN_00332df0 state 4 -> FUN_00288e00: each shown HUD but RippleWipe and four others
// hidden and listed; FUN_0034b0e8 -> FUN_00289030 shows them again; RPCS3 hub2a "pause": no Timer); not the pause's
// own HUDs, its prompts, the message box and the wipes
bool keepShown(const std::string& n) {
    static const char* kKeep[] = {"PauseMenu", "ChallengePause", "CrossSellMenu", "Prompt", "LeftButton", "RightButton", "LeftBuyButton",
                                  "RightBuyButton", "RippleWipe", "LevelWipe", "DeathWipe", "RestartWipe", "FX_AutoSave"};
    for (const char* k : kKeep)
        if (n == k) return true;
    return false;
}
void hideGameHuds(std::vector<std::string>& hidden) {
    for (const auto& [n, h] : Hud_All())
        if (h && h->shown && !keepShown(n)) {
            Hud_Hide(n);
            if (std::find(hidden.begin(), hidden.end(), n) == hidden.end()) hidden.push_back(n);
        }
}
enum class Page { Main, Options, Load, Challenges, Trophies, Confirm, ClosingMenu, ClosingPrompt };
enum class PageTurn { None, FadeOut, Contract, Resize, FadeIn };
struct State {
    std::vector<std::string> hidden;
    bool open = false;
    const hackpack::guest::PauseMenu* host = nullptr;
    PauseScope scope = PauseScope::Stage;
    Page page = Page::Main;
    PageTurn pageTurn = PageTurn::None;
    bool blur = false;
    bool loadOpen = false;
    int mainFocus = 0;
    PauseChallenges challenges;
    gui::MenuNav nav;
    std::string navFrame;
    PauseAction confirm = PauseAction::Resume;   // Question or action pending the HUD outro
    bool exitGame = false;                  // (QoL) Page::Confirm asks Exit Game
    bool exitPlayed = false;                // .PauseMenu_Exit played (Restart / Exit closed the menu for their question)
} g;

// a string table entry as text, its first number placeholder filled
std::string str(const std::string& k0, long number = -1) {
    const std::string k = !k0.empty() && k0[0] == '$' ? k0.substr(1) : k0;
    const char* t = gui::Strings_Get(ape::HashName(k));
    std::string out = t ? t : k;
    if (number >= 0)
        for (const char* ph : {"%d", "%i", "%u", "%s", "%ld"})
            if (const size_t at = out.find(ph); at != std::string::npos) {
                out.replace(at, std::char_traits<char>::length(ph), std::to_string(number));
                break;
            }
    return out;
}

// the rows the minigames show, 60 units apart (the frame's own spacing): Challenges only with the stage's
// ChallengePause HUD; More Sly never (its row hidden as FUN_003438a0 hides it when FUN_002c286c says the ad is off: the
// rows below move up into its place; the focus list is built from the visible rows, so the wrap goes from the last row to Restart)
gui::Widget* menuFrame() {
    Hud* hud = Hud_Find(kHud);
    if (!hud) return nullptr;
    for (const HudText& text : hud->Active())
        if (text.textFrame == "Menu") return text.frame;
    return nullptr;
}

constexpr float kRowStep = 60;
constexpr float kExitWidth = 520;

// The menu's board: the original's, which holds five short rows (0, 0), or the original's own next size, wider and
// taller (its clips PauseMenu_XExpandA, XYExpandA and the Contract ones), for a sixth row and long translations.
void setBoard(int x, int y) {
    Hud* hud = Hud_Find(kHud);
    if (!hud) return;
    if (x || y) hud->sizeFor["Main"] = {x, y};
    else hud->sizeFor.erase("Main");
#if BENTLEY_AGL
    if (hud->shown) world::Hud3D_ResizeMenu(kHud, "Main");
#endif
}

// (QoL) the Trophies row (ape-common/trophies), as in the main menu: not in Sly 4's hacking missions, whose trophies
// are Sly 4's
bool trophiesRow(gui::Widget* m) {
    if (mission::Current() || !ape::trophies::Initialized()) return false;
    gui::Widget* w = m->Child("Trophies");
    if (!w) {
        gui::Widget* t = m->Child("Options");
        if (!t) return false;
        w = gui::Gui_CloneChild(*t, m, "Trophies");
        w->wrap = std::max(w->wrap, 1000.0f);   // (one line, as the other rows)
        w->focused = false;
    }
    w->SetString(ape::trophies::MenuLabel());
    return true;
}

void layout(gui::Widget* m) {
    if (!m) return;
    for (const char* hide : {"SaveGame", "MoreSly"})
        if (gui::Widget* w = m->Child(hide)) w->SetVisible(false);
    if (mission::Current()) {
        for (const char* hide : {"Unlockables", "Cloud", "SkipCinematic", "Safehouse"})
            if (gui::Widget* w = m->Child(hide)) w->SetVisible(false);
    }
    qol::EnsureExitRow(m, "Quit", 0);   // (QoL, game/qol.h: Exit Game after Exit)
    const bool trophies = trophiesRow(m);
    float y = 0;
    const bool stage = g.scope == PauseScope::Stage;
    for (const std::string_view n : {"Reset", "Options", "Progress", "LoadGame", "Trophies", "Quit", "ExitGame"}) {
        gui::Widget* w = m->Child(n.data());
        if (!w) continue;
        const bool on = n == "Options" || n == "ExitGame" || (n == "Trophies" && trophies) ||
                        (n == "LoadGame" ? !stage : stage && n != "Trophies" && (n != "Progress" || Hud_Find(kChallenges)));
        w->SetVisible(on);
        if (on && m->rowSpacing == 0) w->position[1] = y, y += kRowStep;
    }
    // (a long translation of the last row, "Tillbaka till startprogrammet", stays between the board's corners)
    if (gui::Widget* exit = m->Child("ExitGame"))
        if (const gui::Widget* row = m->Child("Options")) {
            float width = 0, height = 0;
            gui::Label_Measure(*exit, &width, &height);
            exit->scale[0] = exit->scale[1] = std::min(row->scale[0], kExitWidth / std::max(1.0f, width));
        }
    if (trophies) setBoard(1, stage ? 1 : 0);   // (a stage's six rows: taller too)
}

void showMain(const char* frameScript = nullptr) {
    Hud_SetMenuState(kHud, "Main", frameScript);
    gui::Widget* menu = menuFrame();
    layout(menu);
    g.nav.focus = 0;
    g.nav.Build(menu);
    // (the rows wrap: RPCS3 hub2a p_opt_4, three downs from Challenges land on Restart)
    g.nav.wrap = true;
    g.nav.SetFocus(g.mainFocus, true);
    g.navFrame.clear();
    g.page = Page::Main;
}

void mainPrompts(bool on) {
    if (on) {
        Hud_Show("LeftButton", "$STR_BACK $BUTTON_CIRCLE");
        Hud_Show("RightButton", "$BUTTON_X $STR_ENTER");
    } else {
        Hud_Hide("LeftButton");
        Hud_Hide("RightButton");
    }
}

// FUN_002cea48: the ChallengePause HUD: the title, the challenges, each row's progress ("%d %%" in its Bonus text), the
// won rows' tokens (STATIC_ChalMenuToken<k> with the arcade's token), the other arcades' art hidden
void showChallenges() {
    Hud* h = Hud_Find(kChallenges);
    if (!h) return;
#if BENTLEY_AGL
    // FUN_002cea48 hides the pause prefab and the Enter prompt while preserving their state.
    world::Hud3D_SetVisible(kHud, false);
    world::Hud3D_SetVisible("RightButton", false);
#endif
    Hud_Show(kChallenges);
    const PauseChallenges& c = g.challenges;
    for (HudText& t : h->Active()) {
        if (!t.frame) continue;
        gui::Widget* label = t.frame->Find(t.text2D);
        if (!label) continue;
        const std::string& pf = t.parentFrame;
        auto ends = [&](const std::string& s) { return pf.size() >= s.size() && pf.compare(pf.size() - s.size(), s.size(), s) == 0; };
        std::string text;
        for (size_t k = 0; k < 5; ++k) {
            if (ends(".Challenge" + std::to_string(k + 1)) && k < c.texts.size()) text = c.texts[k];
            if (ends(".Bonus" + std::to_string(k + 1)) && k < c.texts.size()) {
                const float p = k < c.progress.size() ? std::clamp(c.progress[k], 0.0f, 1.0f) : 0.0f;
                char b[32];
                std::snprintf(b, sizeof b, "%d %%", int(p * 100.0f));
                text = b;
            }
        }
        if (ends(".Title")) text = str("STR_CHALLENGES");
        if (label->string != text) label->SetString(text);
    }
#if BENTLEY_AGL
    static const char* kTags[] = {"SC", "SR", "AE"};
    const std::string tag = c.tag.empty() ? "SC" : c.tag;
    for (const char* other : kTags) {
        if (tag == other) continue;
        world::Hud3D_SetPartHidden(kChallenges, std::string("STATIC_ChalMenu") + other + "Token", true, true);
        for (int k = 1; k <= 5; ++k) world::Hud3D_SetPartHidden(kChallenges, std::string("STATIC_ChalMenu") + other + "Open" + std::to_string(k), true, true);
    }
    for (int k = 1; k <= 5; ++k) {
        const std::string tok = "STATIC_ChalMenuToken" + std::to_string(k);
        const bool row = size_t(k - 1) < c.texts.size();
        const bool won = row && ((c.bits >> (k - 1)) & 1);
        world::Hud3D_SetPartHidden(kChallenges, tok, !won);
        world::Hud3D_SetFace(kChallenges, tok, won && tag != "SC" ? "STATIC_ChalMenu" + tag + "Token" : "");
        world::Hud3D_SetPartHidden(kChallenges, "STATIC_ChalMenuTokenShine" + std::to_string(k), true);
    }
    // (the final score's panel is the results')
    for (const char* l : {"A", "B", "C", "D", "E", "F"}) world::Hud3D_SetPartHidden(kChallenges, std::string("STATIC_ChalMenuFSLoz") + l, true, true);
#endif
    g.page = Page::Challenges;
    ape::TraceCall("PauseMenu", "challenges @%d", ape::Frame());
}

// Restart / Exit (FUN_003438a0 "Reset" / "Quit": HUD state 0x19 with +0x22 = 3 / 1): the pause menu closes and
// FUN_00359ed0 asks first with the Prompt HUD (FUN_00333cbc: HUD state 3, a message box over the pause blur):
// "$HUD_PROMPT_CHECKPOINT" ("Are you sure you want to restart checkpoint?") / "$HUD_PROMPT_FRONTEND" ("Are you sure you
// want to exit? ..."), "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO"; × does it, ○ goes back to the game (RPCS3 hub2a
// p_opt_4 / p_opt_back4: the stage plays on after No; gui43 waited at the Exit prompt)
void showConfirm(PauseAction action) {
    Hud_Show("Prompt");
    if (gui::Widget* d = gui::Gui_Find("Common.3DElements.Prompt.Desc.Text.Msg"))
        d->SetString(action == PauseAction::Restart ? "$HUD_PROMPT_CHECKPOINT" : "$HUD_PROMPT_FRONTEND");
    if (gui::Widget* b = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg")) b->SetString("$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO");
    g.confirm = action;
    g.exitGame = false;
    g.page = Page::Confirm;
    ape::TraceCall("PauseMenu", "confirm %d @%d", int(action), ape::Frame());
}

// (QoL) the Trophies page over the pause menu, which waits as it is (as under the challenges' page)
void showTrophies(bool on) {
#if BENTLEY_AGL
    for (const char* n : {kHud, "LeftButton", "RightButton"}) world::Hud3D_SetVisible(n, !on);
#endif
    if (on) ape::trophies::List_Open();
    else if (ape::trophies::List_IsOpen()) ape::trophies::List_Close();
    g.page = on ? Page::Trophies : Page::Main;
    ape::TraceCall("PauseMenu", "trophies %s @%d", on ? "open" : "close", ape::Frame());
}

void setPauseBlur(bool on) {
    if (on == g.blur) return;
    if (on) ScreenFx_PauseOn();
    else ScreenFx_PauseOff();
    g.blur = on;
}

void hideChallenges() {
    Hud_Hide(kChallenges);
#if BENTLEY_AGL
    world::Hud3D_HideNow(kChallenges);
    world::Hud3D_SetVisible(kHud, true);
    world::Hud3D_SetVisible("RightButton", true);
#endif
}

bool hudOutroPlaying(const char* name) {
    const Hud* hud = Hud_Find(name);
    return hud && hud->busy3D;
}

void closeMenu(PauseAction action) {
    snd::SoundMgr_Play(".PauseMenu_Exit");
    g.exitPlayed = true;
    g.confirm = action;
    g.page = Page::ClosingMenu;
    setPauseBlur(false);
    Hud_Hide(kHud, "Default_Shutdown");
    mainPrompts(false);
}

// FUN_00293a04 and C8e0f88::vf08 wait for the old frame's shutdown script,
// then play the size clip and start the new frame's init script.
void turnPage(Page page) {
    g.page = page;
    g.pageTurn = PageTurn::FadeOut;
    if (Hud* hud = Hud_Find(kHud))
        for (const HudText& text : hud->Active())
            if (text.frame) text.frame->RunScript("Default_Shutdown");
    ape::TraceCall("PauseMenu", "page fade out @%d", ape::Frame());
}

bool pageScriptRunning() {
    Hud* hud = Hud_Find(kHud);
    return hud && std::any_of(hud->Active().begin(), hud->Active().end(), [](const HudText& text) {
        return text.frame && text.frame->ScriptRunning();
    });
}

void updatePageTurn() {
    const char* state = g.page == Page::Main ? "Main" : "Options_Game";
    switch (g.pageTurn) {
    case PageTurn::FadeOut:
        if (pageScriptRunning()) break;
        if (g.page == Page::Main && g.loadOpen) {
            PauseLoad_Close();
            g.loadOpen = false;
        }
        setBoard(0, 0);   // (each size's clip starts at the original's board)
        g.pageTurn = PageTurn::Contract;
        [[fallthrough]];
    case PageTurn::Contract:
#if BENTLEY_AGL
        if (g.page != Page::Main && world::Hud3D_MenuResizing(kHud)) break;
        world::Hud3D_ResizeMenu(kHud, state);
#endif
        g.pageTurn = PageTurn::Resize;
        ape::TraceCall("PauseMenu", "page resize %s @%d", state, ape::Frame());
        break;
    case PageTurn::Resize:
#if BENTLEY_AGL
        if (world::Hud3D_MenuResizing(kHud)) break;
#endif
        if (g.page == Page::Options) {
            Hud_SetMenuState(kHud, state, "Default_Init");
            g.nav.wrap = false;
            Options_Update(kHud, g.nav, g.navFrame, 0, 0, 0);
        } else if (g.page == Page::Load) {
            Hud_SetMenuState(kHud, state, "Default_Init");
            g.loadOpen = PauseLoad_Open();
        } else {
            showMain("Default_Init");
            mainPrompts(true);
        }
        g.pageTurn = PageTurn::FadeIn;
        ape::TraceCall("PauseMenu", "page fade in %s @%d", state, ape::Frame());
        break;
    case PageTurn::FadeIn:
        if (!pageScriptRunning()) {
            g.pageTurn = PageTurn::None;
            ape::TraceCall("PauseMenu", "page ready %s @%d", state, ape::Frame());
        }
        break;
    case PageTurn::None:
        break;
    }
}
} // namespace

PauseChallenges PauseMenu_Challenges(const arcade::Arcade& a, int game, const std::string& tag) {
    PauseChallenges c;
    c.tag = tag;
    if (game < 0 || size_t(game) >= a.games.size()) return c;
    for (const arcade::Challenge& ch : a.games[size_t(game)].challenges) {
        long n = -1;
        if (ch.type == "Score") n = ch.score;
        else if (ch.type == "Time") n = long(ch.time);
        else if (ch.count > 0) n = ch.count;
        c.texts.push_back(str(ch.msg, n));
    }
    if (size_t(game) < a.records.size()) c.bits = a.records[size_t(game)].bits;
    return c;
}

void PauseMenu_Open(const PauseChallenges& challenges, PauseScope scope) {
    if (g.open) return;
    g = State{};
    g.open = true;
    g.scope = scope;
    g.challenges = challenges;
    if (g.challenges.texts.size() > 5) g.challenges.texts.resize(5);
    setPauseBlur(true);
    hideGameHuds(g.hidden);
    g.host = hackpack::guest::ActivePauseMenu();
    if (g.host) {
        g.host->open();
        return;
    }
    snd::SoundMgr_Play(".PauseMenu_Enter");   // (the original's open: RPCS3 sfx1 trace)
    showMain();
    Hud_Show(kHud, {}, -1, "Default_Init");
    mainPrompts(true);
    ape::TraceCall("PauseMenu", "open @%d", ape::Frame());
}

void PauseMenu_Close(bool restoreHuds) {
    if (!g.open) return;
    // (FUN_00332df0 event 0x19, the pause menu closing: GameApp's slot +0x128bd0, .PauseMenu_Exit; already played when
    // Restart / Exit closed it for their question)
    if (g.host) g.host->close();
    else if (!g.exitPlayed) snd::SoundMgr_Play(".PauseMenu_Exit");
    if (g.page == Page::Challenges) hideChallenges();
    if (g.page == Page::Trophies) showTrophies(false);
    if (g.page == Page::Confirm) Hud_Hide("Prompt");
    if (g.loadOpen) PauseLoad_Close();
    g.open = false;
    Hud_Hide(kHud);
    mainPrompts(false);
    setPauseBlur(false);
    if (restoreHuds)
        for (const std::string& n : g.hidden) Hud_Show(n);
    g.hidden.clear();
    ape::TraceCall("PauseMenu", "close @%d", ape::Frame());
}

bool PauseMenu_IsOpen() { return g.open; }

PauseAction PauseMenu_Update(float dt, uint32_t pressed, uint32_t held) {
    if (!g.open) return PauseAction::None;
    // (a prompt the game shows while paused, e.g. System Cracker's "Move" (RightButtonPrimary) a frame after the
    // open: under the pause menu too, back after it)
    hideGameHuds(g.hidden);
    if (g.host) {
        switch (g.host->update(dt, held, pressed)) {
        case hackpack::guest::PauseResult::Stay: return PauseAction::None;
        case hackpack::guest::PauseResult::Resume: return PauseAction::Resume;
        case hackpack::guest::PauseResult::Restart: return PauseAction::Restart;
        case hackpack::guest::PauseResult::MainMenu: return PauseAction::Exit;
        }
    }
    if (g.pageTurn != PageTurn::None) {
        updatePageTurn();
        return PauseAction::None;
    }
    switch (g.page) {
    case Page::ClosingMenu:
        if (hudOutroPlaying(kHud)) return PauseAction::None;
        if (g.confirm == PauseAction::Resume) return g.confirm;
        setPauseBlur(true);
        showConfirm(g.confirm);
        return PauseAction::None;
    case Page::ClosingPrompt:
        if (hudOutroPlaying("Prompt")) return PauseAction::None;
        return g.confirm;
    case Page::Options:
        if (Options_Update(kHud, g.nav, g.navFrame, dt, pressed, held)) {
            turnPage(Page::Main);
        }
        return PauseAction::None;
    case Page::Load:
        switch (g.loadOpen ? PauseLoad_Update(dt, pressed, held) : PauseLoadAction::Back) {
        case PauseLoadAction::Stay: return PauseAction::None;
        case PauseLoadAction::Loaded:
            PauseLoad_Close();
            g.loadOpen = false;
            return PauseAction::Load;
        case PauseLoadAction::Back:
            turnPage(Page::Main);
            return PauseAction::None;
        }
        return PauseAction::None;
    case Page::Challenges:
        // (the challenges' page: ○ back to the pause menu on its row, START resumes)
        if (pressed & ape::Pad_Start) return PauseAction::Resume;
        if (pressed & (ape::Pad_Circle | ape::Pad_Cross)) {
            // (FUN_00359ed0: the ChallengePause HUD's lifetime OnButtonCircle / OnButtonX, .PauseMenu_Back / .Confirm)
            Hud_LifetimeEvent("ChallengePause", (pressed & ape::Pad_Cross) ? "OnButtonX" : "OnButtonCircle");
            hideChallenges();
            g.page = Page::Main;
        }
        return PauseAction::None;
    case Page::Trophies:
        if (!ape::trophies::List_Update(dt, pressed, held, &ape::Mouse())) {
            snd::SoundMgr_Play(".PauseMenu_Back");
            showTrophies(false);
        }
        return PauseAction::None;
    case Page::Confirm:
        if (pressed & (ape::Pad_Cross | ape::Pad_Circle)) promptSound((pressed & ape::Pad_Cross) != 0);
        if (g.exitGame) {
            if (pressed & ape::Pad_Cross) {
                qol::ExitGame();
                return PauseAction::None;
            }
            return (pressed & ape::Pad_Circle) ? PauseAction::Resume : PauseAction::None;
        }
        if (pressed & (ape::Pad_Cross | ape::Pad_Circle)) {
            if (!(pressed & ape::Pad_Cross)) g.confirm = PauseAction::Resume;
            Hud_Hide("Prompt");
            setPauseBlur(false);
            g.page = Page::ClosingPrompt;
        }
        return PauseAction::None;
    case Page::Main:
        break;
    }
#if BENTLEY_AGL
    if (world::Hud3D_Phase(kHud) == 1) return PauseAction::None;
#endif
    // The host and the Hackpack hub bind Enter to both Start and Cross.
    const bool accept = (pressed & ape::Pad_Cross) && (g.scope == PauseScope::Hub || mission::Current());
    const bool resume = (pressed & ape::Pad_Start) && !accept;
    const int r = resume ? 2 : g.nav.Update(dt, held, pressed);
    if (r == 2) {
        closeMenu(PauseAction::Resume);
        return PauseAction::None;
    }
    if (r != 1 || g.nav.items.empty()) return PauseAction::None;
    g.mainFocus = g.nav.focus;
    const std::string item = g.nav.items[size_t(g.nav.focus)]->name;
    // (FUN_003438a0, the pause menu's rows: .PauseMenu_Select on every accept; a page (Options, Challenges, More Sly)
    // turns with .TurnPage; Restart / Exit close the menu for their question: .PauseMenu_Exit)
    snd::SoundMgr_Play(".PauseMenu_Select");
    if (item == "LoadGame") {
        snd::SoundMgr_Play(".TurnPage");
        turnPage(Page::Load);
        return PauseAction::None;
    }
    if (item == "Trophies") {
        showTrophies(true);
        return PauseAction::None;
    }
    if (item == "ExitGame") {   // (QoL: the same Prompt as Exit's, the game's quit question)
        snd::SoundMgr_Play(".PauseMenu_Exit");
        g.exitPlayed = true;
        Hud_Hide(kHud);
        mainPrompts(false);
        qol::ShowExitPrompt();
        g.exitGame = true;
        g.page = Page::Confirm;
        return PauseAction::None;
    }
    if (item == "Reset" || item == "Quit") {
        closeMenu(item == "Reset" ? PauseAction::Restart : PauseAction::Exit);
        return PauseAction::None;
    }
    snd::SoundMgr_Play(".TurnPage");
    if (item == "Options") {
        Options_Open(1);
        turnPage(Page::Options);
    } else if (item == "Progress") {
        showChallenges();
    }
    return PauseAction::None;
}

} // namespace game
