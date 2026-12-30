#pragma once
// The HUD can use pack artwork even without the optional shader engine.
struct OpticFrame3 {
    unsigned texture = 0;
    bool mist = false;
    int ink = 0;
};
OpticFrame3 GetOpticFrame3(bool engineer);
