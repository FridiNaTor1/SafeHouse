// The pause menu in a level. See pausemenu.h.
#include "pausemenu.h"
#include "awards.h"
#include "game.h"
#include "menus.h"
#include "options.h"
#include "progress.h"
#include "save.h"
#include "savetext.h"
#include "tuning.h"

#include "agl/agl.h"
#include "gui/gui_widget.h"
#include "gui/string_table.h"
#include "name_hash.h"
#include "pad_state.h"
#include "world/hud.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <string>

#if SLY4_HACKPACK_GUEST
#include "hackpack-engine/game/qol.h"
#endif

namespace cane::sly4 {
namespace {

constexpr auto kHud = "PauseMenu";
constexpr auto kMenu = "InGame.3DElements.Pause.Menu";
// (Strings_English.str; the keys' names are not recovered)
constexpr uint32_t kAskQuit = 0x309e1325;      // "Are you sure you want to exit?  If you exit now you will lose any unsaved progress."
constexpr uint32_t kAskRestart = 0x766cdddb;   // "Are you sure you want to restart checkpoint?"
constexpr uint32_t kAskSkip = 0x4669abf0;      // "Are you sure you want to skip?"
constexpr uint32_t kAskHideout = 0x63a53b39;   // "Entering the Hideout will cancel the job.\nAre you sure you want to enter?"
constexpr auto kDesktopRow = "Desktop";        // (the port's row)
constexpr auto kTrophiesRow = "Trophies";      // (the port's row: game/awards.h, after Extras)
constexpr auto kDesktopText = "Quit to Desktop";
constexpr auto kGameSaved = "Game saved.";

enum class Screen { Main, Options, Unlockables, Extras, Ask, Message, Trophies };

// the masks' Unlockables page (the "Extras" frame, GameApp state 0xd / the front end's 0x17): the EBOOT's
// table at 0x00ae6b38, 8 x {masks needed, name, description} (FUN_0046db48 fills the rows, FUN_00479420 the
// description on focus, FUN_00473248 toggles, FUN_000ae2a8 resets them all off)
struct ExtraDef {
    int masks;
    const char* name;
    const char* desc;
};
constexpr ExtraDef kExtras[8] = {
    {5, "$EXTRA_PARAGLIDER_MONKEY", "$EXTRA_PARAGLIDER_MONKEY_DESC"},
    {10, "$EXTRA_PARAGLIDER_CAMO", "$EXTRA_PARAGLIDER_CAMO_DESC"},
    {15, "$EXTRA_UL_SLY", "$EXTRA_UL_SLY_DESC"},
    {20, "$EXTRA_UL_BENTLEY", "$EXTRA_UL_BENTLEY_DESC"},
    {30, "$EXTRA_UL_MURRAY", "$EXTRA_UL_MURRAY_DESC"},
    {40, "$EXTRA_UL_CARMELITA", "$EXTRA_UL_CARMELITA_DESC"},
    {50, "$EXTRA_RATCHET_WRENCH", "$EXTRA_RATCHET_WRENCH_DESC"},
    {60, "$EXTRA_COLE_AMP", "$EXTRA_COLE_AMP_DESC"},
};
constexpr auto kExtrasFrame = "Common.3DElements.Extras";
constexpr auto kExtrasValue = "ExtrasOn";   // (the profile's byte per extra at +0x1010.., bit 2: one bit each here)

// FUN_002ddc5c / FUN_002e57a8: the masks collected and the masks there are
void maskCounts(int* have, int* total) {
    *have = *total = 0;
    if (!progress::Ready()) return;
    // (FUN_002e57a8: the total counts the masks of the GameFlow episodes only -- 60, not the minigames' 6; FUN_0046db48
    // shows "%d/%d" with the count kept at most the total)
    for (const progress::EpisodeInfo& e : progress::Data().episodes) {
        if (e.gameFlow) *total += int(e.masks.size());
        if (!progress::Loaded()) continue;
        const auto& eps = progress::Current().episodes;
        if (auto it = eps.find(e.id); it != eps.end())
            for (const std::string& m : e.masks) *have += it->second.masks.count(m) ? 1 : 0;
    }
    *have = std::min(*have, *total);
}
// (FUN_0046db48: extras 1, 2 and 5 are also open with the flag DAT_010bb849 -- a store bonus, not set here)
bool extraOpen(int i, int have) { return have >= kExtras[i].masks; }
uint32_t extrasOn() {
    if (!progress::Loaded()) return 0;
    const auto& v = progress::Current().values;
    auto it = v.find(kExtrasValue);
    return it == v.end() ? 0 : uint32_t(it->second);
}
void setExtrasOn(uint32_t bits) {
    if (!progress::Loaded()) return;
    progress::Current().values[kExtrasValue] = int64_t(bits);
    progress::Changed();
}

}  // namespace

struct PauseMenu::Impl {
    GameApp& app;
    // GameApp uses the same screen effect for pause and map (FUN_00470770 states 2, 4 and 0x19, 0x17).
    float fx = 0;
    OptionsMenu options;
    gui::MenuNav nav;
    Screen screen = Screen::Main;
    Screen messageBack = Screen::Main;
    bool open = false;
    int focus = 0;
    float screenTime = 0;
    Context context;
    Action asked = Action::None;   // the action the question is about

    explicit Impl(GameApp& a) : app(a), options(a, kHud, false) {}

    std::string text(uint32_t key, const char* fallback) const {
        const char* t = app.Strings().Find(key);
        return t && *t ? t : fallback;
    }
    void showMain() {
        screen = Screen::Main;
        screenTime = 0;
        ape::Hud_Hide("Prompt");
        ape::Hud_SetMenuState(kHud, "Main");
        ape::Hud_Show(kHud);
        ape::Hud_Show("LeftButton", kBackPrompt);
        ape::Hud_Show("RightButton", kSelectPrompt);
        gui::Widget* menu = gui::Gui_Find(kMenu);
        if (!menu) {
            app.Trace("pause: no %s", kMenu);
            return;
        }
        if (!menu->Child(kDesktopRow)) {
            if (gui::Widget* quit = menu->Child("Quit")) {
                gui::Widget* w = gui::Gui_CloneChild(*quit, menu, kDesktopRow);
                w->SetString(kDesktopText);
            }
        }
#if SLY4_HACKPACK_GUEST
        // (the shared texts: "Exit Game" in the game's language, or "Quit to Launcher" from the collection
        // launcher, as the Hackpack's and Sly 2's)
        if (gui::Widget* w = menu->Child(kDesktopRow)) w->SetString(game::qol::ExitLabel());
#endif
        if (!context.hacking && !menu->Child(kTrophiesRow)) {
            if (gui::Widget* extras = menu->Child("Unlockables")) {
                gui::Widget* w = gui::Gui_CloneChild(*extras, menu, kTrophiesRow);
                w->SetString(awards::ListLabel());
                // (under Extras: the rows stack in their order)
                auto& c = menu->children;
                auto at = std::find_if(c.begin(), c.end(), [&](const auto& x) { return x.get() == extras; });
                auto self = std::find_if(c.begin(), c.end(), [&](const auto& x) { return x.get() == w; });
                if (at != c.end() && self != c.end()) std::rotate(at + 1, self, self + 1);
            }
        }
        auto show = [&](const char* row, bool on) {
            if (gui::Widget* w = menu->Child(row)) w->SetVisible(on), w->takeFocus = on;
        };
        show("Options", true);
        show("Unlockables", true);
        show(kTrophiesRow, !context.hacking);
        show("SaveGame", true);
        show("LoadGame", true);
        show("Cloud", false);   // (the user's decision: ShadowNet's own cross-save replaces it later)
        show("Reset", context.job && !context.cinematic);
        show("SkipCinematic", context.skipCinematic);
        show("Safehouse", context.hideout);
        show("Quit", true);
        show(kDesktopRow, true);
        nav = {};
        nav.wrap = true;
        nav.Build(menu);
        if (focus >= int(nav.items.size())) focus = 0;
        nav.SetFocus(focus, true);
        std::string rows;
        for (gui::Widget* w : nav.items) rows += (rows.empty() ? "" : ",") + w->name;
        app.Trace("pause: rows %s", rows.c_str());
    }
    void showUnlockables(int focus = 0) {
        screen = Screen::Unlockables;
        screenTime = 0;
        ape::Hud_Hide("Prompt");
        ape::Hud_SetMenuState(kHud, "Unlockables");
        ape::Hud_Show(kHud);
        ape::Hud_Show("LeftButton", kBackPrompt);
        ape::Hud_Show("RightButton", kSelectPrompt);
        nav = {};
        nav.wrap = true;
        nav.focus = focus;
        nav.Build(gui::Gui_Find("Common.3DElements.Unlockables.Menu.Menu"));
    }
    void showExtras(int focus = 0) {
        screen = Screen::Extras;
        screenTime = 0;
        ape::Hud_Hide("Prompt");
        ape::Hud_SetMenuState(kHud, "Extras");
        ape::Hud_Show(kHud);
        ape::Hud_Show("LeftButton", kBackPrompt);
        ape::Hud_Show("RightButton", kSelectPrompt);
        nav = {};
        nav.wrap = true;
        nav.focus = focus;
        nav.Build(gui::Gui_Find(std::string(kExtrasFrame) + ".Data"));
        refreshExtras();
        app.Trace("pause: extras");
    }
    // FUN_0046db48 (the rows) and FUN_00479420 (the focused row's description)
    void refreshExtras() {
        int have = 0, total = 0;
        maskCounts(&have, &total);
        const uint32_t on = extrasOn();
        const std::string f = kExtrasFrame;
        const gui::Widget* focused = nav.items.empty() ? nullptr : nav.items[size_t(nav.focus)];
        std::string desc;
        for (int i = 0; i < 8; ++i) {
            char row[16];
            std::snprintf(row, sizeof row, "Extra%02d", i + 1);
            const bool open = extraOpen(i, have);
            if (gui::Widget* w = gui::Gui_Find(f + ".Menu." + row)) {
                w->SetString(open ? ((on >> i) & 1 ? "$STR_ON" : "$STR_OFF") : "$STR_UNKNOWN");
                for (auto marker : {"SelectL", "SelectR"})
                    if (gui::Widget* m = w->Child(marker)) m->SetVisible(focused && focused->name == row);
            }
            if (gui::Widget* w = gui::Gui_Find(f + ".Cost." + row)) w->SetString(std::to_string(kExtras[i].masks));
            if (gui::Widget* w = gui::Gui_Find(f + ".Data." + row)) w->SetString(open ? kExtras[i].name : "$STR_UNKNOWN");
            if (focused && focused->name == row) desc = open ? kExtras[i].desc : "$STR_UNKNOWN";
        }
        if (gui::Widget* w = gui::Gui_Find(f + ".Cost.MaskCount"))
            w->SetString(std::to_string(std::min(have, total)) + "/" + std::to_string(total));
        if (gui::Widget* w = gui::Gui_Find(f + ".Desc.Msg")) w->SetString(desc);
    }
    // FUN_00473248: an open extra switches on / off (the paragliders 1 / 2 and the weapons 7 / 8 exclude each other); a
    // locked one only sounds
    void toggleExtra(int i) {
        int have = 0, total = 0;
        maskCounts(&have, &total);
        if (!extraOpen(i, have)) {
            app.PlaySound("PauseMenu_Negative");
            return;
        }
        uint32_t on = extrasOn() ^ (1u << i);
        if (i == 0) on &= ~2u;
        else if (i == 1) on &= ~1u;
        else if (i == 6) on &= ~0x80u;
        else if (i == 7) on &= ~0x40u;
        setExtrasOn(on);
        app.PlaySound("PauseMenu_Toggle");
        app.Trace("pause: extra %d %s", i + 1, (on >> i) & 1 ? "on" : "off");
        refreshExtras();
    }
    void ask(Action a, const std::string& question) {
        asked = a;
        screen = Screen::Ask;
        screenTime = 0;
        ape::Hud_Hide(kHud);
        ape::Hud_Hide("LeftButton");
        ape::Hud_Hide("RightButton");
        ShowPrompt(app, question, true);
        app.Trace("pause: asking %s", question.c_str());
    }
    void message(const std::string& m, Screen back = Screen::Main) {
        messageBack = back;
        screen = Screen::Message;
        screenTime = 0;
        ape::Hud_Hide(kHud);
        ape::Hud_Hide("LeftButton");
        ape::Hud_Hide("RightButton");
        ShowPrompt(app, m, false);
    }
    Action select(const std::string& row) {
        if (row == "Options") {
            app.PlaySound("PauseMenu_Select");
            screen = Screen::Options;
            options.Open(0);
            return Action::None;
        }
        if (row == "Unlockables") {
            app.PlaySound("PauseMenu_Select");
            showUnlockables();
            return Action::None;
        }
        if (row == kTrophiesRow) {
            app.PlaySound("PauseMenu_Select");
            screen = Screen::Trophies;
            screenTime = 0;
            ape::Hud_Hide(kHud);
            ape::Hud_Hide("LeftButton");
            ape::Hud_Hide("RightButton");
            awards::OpenList();
            return Action::None;
        }
        if (row == "SaveGame") {
            // (the original opens the PS3's save list, FUN_000aed78 SaveGameToList; the port writes the game's own slot)
            app.PlaySound("PauseMenu_Select");
            if (!context.canSave) {
                message(text::kSaveFailed);
                return Action::None;
            }
            const bool ok = app.SaveFromPause();
            app.Trace("pause: save slot %d %s", save::CurrentSlot(), ok ? "ok" : "FAILED");
            message(ok ? kGameSaved : text::kSaveFailed);
            return Action::None;
        }
        if (row == "LoadGame") {
            app.PlaySound("PauseMenu_Select");
            ask(Action::LoadGame, text(kAskQuit, "Are you sure you want to exit?"));
            return Action::None;
        }
        app.PlaySound("PauseMenu_Select");
        if (row == "Reset") ask(Action::Restart, text(kAskRestart, "Are you sure you want to restart checkpoint?"));
        else if (row == "SkipCinematic") ask(Action::SkipCinematic, text(kAskSkip, "Are you sure you want to skip?"));
        else if (row == "Safehouse" && context.job) ask(Action::Hideout, text(kAskHideout, "Entering the Hideout will cancel the job."));
        else if (row == "Safehouse") return Action::Hideout;
        else if (row == "Quit") ask(Action::MainMenu, text(kAskQuit, "Are you sure you want to exit?"));
        else if (row == kDesktopRow) ask(Action::Desktop, text(kAskQuit, "Are you sure you want to exit?"));
        return Action::None;
    }
};

PauseMenu::PauseMenu(GameApp& app) : m(std::make_unique<Impl>(app)) {}
PauseMenu::~PauseMenu() = default;

bool PauseMenu::IsOpen() const { return m->open; }

void PauseMenu::Open(const Context& context) {
    m->open = true;
    m->context = context;
    m->focus = 0;
    m->app.PlaySound("PauseMenu_Enter");
    m->app.Trace("pause: open (job %d cinematic %d hideout %d)", context.job, context.cinematic, context.hideout);
    m->showMain();
}

void PauseMenu::OpenExtras(const Context& context) {
    // (FUN_00472228(app, 0xd): straight onto the masks' Unlockables page; its Back goes to the Extras list, state 0xc)
    Open(context);
    m->showExtras();
}

void PauseMenu::Close() {
    if (!m->open) return;
    m->open = false;
    ape::Hud_Hide(kHud);
    ape::Hud_Hide("LeftButton");
    ape::Hud_Hide("RightButton");
    ape::Hud_Hide("Prompt");
    m->app.Options().Save();
    m->app.Trace("pause: closed");
}

void PauseMenu::ResetScreen() {
    m->fx = 0;
    agl::SetScreenFx({});
}

void PauseMenu::UpdateScreen(float dt, bool mapOpen) {
    Impl& p = *m;
    const bool active = p.open || mapOpen;
    if (!active && p.fx == 0) return;
    const Tuning& tuning = p.app.GameTuning();
    const float duration = std::max(0.01f, tuning.Float("Game.PauseScreen.BlurOutroDuration", 0.5f));
    p.fx = std::clamp(p.fx + (active ? dt : -dt) / duration, 0.0f, 1.0f);
    agl::ScreenFx fx;
    if (p.fx > 0) {
        fx.blur = std::clamp(p.fx * tuning.Float("Game.PauseScreen.BlurIntensity", 0.9f), 0.0f, 1.0f);
        fx.blurPasses = std::clamp(int(tuning.Float("Game.PauseScreen.BlurDepth", 1)), 1, 5);
        const std::string colour = tuning.String("Game.PauseScreen.DesatColor");
        unsigned int rgb = 0x7eadfc;
        if (colour.size() == 9 && colour.front() == '#') {
            const char* end = colour.data() + 7;
            unsigned int value = 0;
            const auto result = std::from_chars(colour.data() + 1, end, value, 16);
            if (result.ec == std::errc{} && result.ptr == end) rgb = value;
        }
        fx.desatOn = true;
        fx.desat = p.fx;
        for (int c = 0; c < 3; ++c) {
            const float tint = float((rgb >> (16 - 8 * c)) & 0xff) / 255.0f;
            fx.tint[c] = 1 + (tint - 1) * p.fx;
        }
    }
    agl::SetScreenFx(fx);
}

PauseMenu::Action PauseMenu::Update(float dt, uint32_t held, uint32_t pressed) {
    if (!m->open) return Action::None;
    Impl& p = *m;
    p.screenTime += dt;
    Action result = Action::None;
    switch (p.screen) {
    case Screen::Main: {
        if ((pressed & ape::Pad_Start) && (!p.context.hacking || !(pressed & ape::Pad_Cross)) && p.screenTime > 0.1f) {
            p.app.PlaySound("PauseMenu_Back");
            result = Action::Resume;
            break;
        }
        const int before = p.nav.focus;
        const int r = p.nav.Update(dt, held, pressed);
        if (p.nav.focus != before && size_t(p.nav.focus) < p.nav.items.size()) {
            p.app.PlaySound("PauseMenu_Scroll");
            p.app.Trace("pause: focus %s", p.nav.items[size_t(p.nav.focus)]->name.c_str());
        }
        if (r == 2) {
            p.app.PlaySound("PauseMenu_Back");
            result = Action::Resume;
        } else if (r == 1 && !p.nav.items.empty()) {
            p.focus = p.nav.focus;
            const std::string row = p.nav.items[size_t(p.nav.focus)]->name;
            p.app.Trace("pause: accept %s", row.c_str());
            result = p.select(row);
        }
        break;
    }
    case Screen::Options:
        switch (p.options.Update(dt, held, pressed)) {
        case OptionsMenu::Result::Back:
            p.showMain();
            break;
        case OptionsMenu::Result::NotPorted:
            p.message(p.options.NotPortedText() + ": not yet ported");
            p.screen = Screen::Message;
            p.asked = Action::None;
            break;
        case OptionsMenu::Result::Stay:
            break;
        }
        break;
    case Screen::Unlockables: {
        const int before = p.nav.focus;
        const int r = p.nav.Update(dt, held, pressed);
        if (p.nav.focus != before) p.app.PlaySound("PauseMenu_Scroll");
        if (r == 2) {
            p.app.PlaySound("PauseMenu_Back");
            if (p.context.hacking) p.focus = 0;
            p.showMain();
        } else if (r == 1 && !p.nav.items.empty()) {
            const gui::Widget& row = *p.nav.items[size_t(p.nav.focus)];
            if (row.name == "Extras") {   // (FUN_00476c90: the Extras row -> state 0xd)
                p.app.PlaySound("PauseMenu_Select");
                p.showExtras();
                break;
            }
            p.app.PlaySound("PauseMenu_Negative");
            // TODO: the Extras landing page is authored. The unlockable and theatre pages still need their data.
            p.message(row.string + ": not yet ported", Screen::Unlockables);
        }
        break;
    }
    case Screen::Extras: {
        const int before = p.nav.focus;
        const int r = p.nav.Update(dt, held, pressed);
        if (p.nav.focus != before) {
            p.app.PlaySound("PauseMenu_Scroll");
            p.refreshExtras();
        }
        if (r == 2) {   // (back: state 0xc, the Extras list)
            p.app.PlaySound("PauseMenu_Back");
            p.showUnlockables();
            break;
        }
        if (p.nav.items.empty()) break;
        const std::string& row = p.nav.items[size_t(p.nav.focus)]->name;
        if (row == "ResetDefaults") {
            if (r == 1) {   // (FUN_000ae2a8: every extra off)
                p.app.PlaySound("PauseMenu_Select");
                setExtrasOn(0);
                p.refreshExtras();
            }
            break;
        }
        int n = 0;
        if (r == 1 || (pressed & (ape::Pad_Left | ape::Pad_Right)))
            if (std::sscanf(row.c_str(), "Extra%d", &n) == 1 && n >= 1 && n <= 8) p.toggleExtra(n - 1);
        break;
    }
    case Screen::Ask:
        if (p.screenTime < 0.25f) break;
        if (pressed & ape::Pad_Cross) {
            p.app.PlaySound("PauseMenu_Select");
            result = p.asked;
        } else if (pressed & ape::Pad_Circle) {
            p.app.PlaySound("PauseMenu_Back");
            if (p.context.hacking) result = Action::Resume;
            else p.showMain();
        }
        break;
    case Screen::Trophies:
        if (!awards::UpdateList(dt, held, pressed, p.app.Window())) {
            p.app.PlaySound("PauseMenu_Back");
            p.showMain();
        }
        break;
    case Screen::Message:
        if (p.screenTime > 0.25f && (pressed & (ape::Pad_Cross | ape::Pad_Circle))) {
            p.app.PlaySound("PauseMenu_Back");
            if (p.messageBack == Screen::Unlockables) p.showUnlockables(p.nav.focus);
            else p.showMain();
        }
        break;
    }
    if (result != Action::None) {
        p.app.Trace("pause: action %d", int(result));
        Close();
    }
    return result;
}

}  // namespace cane::sly4
