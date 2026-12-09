#pragma once
// The menus the front end and the levels share: the GUI preparation the port does once per GUI build (the
// rows it leaves out), the Options pages (Common.3DElements.Options / _Game / _Controls / _Audio over a HUDMenu: the
// front end's MainPauseMenu, a level's PauseMenu: both have the same Options states), and the Prompt question.
#include <cstdint>
#include <string>

#include "gui/gui_widget.h"

namespace cane::sly4 {

class GameApp;

// the retail strings "$BUTTON_CIRCLE Back" and "$BUTTON_X Select" (their key names are not recovered)
inline constexpr auto kBackPrompt = "$h_0f68c4c1";
inline constexpr auto kSelectPrompt = "$h_f5896256";
inline constexpr uint32_t kStrYes = 0xbaac5799, kStrNo = 0x9268a6af;

// the rows the port leaves out (Cross Save on the main menu, 3D Mode / 3D Strength / AR Server and Language on the
// Options page, the user's decisions) and the rows a fresh profile cannot use (Extras greyed): once per GUI build
void PrepareMenus(GameApp& app);

// the Options pages: the categories, then Game / Controls / Audio with their sliders and switches (sly4-options.ini)
class OptionsMenu {
public:
    // hud: the HUDMenu whose states frame the pages ("MainPauseMenu" on the front end, "PauseMenu" in a level);
    // phases: set GameApp's phase (13, 16-18) as the front end's state machine does
    OptionsMenu(GameApp& app, const char* hud, bool phases);
    // the categories page (focus: the row)
    void Open(int focus = 0);
    enum class Result { Stay, Back, NotPorted };
    // Back: Circle on the categories page (the caller shows its menu again); NotPorted: a row the port has no page for
    // (the move list): NotPortedText() names it, Open(CategoryFocus()) comes back
    Result Update(float dt, uint32_t held, uint32_t pressed);
    int CategoryFocus() const { return m_categoryFocus; }
    const std::string& NotPortedText() const { return m_notPorted; }
    const char* Page() const { return m_page; }

private:
    void show(const char* state, int focus);
    void refresh();
    GameApp& m_app;
    const char* m_hud;
    bool m_phases;
    const char* m_page = "Options";
    int m_categoryFocus = 0;
    std::string m_notPorted;
    gui::MenuNav m_nav;
};

// the Prompt HUD with a question and "$BUTTON_X Yes $BUTTON_CIRCLE No" (yesNo) or "$BUTTON_X" + the OK string
void ShowPrompt(GameApp& app, const std::string& text, bool yesNo);

// a frame's rows laid out top down at the group's spacing and centred on it, the hidden ones left out (the in-level
// Pause menu's rows are a group with Spacing="50" and no positions of their own)

}  // namespace cane::sly4
