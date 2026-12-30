#pragma once
// The HUD can use pack artwork even without the optional shader engine.
struct OpticFrame3 {
    unsigned texture = 0;
    bool mist = false;
};
OpticFrame3 GetOpticFrame3(bool engineer);
