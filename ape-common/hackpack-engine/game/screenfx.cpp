// The pause screen's blur and tint behind the message boxes and the pause menu (GameApp: FUN_00332c14 on,
// FUN_0033287c off; per frame FUN_00337848 the blur, FUN_00337b38 the desaturation's colour fades). FUN_00332df0 turns
// it on for the HUD states 3 (a message box: the autosave notice, the PS3-dialog prompts) and 4 (the pause menu).
//
// On (the first of nested calls): the blur from 0 to Game.PauseScreen.BlurIntensity over BlurOutroDuration, its passes
// BlurDepth (1..5); a colour fade pushed on the desaturation: its amount 0 -> 1, its tint white -> DesatColor over
// that time. Off (the last): the blur back to 0, and the fade from the tint back to white (amount 1 -> 0), removed
// when done. agl draws them in the level's post chain (agl::SetScreenFx), over the level's own blur / desaturation.
#include <algorithm>
#include <cstdint>
#include <vector>

#include "../ape/tune.h"
#include "game.h"
#if BENTLEY_AGL
#include "agl/agl.h"
#endif

namespace game {
namespace {
struct Ramp {   // FUN_00337848's (from, to, duration, time)
    float from = 0, to = 0, duration = 0, time = 0;
    bool running = false, on = false;
    float value() const { return duration > 0 ? from + (to - from) * std::min(1.0f, time / duration) : to; }
};
struct Fade {   // one entry of FUN_00337b38's stack: amount and tint from -> to
    float from = 0, to = 1, duration = 0, time = 0;
    uint8_t a[4]{255, 255, 255, 255}, b[4]{255, 255, 255, 255};
    bool removeWhenDone = false;
};
struct State {
    int depth = 0;   // GameApp+0x34: nested On calls
    Ramp blur;
    int passes = 1;
    std::vector<Fade> fades;
    int fadeIndex = -1;   // GameApp+0x35: the On call's fade
    uint8_t tint[4]{255, 255, 255, 255};   // the On call's tint (the off fade starts from it)
} g;
}  // namespace

void ScreenFx_PauseOn() { ScreenFx_PauseOn(nullptr); }
void ScreenFx_PauseOn(const uint8_t tint[4]) {
    if (g.depth++ != 0) return;
    static ape::TuneRef intensity("Game.PauseScreen.BlurIntensity"), depth("Game.PauseScreen.BlurDepth"),
        duration("Game.PauseScreen.BlurOutroDuration"), colour("Game.PauseScreen.DesatColor");
    g.blur = {0, intensity->f, duration->f, 0, true, true};
    g.passes = depth->i;
    Fade f;
    std::copy(tint ? tint : colour->c, (tint ? tint : colour->c) + 4, g.tint);
    std::copy(g.tint, g.tint + 4, f.b);
    f.from = 0, f.to = 1, f.duration = duration->f;
    g.fadeIndex = int(g.fades.size());
    g.fades.push_back(f);
}

void ScreenFx_PauseOff() {
    if (g.depth == 0 || --g.depth != 0) return;
    static ape::TuneRef intensity("Game.PauseScreen.BlurIntensity"), duration("Game.PauseScreen.BlurOutroDuration"),
        colour("Game.PauseScreen.DesatColor");
    g.blur = {intensity->f, 0, duration->f, 0, true, false};
    if (g.fadeIndex >= 0 && g.fadeIndex < int(g.fades.size())) {
        Fade& f = g.fades[size_t(g.fadeIndex)];
        (void)colour;
        std::copy(g.tint, g.tint + 4, f.a);
        std::fill(f.b, f.b + 4, uint8_t(255));
        f.from = 1, f.to = 0, f.duration = duration->f, f.time = 0, f.removeWhenDone = true;
    }
    g.fadeIndex = -1;
}

bool ScreenFx_PauseActive() { return g.depth > 0; }

void ScreenFx_Fade(float from, float to, float duration, const uint8_t tint[4]) {
    Fade f;
    std::copy(tint, tint + 4, f.b);
    f.from = from, f.to = to, f.duration = duration;
    g.fades.push_back(f);
}

void ScreenFx_FadesClear() {
    g.fades.clear();
    g.fadeIndex = -1;
}

void ScreenFx_Update(float dt) {
    // the blur (FUN_00337848): runs until its time reaches the duration, then stays (on) or turns off
    if (g.blur.running) {
        g.blur.time = std::min(g.blur.duration, g.blur.time + dt);
        if (g.blur.time >= g.blur.duration) g.blur.running = false;
    }
    // the fades (FUN_00337b38): each one's time; a finished "off" fade leaves the stack; the top one is drawn
    for (size_t i = g.fades.size(); i-- > 0;) {
        Fade& f = g.fades[i];
        if (f.time + dt >= f.duration) {
            if (f.removeWhenDone) {
                g.fades.erase(g.fades.begin() + long(i));
                if (g.fadeIndex > int(i)) --g.fadeIndex;
                continue;
            }
            f.time = f.duration;
        } else {
            f.time += dt;
        }
    }
#if BENTLEY_AGL
    agl::ScreenFx fx;
    if (g.blur.on || g.blur.running) {
        fx.blur = std::clamp(g.blur.value(), 0.0f, 1.0f);
        fx.blurPasses = std::clamp(g.passes, 1, 5);
    }
    if (!g.fades.empty()) {
        const Fade& f = g.fades.back();
        const float t = f.duration > 0 ? f.time / f.duration : 1.0f;
        fx.desat = std::clamp(f.from + (f.to - f.from) * t, 0.0f, 1.0f);
        const int k = int(t * 255.0f);
        for (int c = 0; c < 3; ++c) fx.tint[c] = float((f.a[c] + (((f.b[c] - f.a[c]) * k) >> 8)) & 0xff) / 255.0f;
        fx.desatOn = true;
    }
    agl::SetScreenFx(fx);
#endif
}

}  // namespace game
