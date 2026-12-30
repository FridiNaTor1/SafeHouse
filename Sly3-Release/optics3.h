#pragma once
// The HUD can use pack artwork even without the optional shader engine.
struct OpticFrame3 {
    unsigned texture = 0;
    // The Guru's clouds are native HUD art, including without a texture
    // pack. A pack with custom optics can still explicitly turn them off.
    bool mist = true;
    int ink = 0;
};
OpticFrame3 GetOpticFrame3(bool engineer);
