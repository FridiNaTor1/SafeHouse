#pragma once

#include <chrono>
#include <optional>

namespace ape {

class FrameClock {
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    explicit FrameClock(float initialStep) : m_step(initialStep) {}

    void Start(TimePoint now);
    void Sample(TimePoint now, float maxStep, std::optional<float> fixedStep);

    float StepSeconds() const { return m_step; }
    TimePoint LastSample() const { return m_last; }
    double ElapsedSeconds(TimePoint now) const;

    // Clock samples can also occur while the main loop is paused.
    int Frame() const { return m_frame; }
    void AdvanceFrame() { ++m_frame; }

private:
    TimePoint m_start{};
    TimePoint m_last{};
    float m_step;
    int m_frame = 0;
};

} // namespace ape
