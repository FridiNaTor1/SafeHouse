#include "frame_clock.h"

#include <algorithm>

namespace ape {

void FrameClock::Start(TimePoint now) {
    m_start = m_last = now;
}

void FrameClock::Sample(TimePoint now, float maxStep, std::optional<float> fixedStep) {
    m_step = fixedStep.value_or(std::min(maxStep, std::chrono::duration<float>(now - m_last).count()));
    m_last = now;
}

double FrameClock::ElapsedSeconds(TimePoint now) const {
    return std::chrono::duration<double>(now - m_start).count();
}

} // namespace ape
