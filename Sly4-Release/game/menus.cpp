// The menus the front end and the levels share. See menus.h.
#include "menus.h"
#include "game.h"
#include "options.h"
#include "pcsettings.h"

#include "gui/string_table.h"
#include "name_hash.h"
#include "pad_state.h"
#include "world/hud.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

#if SLY4_HACKPACK_GUEST
#include "hackpack-engine/game/qol.h"
#endif

namespace cane::sly4 {
namespace {

struct OptionsPage {
    const char* category;
    const char* state;
};
constexpr OptionsPage kOptionPages[] = {
    {"Game", "Options_Game"}, {"Controls", "Options_Controls"}, {"Audio", "Options_Audio"},
};
constexpr auto kOptionsFrame = "Common.3DElements.Options";
// the PC settings: the Hackpack's More Settings row under the Game page's rows (qol::EnsureMoreRow: a copy
// of Reset Defaults) and its page in that frame (ape-common/hackpack-engine/game/qol.h, shared), as the Hackpack's
#if SLY4_HACKPACK_GUEST
constexpr auto kMoreRow = "MoreSettings";
constexpr auto kMorePage = "Common.3DElements.Options_Game";
#endif

// Rows the port leaves out (the user's decision, 2026-11-30): Cross Save on the main menu, the stereoscopic 3D
// settings and the PS Vita AR Server on the Options page. Hidden like the original hides an unavailable row: not
// drawn, not focusable, and the rows under it move up by the row pitch so the remaining layout stays continuous.
struct SkippedRow {
    const char* menu;   // the menu's row frame
    const char* row;
};
constexpr SkippedRow kSkippedRows[] = {
    {"FrontEnd.3DElements.MainPauseMenu.Menu.Menu", "Cloud"},
    {"Common.3DElements.Options_Game.Menu", "State"},
    {"Common.3DElements.Options_Game.Menu", "Strength"},
    {"Common.3DElements.Options_Game.Menu", "ARServer"},
    {"Common.3DElements.Options_Game.Data", "State"},
    {"Common.3DElements.Options_Game.Data", "Strength"},
    {"Common.3DElements.Options_Game.Data", "ARServer"},
};

int hideSkippedRows() {
    int hidden = 0;
    for (const SkippedRow& s : kSkippedRows) {
        gui::Widget* menu = gui::Gui_Find(s.menu);
        if (!menu) continue;
        gui::Widget* row = nullptr;
        for (auto& c : menu->children)
            if (c->name == s.row) row = c.get();
        if (!row || !row->visible) continue;
        const float y = row->position[1];
        // the pitch: the gap to the next row below (60 in the shipped menus)
        float pitch = 0;
        for (auto& c : menu->children)
            if (c.get() != row && c->position[1] > y && (pitch == 0 || c->position[1] - y < pitch)) pitch = c->position[1] - y;
        row->SetVisible(false);
        row->takeFocus = false;
        for (auto& c : menu->children)
            if (c.get() != row && c->position[1] > y) c->position[1] -= pitch;
        ++hidden;
    }
    return hidden;
}

// Rows a fresh profile cannot use yet: drawn with Common.Elements.MenuItemDisabled's colour and left out of the
// focus order (the original's main menu shows Extras greyed until something is unlocked).
constexpr SkippedRow kLockedRows[] = {
    {"FrontEnd.3DElements.MainPauseMenu.Menu.Menu", "Unlockables"},
};

int lockRows() {
    int locked = 0;
    for (const SkippedRow& s : kLockedRows) {
        gui::Widget* menu = gui::Gui_Find(s.menu);
        gui::Widget* row = menu ? menu->Child(s.row) : nullptr;
        if (!row) continue;
        // (Common.Elements.MenuItemDisabled: color #646464ff)
        const gui::Widget* disabled = gui::Gui_Find("Common.Elements.MenuItemDisabled");
        const uint8_t grey[4] = {0x64, 0x64, 0x64, 0xff};
        std::copy_n(disabled ? disabled->color : grey, 4, row->color);
        row->takeFocus = false;
        ++locked;
    }
    return locked;
}

}  // namespace

void PrepareMenus(GameApp& app) {
    if (app.frontendGuiPrepared) return;   // (once per GUI build: hiding moves the rows below up)
    app.frontendGuiPrepared = true;
    const int hidden = hideSkippedRows();
    const int locked = lockRows();
    // (the installed US startup uses the system language and has no language picker; RPCS3 shows no Language row)
    for (auto path : {"Common.3DElements.Options_Game.Menu.Language", "Common.3DElements.Options_Game.Data.Language"})
        if (auto* widget = gui::Gui_Find(path)) widget->SetVisible(false), widget->takeFocus = false;
    app.Trace("gui: %d skipped rows hidden, %d locked", hidden, locked);
}

// ---------------------------------------------------------------- Options
OptionsMenu::OptionsMenu(GameApp& app, const char* hud, bool phases) : m_app(app), m_hud(hud), m_phases(phases) {}

void OptionsMenu::Open(int focus) { show("Options", focus); }

void OptionsMenu::show(const char* state, int focus) {
    m_page = state;
    const std::string_view page = state;
    if (m_phases)
        m_app.SetPhase(page == "Options_Game" ? Phase::OptionsGame : page == "Options_Controls" ? Phase::OptionsControls :
                       page == "Options_Audio" ? Phase::OptionsAudio : Phase::Options);
    ape::Hud_SetMenuState(m_hud, state);
    ape::Hud_Show(m_hud);
    ape::Hud_Show("LeftButton", kBackPrompt);
    ape::Hud_Show("RightButton", kSelectPrompt);
    const std::string frame = std::string("Common.3DElements.") + state;
#if SLY4_HACKPACK_GUEST
    if (frame == kMorePage) game::qol::EnsureMoreRow(kMorePage);
#endif
    m_nav = {};
    m_nav.wrap = true;
    m_nav.focus = focus;
    m_nav.Build(gui::Gui_Find(frame + (frame == kOptionsFrame ? ".Menu" : ".Data")));
    refresh();
    std::string rows;
    for (const auto* widget : m_nav.items) rows += (rows.empty() ? "" : ",") + widget->name;
    m_app.Trace("options %s rows %s", state, rows.c_str());
}

void OptionsMenu::refresh() {
    const std::string frame = std::string("Common.3DElements.") + m_page;
    const auto* focused = m_nav.items.empty() ? nullptr : m_nav.items[size_t(m_nav.focus)];
    const char* help = "";
    if (auto* values = gui::Gui_Find(frame + ".Menu")) {
        for (size_t i = 0; i < std::size(kOptionDefs); ++i) {
            const OptionDef& option = kOptionDefs[i];
            auto* widget = values->Child(option.row);
            if (!widget) continue;
            const int value = m_app.Options().Value(i);
            const bool selected = focused && focused->name == option.row;
            if (selected) help = option.description;
            for (auto name : {"SelectL", "SelectR"})
                if (auto* marker = widget->Child(name)) marker->SetVisible(selected);
            if (option.kind == OptionDef::Slider) {
                if (auto* tick = widget->Child("Tick")) tick->position[0] = 220.0f * value / 100.0f;
            } else if (option.kind == OptionDef::Inversion) {
                widget->SetString(value ? "$STR_INVERTED" : "$STR_NORMAL");
            } else {
                widget->SetString(value ? "$STR_ON" : "$STR_OFF");
            }
        }
    }
    if (auto* description = gui::Gui_Find(frame + ".Desc.Msg")) description->SetString(help);
}

OptionsMenu::Result OptionsMenu::Update(float dt, uint32_t held, uint32_t pressed) {
#if SLY4_HACKPACK_GUEST
    if (game::qol::MorePage_IsOpen()) {
        // (the shared page saves its Settings.ini on the way out; its rows hidden, the Game page's own back)
        if (game::qol::MorePage_Update(m_nav, dt, pressed, held)) {
            show("Options_Game", 0);
            for (size_t i = 0; i < m_nav.items.size(); ++i)
                if (m_nav.items[i]->name == kMoreRow) m_nav.SetFocus(int(i), true);
            refresh();
        }
        return Result::Stay;
    }
#endif
    const bool categories = std::string_view(m_page) == "Options";
    const int before = m_nav.focus;
    const int result = m_nav.Update(dt, held, pressed);
    if (m_nav.focus != before) {
        m_app.PlaySound("PauseMenu_Scroll");
        refresh();
        m_app.Trace("focus %s", m_nav.items[size_t(m_nav.focus)]->name.c_str());
    }
    if (pressed & ape::Pad_Circle) {
        m_app.PlaySound("PauseMenu_Back");
        m_app.Options().Save();
        if (categories) return Result::Back;
        show("Options", m_categoryFocus);
        return Result::Stay;
    }
    if (m_nav.items.empty()) return Result::Stay;
    const std::string& row = m_nav.items[size_t(m_nav.focus)]->name;
    if (categories) {
        if (result != 1) return Result::Stay;
        const auto* page = std::ranges::find(kOptionPages, row, &OptionsPage::category);
        if (page != std::end(kOptionPages)) {
            m_categoryFocus = m_nav.focus;
            m_app.PlaySound("PauseMenu_Select");
            show(page->state, 0);
        } else if (row == "MoveList") {
            m_categoryFocus = m_nav.focus;
            m_notPorted = m_nav.items[size_t(m_nav.focus)]->string;
            return Result::NotPorted;
        }
        return Result::Stay;
    }
    GameOptions& options = m_app.Options();
#if SLY4_HACKPACK_GUEST
    if (row == kMoreRow) {
        if (result == 1) {
            if (auto* description = gui::Gui_Find(std::string(kMorePage) + ".Desc.Msg")) description->SetString("");
            game::qol::MorePage_Open(kMorePage, m_nav);
            m_app.Trace("options more-settings");
        }
        return Result::Stay;
    }
#endif
    if (row == "ResetDefaults" && result == 1) {
        auto* page = gui::Gui_Find(std::string("Common.3DElements.") + m_page + ".Data");
        if (!page) return Result::Stay;
        for (size_t i = 0; i < std::size(kOptionDefs); ++i)
            if (page->Child(kOptionDefs[i].row)) options.Value(i) = kOptionDefs[i].initial;
        options.MarkChanged();
        m_app.PlaySound("PauseMenu_Select");
        options.Apply();
        refresh();
        m_app.Trace("options reset %s", m_page);
        return Result::Stay;
    }
    const auto* option = std::ranges::find(kOptionDefs, row, &OptionDef::row);
    const int direction = (pressed & ape::Pad_Right) ? 1 : (pressed & ape::Pad_Left) ? -1 : 0;
    if (option == std::end(kOptionDefs) || !direction) return Result::Stay;
    int& value = options.Value(size_t(option - kOptionDefs));
    const int was = value;
    if (option->kind == OptionDef::Slider) {
        const float authoredSteps = m_app.TuneFloat("UI.Slider.NumSteps");
        const int steps = authoredSteps >= 1 && authoredSteps <= 100 ? int(authoredSteps) : 20;
        const float position = std::round(value * steps / 100.0f) + direction;
        value = int(std::lround(std::clamp(position, 0.0f, float(steps)) * 100 / steps));
        m_app.PlaySound(was == value ? "PauseMenu_Negative" : "PauseMenu_Slider");
    } else {
        value = 100 - value;
        m_app.PlaySound("PauseMenu_Toggle");
    }
    if (was != value) {
        options.MarkChanged();
        options.Apply();
        refresh();
        m_app.Trace("options value %s %d", option->row, value);
    }
    return Result::Stay;
}

// ---------------------------------------------------------------- the Prompt
void ShowPrompt(GameApp& app, const std::string& text, bool yesNo) {
    if (gui::Widget* b = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg")) {
        const gui::StringTable& strings = app.Strings();
        const char* yes = strings.Find(kStrYes);
        const char* no = strings.Find(kStrNo);
        const char* cont = strings.Find(ape::HashName("STR_CONTINUE"));
        b->SetString(yesNo ? std::string("$BUTTON_X ") + (yes ? yes : "Yes") + " $BUTTON_CIRCLE " + (no ? no : "No")
                           : std::string("$BUTTON_X ") + (cont ? cont : "Continue"));
    }
    ape::Hud_Show("Prompt", text);
    if (gui::Widget* d = gui::Gui_Find("Common.3DElements.Prompt.Desc.Text.Msg")) d->SetString(text);
}

}  // namespace cane::sly4
