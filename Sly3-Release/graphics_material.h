#pragma once

#include <algorithm>
#include <cstdint>

namespace sly3::quality {

// Keep the low 17 bits of REC.bone.w identical for both palette passes.
// The upper 15 bits are only supplied on authored, displaced pack surfaces.
// Globs without a distance limit retain their previous record byte for byte.
constexpr std::uint32_t materialWord(float depth, int rangeCm, int fadePercent) noexcept {
    if (!(depth > 0.f)) return 1u;
    const auto height = static_cast<std::uint32_t>(std::clamp(depth, 0.f, .12f) * 65536.f + .5f);
    const auto word = 1u | (height << 1u);
    if (!height || !rangeCm) return word;
    const auto range = static_cast<std::uint32_t>((std::clamp(rangeCm, 200, 8000) + 25) / 50);
    const auto fade = static_cast<std::uint32_t>(std::clamp(fadePercent, 5, 100));
    return word | (range << 17u) | (fade << 25u);
}

constexpr unsigned materialHeight(std::uint32_t word) noexcept {
    return (word >> 1u) & 65535u;
}

} // namespace sly3::quality
