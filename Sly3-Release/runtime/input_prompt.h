#pragma once

#include <array>
#include <string_view>

// Names follow the sixteen digital sly::input::Action values in commands.h.
// Interpret only explicitly named buttons. Never pass mod text to the
// game's icon-font control language.
namespace slyforge::prompts {
inline constexpr std::array<std::string_view,16> buttons{
    "Select","L3","R3","Start","Up","Right","Down","Left",
    "L2","R2","L1","R1","Triangle","Circle","Cross","Square"
};
inline constexpr std::string_view glyphs = "_{}!^>v<lrLRTOXS";
static_assert(glyphs.size() == buttons.size());
inline constexpr auto literal = buttons.size();

// Emit runs of visible text or one button per control. The caller retains
// ownership of the source. If nothing matched, keep the old rendering path.
template<class Emit>
bool parse(std::string_view text, Emit emit)
{
    constexpr std::string_view prefix = "%{input:";
    std::size_t next = 0, pos = 0;
    while ((pos = text.find(prefix, pos)) != text.npos) {
        const auto start = pos + prefix.size();
        const auto end = text.find('}', start);
        if (end == text.npos) break;
        std::size_t action = 0;
        const auto name = text.substr(start, end - start);
        while (action < buttons.size() && buttons[action] != name) ++action;
        if (action == literal) { pos = start; continue; }

        const bool escape = pos > next && text[pos-1] == '%';
        const auto stop = pos - (escape ? 1u : 0u);
        if (stop > next) emit(text.substr(next, stop - next), literal);
        emit(text.substr(pos, end + 1 - pos), escape ? literal : action);
        next = pos = end + 1;
    }
    if (!next) return false;
    if (next != text.size()) emit(text.substr(next), literal);
    return true;
}
} // namespace slyforge::prompts
