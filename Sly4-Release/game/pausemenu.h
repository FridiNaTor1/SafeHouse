#pragma once
// The pause menu in a level: START in a level opens the level's PauseMenu HUD (Scripts/Levels/UI/Menus/Pause:
// a HUDMenu on STATIC_PauseMenu, state "Main" over InGame.3DElements.Pause) as the original's FUN_00476c90 runs it:
// Options, Extras, Save Game, Load Game, Cross-Save, Restart Checkpoint, Skip Cinematic, Return to Hideout, Go to Main
// Menu. Which rows show follows the original (RPCS3 and FUN_00476c90): Restart Checkpoint in a job outside a cinematic,
// Skip Cinematic in a cinematic, Return to Hideout when the episode has a hideout; Cross-Save stays hidden (the user's
// decision: ShadowNet's own cross-save comes later) and the port adds Quit to Desktop under Go to Main Menu, as the other
// ports' pause menus have it. The world stands still while the menu is open; the HUD and the GUI go on.
#include <cstdint>
#include <memory>

namespace ape { struct PadState; }

namespace cane::sly4 {

class GameApp;

class PauseMenu {
public:
    explicit PauseMenu(GameApp& app);
    ~PauseMenu();

    struct Context {
        bool job = false;          // a job runs (Restart Checkpoint)
        bool cinematic = false;    // a cinematic plays (no Restart Checkpoint)
        bool skipCinematic = false;
        bool hideout = false;      // the episode has a hideout to return to (Return to Hideout)
        bool inHideout = false;    // (the hideout itself: Return to Hideout still shows, as RPCS3's)
        bool canSave = false;      // a game is in progress (Save Game)
        bool hacking = false;
    };
    enum class Action { None, Resume, Restart, SkipCinematic, Hideout, MainMenu, Desktop, LoadGame };

    bool IsOpen() const;
    void Open(const Context& context);
    // (FUN_002e7694, the first mask's Yes: GameApp state 0xd) opened straight on its Extras page
    void OpenExtras(const Context& context);
    void Close();
    // one frame while open (the menu's buttons: MenuButtons(pad)); an Action other than None closes the menu
    Action Update(float dt, uint32_t held, uint32_t pressed);
    // the pause screen behind the menu (the Hackpack's ScreenFx_Pause*, FUN_00332c14 / 0033287c): the picture blurred
    // to Game.PauseScreen.BlurIntensity and tinted Game.PauseScreen.DesatColor over BlurOutroDuration, back when closed;
    // every frame in a level (the fade out runs after the menu closed)
    void UpdateScreen(float dt, bool mapOpen);
    void ResetScreen();   // (a level change: no blur left over)

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
