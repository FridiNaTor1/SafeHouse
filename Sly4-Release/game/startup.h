#pragma once
// The boot before the title (GameApp phases 5 and 6; RPCS3: build/m3-boot-phases): the epilepsy warning and the Sony
// card (GUI/Screens/*_EN.tga: a delay, a one-second fade in, a four-second hold that START / Cross / Circle / Square /
// Triangle cut short from 2.35 s into it, a one-second fade out), then the Sanzaru movie (MOVIES/SANZARUSPLASH.BIK).
#include <cstdint>
#include <memory>

namespace cane::sly4 {

class GameApp;

class Startup {
public:
    explicit Startup(GameApp& app);
    ~Startup();
    // false once the movie is over (or skipped)
    bool Update(float dt, uint32_t pressed);
    void Draw(int width, int height);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
