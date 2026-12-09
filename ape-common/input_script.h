#pragma once

#include <string_view>
#include <vector>

#include "pad_state.h"

namespace ape {

class InputScript {
public:
    // Comma-separated entries such as "start@1600,cross@1750+6,lx=0@1800+60,sz=400@1820+150".
    // A missing duration defaults to six frames.
    explicit InputScript(std::string_view spec);

    // Overlay active events on the sampled pad state. The caller computes button edges.
    void Apply(int frame, PadState& pad) const;

private:
    struct Event {
        int frame;
        int hold = 6;
        uint32_t buttons = 0;
        int axis = -1;   // 0..3 for sticks, 4..6 for raw motion sensors
        int value = 0;
    };
    std::vector<Event> m_events;
};

} // namespace ape
