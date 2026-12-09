#pragma once

#include <functional>

namespace ape {

enum class FrameAction { Run, Idle, Stop };
enum class FramePresentation { Regular, LimitReached, EarlyExit };

struct FrameDraw {
    int interval = 1;
    bool force = false;
};

struct FrameLoopCallbacks {
    std::function<FrameAction()> poll;
    std::function<FrameDraw(int frame)> update;
    std::function<void()> draw;
    std::function<bool(int frame)> afterDraw;
    std::function<void(FramePresentation)> present;
};

// Frame indices start at zero. Idle iterations leave the index unchanged.
// afterDraw runs even when drawing was skipped. If it returns false, present
// once with EarlyExit and stop. A nonzero frame limit forces the last draw.
void RunFrameLoop(int frameLimit, const FrameLoopCallbacks& callbacks);

} // namespace ape
