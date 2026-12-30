#pragma once
// The HUD can use pack artwork even without the optional shader engine.
struct OpticFrame3 {
    unsigned texture = 0;
    // Clouds in place of the Guru's own lens (the disc's screen object 1038):
    // only a pack asks for them (guruMist).
    bool mist = false;
    int ink = 0;
};
OpticFrame3 GetOpticFrame3(bool engineer);
