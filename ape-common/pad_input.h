#pragma once

#include <array>
#include <optional>
#include <span>

#include "frame_clock.h"
#include "mouse_input.h"
#include "pad_state.h"

namespace ape {

class InputScript;

// Logical buttons in settings order. Physical samples use GLFW's mapped
// button order followed by the left and right trigger.
inline constexpr std::array<uint32_t, 16> PadBindingBits{
    Pad_Up, Pad_Down, Pad_Left, Pad_Right, Pad_Square, Pad_Circle, Pad_Cross, Pad_Triangle,
    Pad_Start, Pad_Select, Pad_L1, Pad_R1, Pad_L2, Pad_R2, Pad_L3, Pad_R3,
};
inline constexpr int PadLeftTriggerBinding = 1000;
inline constexpr int PadRightTriggerBinding = 1001;
using PhysicalPadButtons = std::array<bool, 17>;

uint32_t MapPadButtons(const PhysicalPadButtons& physical, std::span<const int, PadBindingBits.size()> bindings);

struct PhysicalPadStatus {
    bool connected = false;
    bool active = false;
    bool cursorPressed = false;
    int binding = -1;
};

using InputFilter = void (*)(PadState& pad, MouseState& mouse);

class PadInput {
public:
    // Call with the mapped device sample before adding keyboard, replay or touch input.
    PhysicalPadStatus TrackPhysical(const PadState& sample, const PhysicalPadButtons& physical);

    // A present keyboard sample, including an idle one, keeps the pad connected.
    void Read(PadState sample, std::optional<uint32_t> keys, const InputScript* script = nullptr, int frame = 0);
    void ApplyFilters(MouseState& mouse, InputFilter touch, InputFilter input);
    const PadState& State() const { return m_state; }

private:
    PadState m_state;
    uint32_t m_previousButtons = 0;
    uint32_t m_cursorInput = 0;
};

struct PadRumbleRequest {
    float strength;
    float duration;

    static std::optional<PadRumbleRequest> Normalize(float strength, float duration);
};

class PadRumbleEnvelope {
public:
    uint16_t Start(PadRumbleRequest request, FrameClock::TimePoint now);
    // Simulation time drives the decay. Wall time limits device writes.
    std::optional<uint16_t> Step(float dt, FrameClock::TimePoint now);

private:
    PadRumbleRequest m_request{};
    float m_remaining = 0;
    FrameClock::TimePoint m_lastWrite{};
};

} // namespace ape
