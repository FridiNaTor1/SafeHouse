#pragma once

#include <algorithm>
#include <cmath>

namespace sly3 {
// A high-resolution wheel can deliver a notch across multiple game steps.
// Menus such as ThiefNet also need a neutral step between D-pad presses.
class MenuWheel
{
    double fraction = 0.0;
    int queued = 0;
    bool release = false;

public:
    int step(double delta)
    {
        fraction += delta;
        // Six Windows scroll messages of 20/120 can sum to just under 1.
        const double whole = std::trunc(fraction + std::copysign(1e-9, fraction));
        fraction -= whole;
        queued = int(std::clamp(queued + whole, -4.0, 4.0));
        if (release)
        {
            release = false;
            return 0;
        }
        if (!queued) return 0;
        const int direction = queued > 0 ? 1 : -1;
        queued -= direction;
        release = true;
        return direction;
    }
};
} // namespace sly3
