#pragma once

#include <cstdint>

namespace ape {

// Button bits follow the PS3 pad's digital words.
enum PadButton : uint32_t {
    Pad_Select = 1u << 0, Pad_L3 = 1u << 1, Pad_R3 = 1u << 2, Pad_Start = 1u << 3,
    Pad_Up = 1u << 4, Pad_Right = 1u << 5, Pad_Down = 1u << 6, Pad_Left = 1u << 7,
    Pad_L2 = 1u << 8, Pad_R2 = 1u << 9, Pad_L1 = 1u << 10, Pad_R1 = 1u << 11,
    Pad_Triangle = 1u << 12, Pad_Circle = 1u << 13, Pad_Cross = 1u << 14, Pad_Square = 1u << 15,
};

struct PadState {
    bool connected = false;
    uint32_t buttons = 0, pressed = 0;   // held, and newly pressed this frame
    uint8_t lx = 128, ly = 128, rx = 128, ry = 128;   // 0..255, 128 centre
    bool hasAccel = false;
    float accel[3] = {0, 0, 0};   // m/s², x right, y out of the pad face, z towards the player
    float accelGain = 1.0f;
    bool accelPhone = false;
    int sixaxis[3] = {-1, -1, -1};   // raw scripted readings (0..1023), or -1 for absent
};

} // namespace ape
