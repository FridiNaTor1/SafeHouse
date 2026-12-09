#include "pad_input.h"

#include <algorithm>
#include <cmath>

#include "input_script.h"

namespace ape {
namespace {
constexpr int LeftTriggerIndex = 15;
constexpr int RightTriggerIndex = 16;
constexpr int GuideIndex = 8;

uint16_t MotorStrength(float strength) {
    return uint16_t(std::lround(strength * 65535.0f));
}
} // namespace

uint32_t MapPadButtons(const PhysicalPadButtons& physical, std::span<const int, PadBindingBits.size()> bindings) {
    uint32_t buttons = 0;
    for (size_t i = 0; i < bindings.size(); ++i) {
        const int binding = bindings[i];
        const int index = binding == PadLeftTriggerBinding ? LeftTriggerIndex :
                          binding == PadRightTriggerBinding ? RightTriggerIndex : binding;
        if (index >= 0 && index < int(physical.size()) && physical[index])
            buttons |= PadBindingBits[i];
    }
    return buttons;
}

PhysicalPadStatus PadInput::TrackPhysical(const PadState& sample, const PhysicalPadButtons& physical) {
    PhysicalPadStatus status{.connected = sample.connected};
    uint32_t cursorInput = 0;
    for (int i = 0; i < int(physical.size()); ++i) {
        if (!physical[i]) continue;
        cursorInput |= 1u << i;
        if (status.binding < 0 && i != GuideIndex)
            status.binding = i < LeftTriggerIndex ? i : PadLeftTriggerBinding + i - LeftTriggerIndex;
    }

    bool stickActive = false;
    const int axes[] = {sample.lx, sample.ly, sample.rx, sample.ry};
    for (int i = 0; i < 4; ++i) {
        stickActive |= std::abs(axes[i] - 128) > 40;
        if (axes[i] < 110) cursorInput |= 1u << (17 + 2 * i);
        if (axes[i] > 146) cursorInput |= 2u << (17 + 2 * i);
    }
    status.active = sample.connected && (sample.buttons != 0 || stickActive);
    status.cursorPressed = (cursorInput & ~m_cursorInput) != 0;
    m_cursorInput = cursorInput;
    return status;
}

void PadInput::Read(PadState sample, std::optional<uint32_t> keys, const InputScript* script, int frame) {
    m_previousButtons = m_state.buttons;
    if (keys) {
        sample.buttons |= *keys;
        if (*keys & Pad_Left) sample.lx = 0;
        if (*keys & Pad_Right) sample.lx = 255;
        if (*keys & Pad_Up) sample.ly = 0;
        if (*keys & Pad_Down) sample.ly = 255;
        sample.connected = true;
    }
    if (script) script->Apply(frame, sample);
    sample.pressed = sample.buttons & ~m_previousButtons;
    m_state = sample;
}

void PadInput::ApplyFilters(MouseState& mouse, InputFilter touch, InputFilter input) {
    if (touch) {
        touch(m_state, mouse);
        m_state.pressed = m_state.buttons & ~m_previousButtons;
    }
    if (input) input(m_state, mouse);
}

std::optional<PadRumbleRequest> PadRumbleRequest::Normalize(float strength, float duration) {
    if (!std::isfinite(strength) || !std::isfinite(duration)) return std::nullopt;
    return PadRumbleRequest{std::clamp(strength, 0.0f, 1.0f), duration > 0 ? duration : 1.0f / 60.0f};
}

uint16_t PadRumbleEnvelope::Start(PadRumbleRequest request, FrameClock::TimePoint now) {
    m_request = request;
    m_remaining = request.strength > 0 ? request.duration : 0;
    m_lastWrite = now;
    return MotorStrength(request.strength);
}

std::optional<uint16_t> PadRumbleEnvelope::Step(float dt, FrameClock::TimePoint now) {
    if (m_remaining <= 0) return std::nullopt;
    m_remaining -= dt;
    if (m_remaining > 0 && now - m_lastWrite < std::chrono::milliseconds(16)) return std::nullopt;
    m_lastWrite = now;
    return MotorStrength(m_request.strength * std::max(0.0f, m_remaining) / m_request.duration);
}

} // namespace ape
