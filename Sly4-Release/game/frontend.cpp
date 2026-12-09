// The Sly 4 front end on the shared ape-common runtime. See frontend.h and notes/PLAN.md.
//
// Data, all from the installed copy: the FrontEnd level (level.cpp: UI/Frontend's combined scene, its Entities, Directors
// and AnimClips; the "StartLevel" director spawns the time machine, Sly and Murray and plays the looping camera);
// Menus/Main/Entities.xmb defines the HUDs (MainMenu: STATIC_MainMenu, the title logo with "Press START button" and the
// copyright; MainPauseMenu: STATIC_PauseMenu with the menu states). The GUI scenes (Common, FrontEnd) are GameApp's.
//
// The flow follows the original's GameApp (RPCS3: the state byte in tools/rpcs3-*.json): the title (state 7: START
// opens the menu) -> the main menu (state 8: HUDMenu MainPauseMenu, state "Main"; Circle back to the title) -> Options
// (13, its pages 16-18) / New Game (10, 28, then the first level) / Load Game (the PS3's save list; the port's own page,
// below). Entries the port leaves out (the user's decision): Cross Save (the "Cloud" row) here, and 3D Mode / 3D
// Strength / AR Server on the Options page; they are hidden the way the original hides unavailable rows and the rows
// below move up.
//
// Saves (game/save.h, game/progress.h, notes/SAVE.md): New Game makes a new save in the first free slot (all 30 used:
// over the oldest, after a question); Load Game lists the saves, the most recent first (4 a page, L1 / R1), with the
// PS3 list's title and details; Cross loads, Square deletes (after a question), Triangle uploads to ShadowNet and
// Select downloads the cloud save (game/cloud.h, the Hackpack's rules).
#include "frontend.h"
#include "game.h"
#include "input.h"
#include "level.h"
#include "menus.h"
#include "cloud.h"
#include "options.h"
#include "progress.h"
#include "save.h"
#include "savetext.h"

#include "audio/soundmgr.h"
#include "gui/gui_widget.h"
#include "gui/string_table.h"
#include "pad_state.h"
#include "world/hud.h"
#include "world/world.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <string>
#include <string_view>

#if SLY4_HACKPACK_GUEST
#include "hackpack-engine/game/qol.h"
#endif


namespace cane::sly4 {
namespace {

namespace audio = ape::audio;

enum class Screen { Boot, Title, MainMenu, Options, LoadGame, SaveCheck, Story, Leaving, NotPorted, ExitAsk };
constexpr int kSavesPerPage = 4;
constexpr auto kSavePage = "Common.3DElements.Options_Game";   // (the wide frame: the list left, the details right)
constexpr auto kPromptText = "Common.3DElements.Prompt.Desc.Text.Msg";
constexpr auto kPromptButtons = "Common.3DElements.Prompt.Button.Text.Msg";

std::string fillIn(const char* format, const std::string& value) {
    std::string t = format;
    if (const size_t at = t.find("%s"); at != std::string::npos) t.replace(at, 2, value);
    return t;
}
std::string dateText(int64_t unix) {
    if (unix <= 0) return {};
    const std::time_t t = std::time_t(unix);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char text[32];
    return std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", &tm) ? text : "";
}
std::string playTimeText(double seconds) {
    const int64_t s = int64_t(seconds);
    char text[32];
    std::snprintf(text, sizeof text, "%lld:%02lld:%02lld", (long long)(s / 3600), (long long)(s / 60 % 60), (long long)(s % 60));
    return text;
}

// (Strings_English.str keys without a recovered name)
constexpr auto kStrNoSaves = "$h_c4991e88";        // "NO SAVES"
constexpr uint32_t kStrFullStory = 0x33759a36;     // "Want the full story?"
// RPCS3 (build/m3-options/paris-reference/events.log): state 10 lasts ~32 flips while the system's save dialog
// answers, state 28 waits for the answer, then state 0 (~160 flips: the screen goes out) and the load (1, then 2)
constexpr float kSaveCheckSeconds = 0.53f, kLeaveSeconds = 2.6f;

}  // namespace

struct Frontend::Impl {
    GameApp& app;
    LevelSession level;
    gui::MenuNav nav;
    Screen screen = Screen::Boot;
    Screen promptReturn = Screen::MainMenu;
    int mainFocus = 0;
    OptionsMenu options;
    float screenTime = 0;
    uint32_t menuPrevious = 0;
    std::string notPortedItem, notPortedText;
    // the Load Game page (the Options_Game frame: its rows hidden while the list shows)
    struct SaveList {
        std::vector<save::SlotInfo> slots;
        struct Hidden {
            gui::Widget* w;
            bool visible, focus;
        };
        std::vector<Hidden> hidden;
        gui::Widget* rows = nullptr;   // (the page's Data frame: Save0..3 and Footer)
        gui::Widget* details = nullptr;
        gui::Widget* footer = nullptr;
        gui::Widget* hint = nullptr;
        std::string header, hintText;
        int page = 0;
        // a question or a message over the page (the Prompt HUD)
        enum class Ask { None, Delete, Message, CloudWait, CloudUpload, CloudDownload } ask = Ask::None;
        int askSlot = -1;
        int cloudRevision = 0;   // the cloud save's revision the player saw (0: none)
        bool open = false;
    } saves;
    int overwriteSlot = -1;   // New Game with all 30 slots used: the oldest, after a question
    // where Leaving goes: New Game's first level, or the loaded save's level, job and goal
    std::string targetLevel, targetJob, targetGoal;

    explicit Impl(GameApp& a)
        : app(a), level(LevelSession::Host{
                      .playSound = [&a](const char* name, float volume, uint32_t group, int priority) {
                          return a.PlaySound(name, volume, group, priority);
                      },
                      .frame = [&a] { return a.Frame(); },
                      .trace = [&a](const std::string& line) { a.Trace("%s", line.c_str()); },
                      .tuneFloat = [&a](const char* key) { return a.TuneFloat(key); },
                      .tuneVec3 = [&a](const char* key) { return a.TuneVec3(key); },
                      .tuneHas = [&a](const char* key) { return a.TuneHas(key); },
                  }), options(a, "MainPauseMenu", true) {}

    void enter(Screen s);
    void update(float dt, uint32_t held, uint32_t pressed);
    // the Load Game page
    bool openSaveList();
    void closeSaveList();
    void saveListPage(int page, int focus);
    void saveListDetails();
    void savePrompt(const std::string& message, bool yesNo);
    void saveListBack();
    void updateSaveList(float dt, uint32_t held, uint32_t pressed);
    bool loadSlot(int slot);
};

void Frontend::Impl::enter(Screen s) {
    const Screen from = screen;
    screen = s;
    screenTime = 0;
    if (from == Screen::LoadGame && s != Screen::LoadGame) closeSaveList();
    if ((from == Screen::MainMenu || from == Screen::LoadGame) && s != Screen::MainMenu && s != Screen::Options &&
        s != Screen::LoadGame) {
        ape::Hud_Hide("MainPauseMenu");
        ape::Hud_Hide("LeftButton");
        ape::Hud_Hide("RightButton");
    }
    if (from == Screen::NotPorted) ape::Hud_Hide("Prompt");
    switch (s) {
    case Screen::Boot:
        break;
    case Screen::Title:
        app.SetPhase(Phase::Title);
        // (the USA build's copyright line, as the Hackpack's GameApp sets it entering the title)
        if (gui::Widget* c = gui::Gui_Find("FrontEnd.3DElements.MainMenu.Copyright.Msg"))
            if (app.Strings().Find(ape::HashName("STR_MAINMENU_COPYRIGHT_US"))) c->SetString("$STR_MAINMENU_COPYRIGHT_US");
        ape::Hud_Show("MainMenu");
        app.Trace("screen title");
        break;
    case Screen::MainMenu: {
        app.SetPhase(Phase::MainMenu);
        if (from == Screen::Title) app.PlaySound("PauseMenu_Enter");
        ape::Hud_Hide("MainMenu");
        ape::Hud_SetMenuState("MainPauseMenu", "Main");
        ape::Hud_Show("MainPauseMenu");
        // (the retail strings "$BUTTON_CIRCLE Back" and "$BUTTON_X Select"; their key names are not recovered)
        ape::Hud_Show("LeftButton", kBackPrompt);
        ape::Hud_Show("RightButton", kSelectPrompt);
        // (RPCS3, build/s4-ref/run-nav: down on the last usable row wraps to the first, the greyed Extras skipped)
        nav = {};
        nav.wrap = true;
        nav.focus = from == Screen::Title ? 0 : mainFocus;
#if SLY4_HACKPACK_GUEST
        // the PC's Exit Game (Quit to Launcher from the collection launcher) under the last row, as the
        // Hackpack's main menu: a copy of the Options row, asked first with the Prompt
        if (gui::Widget* menu = gui::Gui_Find("FrontEnd.3DElements.MainPauseMenu.Menu.Menu")) {
            float y = 0;
            for (auto& c : menu->children)
                if (c->visible && c->name != "ExitGame") y = std::max(y, c->position[1]);
            game::qol::EnsureExitRow(menu, "Options", y + 60.0f);
        }
#endif
        nav.Build(gui::Gui_Find("FrontEnd.3DElements.MainPauseMenu.Menu"));
        std::string rows;
        for (gui::Widget* w : nav.items) rows += (rows.empty() ? "" : ",") + w->name;
        app.Trace("screen main-menu rows %s", rows.c_str());
        break;
    }
    case Screen::Options:
        options.Open(from == Screen::NotPorted ? options.CategoryFocus() : 0);
        break;
    case Screen::LoadGame:
        // (the PS3 opens the system's save list here; the port's own page on the wide Options frame)
        app.SetPhase(Phase::MainMenu);
        if (from == Screen::NotPorted) ape::Hud_Show("MainPauseMenu");
        if (!openSaveList()) app.Trace("screen load-game: no Options_Game frame");
        app.Trace("screen load-game saves %zu", saves.slots.size());
        break;
    case Screen::SaveCheck:
        app.SetPhase(Phase::NewGame);
        ape::Hud_Hide("MainPauseMenu");
        if (gui::Widget* w = gui::Gui_Find("FrontEnd.Menus.SaveData")) w->SetVisible(true);
        app.Trace("screen save-check");
        break;
    case Screen::Story: {
        app.SetPhase(Phase::Story);
        if (gui::Widget* w = gui::Gui_Find("FrontEnd.Menus.SaveData")) w->SetVisible(false);
        const gui::StringTable& strings = app.Strings();
        const char* yes = strings.Find(kStrYes);
        const char* no = strings.Find(kStrNo);
        if (gui::Widget* button = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg"))
            button->SetString(std::string("$BUTTON_X ") + (yes ? yes : "") + " $BUTTON_CIRCLE " + (no ? no : ""));
        const char* question = strings.Find(kStrFullStory);
        ape::Hud_Show("Prompt", question ? question : "");
        app.Trace("screen story-prompt");
        break;
    }
    case Screen::Leaving:
        app.SetPhase(Phase::Unload);
        ape::Hud_Hide("Prompt");
        app.Trace("screen leaving full-story=%d", app.FullStory() ? 1 : 0);
        break;
    case Screen::ExitAsk:
#if SLY4_HACKPACK_GUEST
        ape::Hud_Hide("MainPauseMenu");
        ape::Hud_Hide("LeftButton");
        ape::Hud_Hide("RightButton");
        ShowPrompt(app, game::qol::Text(game::qol::Txt::QuitConfirm), true);
        app.Trace("screen exit-ask");
#endif
        break;
    case Screen::NotPorted:
        promptReturn = from;
        ape::Hud_Hide("MainPauseMenu");
        ape::Hud_Hide("RightButton");
        ape::Hud_Show("Prompt", (notPortedText.empty() ? notPortedItem : notPortedText) + ": not yet ported");
        app.Trace("screen not-ported %s", notPortedItem.c_str());
        break;
    }
}

void Frontend::Impl::update(float dt, uint32_t held, uint32_t pressed) {
    screenTime += dt;
    switch (screen) {
    case Screen::Boot:
        break;
    case Screen::Title:
        if ((pressed & ape::Pad_Start) && screenTime > 0.25f) {
            app.Trace("press start");
            enter(Screen::MainMenu);
        }
        break;
    case Screen::MainMenu: {
        const int before = nav.focus;
        const int r = nav.Update(dt, held, pressed);
        if (nav.focus != before && size_t(nav.focus) < nav.items.size()) {
            app.PlaySound("PauseMenu_Scroll");
            app.Trace("focus %s", nav.items[size_t(nav.focus)]->name.c_str());
        }
        if (r == 2) {
            app.Trace("back");
            enter(Screen::Title);
        } else if (r == 1 && !nav.items.empty()) {
            const gui::Widget& selected = *nav.items[size_t(nav.focus)];
            mainFocus = nav.focus;
            app.Trace("accept %s", selected.name.c_str());
            if (selected.name == "Options") {
                app.PlaySound("PauseMenu_Select");
                enter(Screen::Options);
            } else if (selected.name == "NewGame") {
                // (RPCS3: state 10 creates the save, state 28 asks about the story so far, then states 0 / 1 load the
                // first level and 2 runs it)
                app.PlaySound("PauseMenu_Select");
                targetLevel.clear(), targetJob.clear(), targetGoal.clear();
                app.SetLoadedFromSave(false);
                enter(Screen::SaveCheck);
            } else if (selected.name == "LoadGame") {
                app.PlaySound("PauseMenu_Select");
                enter(Screen::LoadGame);
#if SLY4_HACKPACK_GUEST
            } else if (selected.name == "ExitGame") {
                app.PlaySound("PauseMenu_Select");
                enter(Screen::ExitAsk);
#endif
            } else {
                notPortedItem = selected.name;
                notPortedText = selected.string;
                enter(Screen::NotPorted);
            }
        }
        break;
    }
    case Screen::Options:
        switch (options.Update(dt, held, pressed)) {
        case OptionsMenu::Result::Back:
            enter(Screen::MainMenu);
            break;
        case OptionsMenu::Result::NotPorted:
            notPortedItem = "MoveList";
            notPortedText = options.NotPortedText();
            enter(Screen::NotPorted);
            break;
        case OptionsMenu::Result::Stay:
            break;
        }
        break;
    case Screen::LoadGame:
        updateSaveList(dt, held, pressed);
        break;
    case Screen::SaveCheck:
        // (state 10: the PS3 makes the save here, SaveGameToList; ours in the first free slot)
        if (overwriteSlot >= 0) {
            if (!(pressed & (ape::Pad_Cross | ape::Pad_Circle)) || screenTime < 0.25f) break;
            ape::Hud_Hide("Prompt");
            const int slot = std::exchange(overwriteSlot, -1);
            if (pressed & ape::Pad_Circle) {
                app.PlaySound("PauseMenu_Back");
                enter(Screen::MainMenu);
                ape::Hud_Show("MainPauseMenu");
                break;
            }
            app.PlaySound("PauseMenu_Select");
            if (!save::Create(slot, app.Strings())) app.Trace("new game: cannot write %s", save::SlotName(slot).c_str());
            app.Trace("new game: %s (over the oldest save)", save::SlotName(slot).c_str());
            enter(Screen::Story);
            break;
        }
        if (screenTime >= kSaveCheckSeconds) {
            const int slot = save::FreeSlot();
            if (slot < 0) {
                overwriteSlot = save::OldestSlot();
                if (overwriteSlot < 0) overwriteSlot = 0;
                if (gui::Widget* w = gui::Gui_Find("FrontEnd.Menus.SaveData")) w->SetVisible(false);
                if (gui::Widget* b = gui::Gui_Find(kPromptButtons))
                    b->SetString(std::string("$BUTTON_X ") + app.Strings().Find(0xbaac5799u) + " $BUTTON_CIRCLE " + app.Strings().Find(0x9268a6afu));
                ape::Hud_Show("Prompt", fillIn(text::kSlotsFull, save::SlotName(overwriteSlot)));
                screenTime = 0;
                app.Trace("new game: all %d slots used, asking to replace %s", save::kSlots, save::SlotName(overwriteSlot).c_str());
                break;
            }
            if (!save::Create(slot, app.Strings())) app.Trace("new game: cannot write %s", save::SlotName(slot).c_str());
            app.Trace("new game: %s", save::SlotName(slot).c_str());
            enter(Screen::Story);
        }
        break;
    case Screen::Story:
        if (screenTime > 0.25f && (pressed & (ape::Pad_Cross | ape::Pad_Circle))) {
            app.PlaySound("PauseMenu_Select");
            app.SetFullStory((pressed & ape::Pad_Cross) != 0);
            enter(Screen::Leaving);
        }
        break;
    case Screen::Leaving:
        // (the screen goes out to black: Common's Fade image)
        if (gui::Widget* fade = gui::Gui_Find("Common.Fade")) {
            fade->SetVisible(true);
            fade->color[3] = uint8_t(std::lround(255 * std::clamp(screenTime / 1.0f, 0.0f, 1.0f)));
        }
        if (screenTime >= kLeaveSeconds) {
            if (targetLevel.empty()) app.RequestLevel(firstLevelPath);
            else app.RequestLevel(targetLevel, targetJob, targetGoal);
        }
        break;
    case Screen::NotPorted:
        if ((pressed & (ape::Pad_Circle | ape::Pad_Cross)) && screenTime > 0.25f) enter(promptReturn);
        break;
    case Screen::ExitAsk:
        if (screenTime <= 0.25f) break;
        if (pressed & ape::Pad_Cross) {
            app.PlaySound("PauseMenu_Select");
            app.Trace("exit game");
            app.RequestQuit();
        } else if (pressed & ape::Pad_Circle) {
            app.PlaySound("PauseMenu_Back");
            ape::Hud_Hide("Prompt");
            enter(Screen::MainMenu);
        }
        break;
    }
}

// ---------------------------------------------------------------- the Load Game page
bool Frontend::Impl::openSaveList() {
    gui::Widget* page = gui::Gui_Find(kSavePage);
    gui::Widget* data = page ? page->Child("Data") : nullptr;
    gui::Widget* menu = page ? page->Child("Menu") : nullptr;
    gui::Widget* header = page ? page->Find("Header.Msg") : nullptr;
    gui::Widget* label = data ? data->Child("Subtitles") : nullptr;
    gui::Widget* value = menu ? menu->Child("Subtitles") : nullptr;
    if (!label || !value || !header) return false;
    ape::Hud_SetMenuState("MainPauseMenu", "Options_Game");
    ape::Hud_Show("MainPauseMenu");
    ape::Hud_Show("LeftButton", kBackPrompt);
    auto& list = saves;
    list.header = header->string;
    header->SetString("$STR_LOAD_GAME");
    // (the page's own frames draw through their 3D anchors: the list goes into Data, the details into Menu; their
    // rows hidden and out of the focus order while the list shows)
    list.hidden.clear();
    for (gui::Widget* f : {data, menu})
        for (auto& w : f->children)
            if (w->name.rfind("Save", 0) != 0 && w->name != "Details" && w->name != "Footer")
                list.hidden.push_back({w.get(), w->visible, w->takeFocus}), w->SetVisible(false), w->takeFocus = false;
    list.rows = data;
    if (!data->Child("Save0")) {
        auto make = [&](const gui::Widget& from, gui::Widget* parent, const std::string& name, float x, float y, float scale, bool focus) {
            gui::Widget* w = gui::Gui_CloneChild(from, parent, name);
            w->position[0] = x, w->position[1] = y;
            w->scale[0] = w->scale[1] = scale;
            w->wrap = 0, w->leading = 0.85f;
            w->takeFocus = focus;
            if (!focus) gui::Gui_ClearChildren(w), w->align = 0x00;   // (top left)
            return w;
        };
        for (int i = 0; i < kSavesPerPage; ++i) make(*label, data, "Save" + std::to_string(i), -450, 10.0f + 88.0f * float(i), 0.72f, true);
        make(*value, menu, "Details", 40, -25, 0.62f, false);
        make(*value, data, "Footer", -450, 340, 0.62f, false);
    }
    list.details = menu->Child("Details");
    list.footer = data->Child("Footer");
    for (gui::Widget* w : {list.details, list.footer}) w->SetVisible(true);
    list.hint = gui::Gui_Find(std::string(kSavePage) + ".Desc.Msg");
    list.hintText = list.hint ? list.hint->string : std::string();
    list.open = true;
    list.ask = SaveList::Ask::None;
    list.slots = save::Slots(app.Strings());
    saveListPage(0, 0);
    return true;
}

void Frontend::Impl::closeSaveList() {
    auto& list = saves;
    if (!list.open) return;
    for (int i = 0; i < kSavesPerPage; ++i)
        if (gui::Widget* row = list.rows->Child("Save" + std::to_string(i))) row->SetVisible(false), row->takeFocus = false;
    for (gui::Widget* w : {list.details, list.footer}) w->SetVisible(false);
    for (const auto& h : list.hidden) h.w->SetVisible(h.visible), h.w->takeFocus = h.focus;
    if (gui::Widget* header = gui::Gui_Find(std::string(kSavePage) + ".Header.Msg")) header->SetString(list.header);
    if (list.hint) list.hint->SetString(list.hintText);
    ape::Hud_Hide("Prompt");
    list = SaveList{};
}

void Frontend::Impl::saveListDetails() {
    auto& list = saves;
    const size_t index = size_t(list.page * kSavesPerPage + nav.focus);
    if (list.slots.empty() || index >= list.slots.size()) {
        list.details->SetString({});
        ape::Hud_Hide("RightButton");
        if (list.hint) list.hint->SetString(std::string("$BUTTON_SELECT ") + text::kCrossSaves);
        return;
    }
    const save::SlotInfo& slot = list.slots[index];
    if (slot.readable)
        list.details->SetString(slot.title + "\n\n" + slot.details + "\n\n" + text::kPlayTime + " " + playTimeText(slot.playTime));
    else
        list.details->SetString(text::kUnreadable);
    // (long titles stay inside the frame)
    constexpr float width = 520, height = 330, preferred = 0.62f;
    float w = 0, h = 0;
    gui::Label_Measure(*list.details, &w, &h);
    list.details->scale[0] = list.details->scale[1] = std::min({preferred, width / std::max(w, 1.0f), height / std::max(h, 1.0f)});
    if (slot.readable) ape::Hud_Show("RightButton", kSelectPrompt);
    else ape::Hud_Hide("RightButton");
    if (list.hint)
        list.hint->SetString(std::string("$BUTTON_SQUARE ") + text::kDeleteSave + "    $BUTTON_TRIANGLE " + text::kUploadToCloud +
                             "    $BUTTON_SELECT " + text::kCrossSaves);
}

void Frontend::Impl::saveListPage(int page, int focus) {
    auto& list = saves;
    const int last = list.slots.empty() ? 0 : (int(list.slots.size()) - 1) / kSavesPerPage;
    list.page = std::clamp(page, 0, last);
    for (int i = 0; i < kSavesPerPage; ++i) {
        gui::Widget* row = list.rows->Child("Save" + std::to_string(i));
        const size_t index = size_t(list.page * kSavesPerPage + i);
        const bool shown = index < list.slots.size() || (i == 0 && list.slots.empty());
        row->SetVisible(shown);
        row->takeFocus = index < list.slots.size();
        if (!shown) continue;
        if (list.slots.empty()) {
            // (the original's "NO SAVES", greyed)
            row->SetString(kStrNoSaves);
            if (const gui::Widget* disabled = gui::Gui_Find("Common.Elements.MenuItemDisabled")) std::copy_n(disabled->color, 4, row->color);
            continue;
        }
        if (const gui::Widget* normal = gui::Gui_Find("Common.Elements.MenuItem")) std::copy_n(normal->color, 4, row->color);
        const save::SlotInfo& slot = list.slots[index];
        const std::string progress = slot.readable ? "  " + std::to_string(slot.percent) + "%" : "  !";
        row->SetString(save::SlotName(slot.slot) + progress + "\n" + dateText(slot.modified));
        float w = 0, h = 0;
        gui::Label_Measure(*row, &w, &h);
        row->scale[0] = row->scale[1] = w > 0 ? std::min(0.72f, 430.0f / w) : 0.72f;
    }
    nav = {};
    nav.focus = std::clamp(focus, 0, std::max(0, std::min(kSavesPerPage, int(list.slots.size()) - list.page * kSavesPerPage) - 1));
    nav.Build(list.rows);
    if (list.slots.empty() || last == 0) list.footer->SetString({});
    else list.footer->SetString((list.page ? std::string("$BUTTON_LTRIG1 ") : std::string()) + std::to_string(list.page + 1) + " / " +
                                std::to_string(last + 1) + (list.page < last ? " $BUTTON_RTRIG1" : ""));
    saveListDetails();
    app.Trace("save-list %zu saves page %d/%d", list.slots.size(), list.page + 1, last + 1);
}

void Frontend::Impl::savePrompt(const std::string& message, bool yesNo) {
    ape::Hud_Hide("MainPauseMenu");
    ape::Hud_Hide("LeftButton");
    ape::Hud_Hide("RightButton");
    if (gui::Widget* b = gui::Gui_Find(kPromptButtons)) {
        const gui::StringTable& strings = app.Strings();
        const char* yes = strings.Find(kStrYes);
        const char* no = strings.Find(kStrNo);
        const char* cont = strings.Find(ape::HashName("STR_CONTINUE"));
        b->SetString(yesNo ? std::string("$BUTTON_X ") + (yes ? yes : "Yes") + " $BUTTON_CIRCLE " + (no ? no : "No")
                     : message.empty() ? std::string() : std::string("$BUTTON_X ") + (cont ? cont : "Continue"));
    }
    ape::Hud_Show("Prompt", message);
    if (gui::Widget* d = gui::Gui_Find(kPromptText)) d->SetString(message);
    screenTime = 0;
}

void Frontend::Impl::saveListBack() {
    auto& list = saves;
    list.ask = SaveList::Ask::None;
    ape::Hud_Hide("Prompt");
    ape::Hud_SetMenuState("MainPauseMenu", "Options_Game");
    ape::Hud_Show("MainPauseMenu");
    ape::Hud_Show("LeftButton", kBackPrompt);
    list.slots = save::Slots(app.Strings());
    saveListPage(list.page, nav.focus);
}

bool Frontend::Impl::loadSlot(int slot) {
    std::string why;
    if (!save::Load(slot, &why)) {
        app.Trace("load %s: %s", save::SlotName(slot).c_str(), why.c_str());
        return false;
    }
    if (!app.ContinueTarget(&targetLevel, &targetJob, &targetGoal)) {
        app.Trace("load %s: nothing to continue", save::SlotName(slot).c_str());
        save::Forget();
        return false;
    }
    app.SetLoadedFromSave(true);
    app.Trace("load %s: %s job %s goal \"%s\"", save::SlotName(slot).c_str(), targetLevel.c_str(), targetJob.c_str(), targetGoal.c_str());
    return true;
}

void Frontend::Impl::updateSaveList(float dt, uint32_t held, uint32_t pressed) {
    auto& list = saves;
    using Ask = SaveList::Ask;
    if (!list.open) {
        if (pressed & ape::Pad_Circle) app.PlaySound("PauseMenu_Back"), enter(Screen::MainMenu);
        return;
    }
    // ---- a question / message / ShadowNet request over the page
    if (list.ask == Ask::CloudWait) {
        cloud::Result r;
        if (!cloud::Poll(r)) return;
        if (r.op == cloud::Op::Meta) {
            if (!r.ok) return list.ask = Ask::Message, savePrompt(r.message, false);
            if (list.askSlot >= 0) {
                list.cloudRevision = r.meta.exists ? r.meta.revision : 0;
                list.ask = Ask::CloudUpload;
                const std::string replace = r.meta.exists ? std::string(text::kCloudReplace) + "\n" + r.meta.summary + "  (" + r.meta.date + ")\n" : "";
                savePrompt(replace + fillIn(text::kCloudUploadAsk, save::SlotName(list.askSlot)), true);
            } else if (!r.meta.exists) {
                list.ask = Ask::Message, savePrompt(text::kCloudNoSave, false);
            } else {
                list.ask = Ask::CloudDownload;
                const int slot = cloud::DownloadSlot();
                const std::string ask = slot >= 0 ? fillIn(text::kCloudDownloadAsk, save::SlotName(slot))
                                                  : fillIn(text::kCloudSlotsFull, save::SlotName(0));
                savePrompt(std::string(text::kCrossSaves) + ": " + r.meta.summary + "  (" + r.meta.date + ")\n" + ask, true);
            }
        } else if (r.op == cloud::Op::Upload) {
            if (r.conflict) {   // (the cloud save changed meanwhile: shown again)
                list.cloudRevision = r.meta.revision;
                list.ask = Ask::CloudUpload;
                savePrompt(std::string(text::kCloudReplace) + "\n" + r.meta.summary + "  (" + r.meta.date + ")\n" +
                               fillIn(text::kCloudUploadAsk, save::SlotName(list.askSlot)), true);
            } else {
                list.ask = Ask::Message, savePrompt(r.message, false);
            }
        } else if (r.op == cloud::Op::Download) {
            list.ask = Ask::Message;
            savePrompt(r.ok ? fillIn(text::kCloudDownloaded, save::SlotName(r.slot)) : r.message, false);
            app.Trace("cross-saves: download %s slot %d", r.ok ? "ok" : "failed", r.slot);
        }
        return;
    }
    if (list.ask != Ask::None) {
        if (screenTime < 0.25f || !(pressed & (ape::Pad_Cross | ape::Pad_Circle))) return;
        const bool yes = (pressed & ape::Pad_Cross) != 0;
        app.PlaySound(yes ? "PauseMenu_Select" : "PauseMenu_Back");
        const Ask ask = list.ask;
        if (yes && ask == Ask::Delete) {
            const bool ok = save::Delete(list.askSlot);
            app.Trace("delete %s %s", save::SlotName(list.askSlot).c_str(), ok ? "ok" : "FAILED");
            if (!ok) return list.ask = Ask::Message, savePrompt(text::kSaveFailed, false);
        } else if (yes && ask == Ask::CloudUpload) {
            list.ask = Ask::CloudWait;
            savePrompt(text::kCloudWait, false);
            cloud::Upload(list.askSlot, list.cloudRevision);
            return;
        } else if (yes && ask == Ask::CloudDownload) {
            list.ask = Ask::CloudWait;
            savePrompt(text::kCloudWait, false);
            cloud::Download();
            return;
        }
        saveListBack();
        return;
    }
    // ---- the list
    if (pressed & ape::Pad_Circle) {
        app.PlaySound("PauseMenu_Back");
        enter(Screen::MainMenu);
        return;
    }
    auto cloudStart = [&](int slot) {
        if (const std::string why = cloud::Unavailable(); !why.empty()) {
            app.PlaySound("PauseMenu_Negative");
            list.ask = Ask::Message;
            savePrompt(why, false);
            return;
        }
        list.askSlot = slot;
        list.ask = Ask::CloudWait;
        savePrompt(text::kCloudWait, false);
        cloud::FetchMeta();
    };
    if (pressed & ape::Pad_Select) {   // (Cross-Saves: the cloud save into a free slot; also with no local saves)
        app.PlaySound("PauseMenu_Select");
        cloudStart(-1);
        return;
    }
    const int last = list.slots.empty() ? 0 : (int(list.slots.size()) - 1) / kSavesPerPage;
    if ((pressed & ape::Pad_L1) && list.page > 0) return app.PlaySound("PauseMenu_Scroll"), saveListPage(list.page - 1, 0);
    if ((pressed & ape::Pad_R1) && list.page < last) return app.PlaySound("PauseMenu_Scroll"), saveListPage(list.page + 1, 0);
    if (list.slots.empty()) return;
    const int before = nav.focus;
    const int result = nav.Update(dt, held, pressed & ~ape::Pad_Circle);
    if (nav.focus != before) app.PlaySound("PauseMenu_Scroll"), saveListDetails();
    const size_t index = size_t(list.page * kSavesPerPage + nav.focus);
    if (index >= list.slots.size()) return;
    const save::SlotInfo& slot = list.slots[index];
    if (pressed & ape::Pad_Square) {
        app.PlaySound("PauseMenu_Select");
        list.askSlot = slot.slot;
        list.ask = Ask::Delete;
        savePrompt(std::string(text::kDeleteConfirm) + "\n" + save::SlotName(slot.slot), true);
    } else if (pressed & ape::Pad_Triangle) {
        if (!slot.readable) {
            app.PlaySound("PauseMenu_Negative");
            return;
        }
        app.PlaySound("PauseMenu_Select");
        cloudStart(slot.slot);
    } else if (result == 1) {
        if (slot.readable && loadSlot(slot.slot)) {
            app.PlaySound("PauseMenu_Select");
            enter(Screen::Leaving);
        } else {
            app.PlaySound("PauseMenu_Negative");
            list.ask = Ask::Message;
            savePrompt(text::kUnreadable, false);
        }
    }
}


Frontend::Frontend(GameApp& app, bool title, bool loadGame, uint32_t held) : m(std::make_unique<Impl>(app)) {
    // The press that left the level has already been handled by its pause menu.
    m->menuPrevious = held;
    PrepareMenus(app);
    m->level.Load(app.Archive(), frontendLevelPath);
    m->level.Start();
    if (title) m->enter(Screen::Title);
    if (title && loadGame) m->enter(Screen::LoadGame);
}

void Frontend::ShowTitle() {
    if (m->screen == Screen::Boot) m->enter(Screen::Title);
}

Frontend::~Frontend() {
    m->app.Options().Save();
    if (gui::Widget* fade = gui::Gui_Find("Common.Fade")) fade->SetVisible(false), fade->color[3] = 255;
    if (gui::Widget* w = gui::Gui_Find("FrontEnd.Menus.SaveData")) w->SetVisible(false);
    m->level.Unload();
}

void Frontend::Update(float dt, const ape::PadState& pad) {
    const uint32_t held = MenuButtons(pad);
    const uint32_t pressed = held & ~m->menuPrevious;
    m->menuPrevious = held;
    m->update(dt, held, pressed);
    m->level.Update(dt);
}

LevelSession& Frontend::Level() { return m->level; }

void Frontend::Draw(int width, int height) {
    m->level.Draw(width, height);
}

}  // namespace cane::sly4
