#pragma once
// The front end (GameApp phases 7, 8, 10, 13, 16-19, 28): the FrontEnd level (UI/Frontend: the time machine, Sly and
// Murray, the wormhole and the camera's loop) with its HUDs, the title and the menus over it. See frontend.cpp.
#include <cstdint>
#include <memory>

namespace ape { struct PadState; }

namespace cane::sly4 {

class GameApp;
class LevelSession;

class Frontend {
public:
    // loads the level and starts its script; title: show the title now (else ShowTitle after the startup: the original
    // runs the FrontEnd level from the boot, behind the cards and the movie: RPCS3's camera pose at the title)
    // loadGame: straight to the Load Game page (the pause menu's Load Game; Circle goes to the main menu)
    Frontend(GameApp& app, bool title, bool loadGame = false, uint32_t held = 0);
    ~Frontend();
    Frontend(const Frontend&) = delete;
    Frontend& operator=(const Frontend&) = delete;

    void ShowTitle();
    void Update(float dt, const ape::PadState& pad);
    void Draw(int width, int height);
    LevelSession& Level();   // the FrontEnd level (the debug menu's view hook and readout)

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
