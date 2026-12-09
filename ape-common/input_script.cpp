#include "input_script.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <string>

namespace ape {
namespace {

constexpr struct {
    std::string_view name;
    uint32_t bit;
} kButtons[] = {
    {"select", Pad_Select}, {"l3", Pad_L3}, {"r3", Pad_R3}, {"start", Pad_Start},
    {"up", Pad_Up}, {"right", Pad_Right}, {"down", Pad_Down}, {"left", Pad_Left},
    {"l2", Pad_L2}, {"r2", Pad_R2}, {"l1", Pad_L1}, {"r1", Pad_R1},
    {"triangle", Pad_Triangle}, {"circle", Pad_Circle}, {"cross", Pad_Cross}, {"square", Pad_Square},
};
constexpr std::array<std::string_view, 7> kAxes = {"lx=", "ly=", "rx=", "ry=", "sx=", "sy=", "sz="};

int ParseInt(const char* text) {
    const long value = std::strtol(text, nullptr, 10);
    return static_cast<int>(std::clamp(value, long(std::numeric_limits<int>::min()),
                                      long(std::numeric_limits<int>::max())));
}

} // namespace

InputScript::InputScript(std::string_view spec) {
    while (!spec.empty()) {
        const auto comma = spec.find(',');
        const std::string item(spec.substr(0, comma));
        spec.remove_prefix(comma == std::string_view::npos ? spec.size() : comma + 1);

        const auto at = item.find('@');
        if (at == std::string::npos) continue;

        Event event{ParseInt(item.c_str() + at + 1)};
        const auto plus = item.find('+', at);
        if (plus != std::string::npos) event.hold = std::max(1, ParseInt(item.c_str() + plus + 1));
        const std::string_view control(item.data(), at);
        for (const auto& button : kButtons) {
            if (control == button.name) event.buttons = button.bit;
        }
        for (std::size_t axis = 0; axis < kAxes.size(); ++axis) {
            if (!control.starts_with(kAxes[axis])) continue;
            event.axis = static_cast<int>(axis);
            event.value = std::clamp(ParseInt(item.c_str() + kAxes[axis].size()), 0, axis < 4 ? 255 : 1023);
            break;
        }
        if (event.buttons || event.axis >= 0) m_events.push_back(event);
    }
}

void InputScript::Apply(int frame, PadState& pad) const {
    uint8_t* sticks[] = {&pad.lx, &pad.ly, &pad.rx, &pad.ry};
    for (const auto& event : m_events) {
        if (frame < event.frame || frame >= int64_t(event.frame) + event.hold) continue;
        pad.buttons |= event.buttons;
        if (event.axis >= 4) pad.sixaxis[event.axis - 4] = event.value;
        else if (event.axis >= 0) *sticks[event.axis] = static_cast<uint8_t>(event.value);
    }
}

} // namespace ape
