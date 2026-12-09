#include "frame_loop.h"

namespace ape {

void RunFrameLoop(int frameLimit, const FrameLoopCallbacks& callbacks) {
    int frame = 0;
    for (;;) {
        const FrameAction action = callbacks.poll();
        if (action == FrameAction::Stop) return;
        if (action == FrameAction::Idle) continue;

        const FrameDraw draw = callbacks.update(frame);
        const bool lastFrame = frameLimit != 0 && frame + 1 >= frameLimit;
        const bool shouldDraw = draw.force || lastFrame || draw.interval <= 1 || frame % draw.interval == 0;
        if (shouldDraw) callbacks.draw();

        if (!callbacks.afterDraw(frame)) {
            callbacks.present(FramePresentation::EarlyExit);
            return;
        }
        if (lastFrame) {
            callbacks.present(FramePresentation::LimitReached);
            return;
        }
        if (shouldDraw) callbacks.present(FramePresentation::Regular);
        ++frame;
    }
}

} // namespace ape
