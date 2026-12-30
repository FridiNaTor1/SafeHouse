#pragma once
#include <cmath>
#include "../../platform/shader_packs.h"
#include "widgets.h"

namespace cane::ui {

// Both panels use the same integer percentages. The pad moves in steps of
// five percentage points, dragging allows finer adjustments.
inline bool materialRows(slyforge::packs::Choice& choice, int maximum = 200, bool showHint = true) {
    if (showHint) caption(tr("Requires a material pack."), color::text2);
    bool reveal = false;
    auto strength = [&](const char* label, int& percent) {
        const float scale = static_cast<float>(maximum);
        float value = static_cast<float>(percent) / scale;
        if (sliderRow(label, &value, 5.f / scale, nullptr, "%.0f%%", scale, px(46), 1.f / scale))
            percent = static_cast<int>(std::lround(value * scale));
        if (GImGui->NavJustMovedToId && ImGui::IsItemFocused()) reveal = true;
    };
    strength("PBR", choice.pbr);
    strength("Parallax", choice.parallax);
    const char* label = tr("Reset both to 100%");
    const float width = measure(fonts().body, label).x + px(68);
    const bool reset = width <= ImGui::GetContentRegionAvail().x
        ? button(label, Tone::Secondary, {width, px(34)}, Icon::Refresh)
        : linkRow(label, nullptr, nullptr, Icon::Refresh);
    // Keep both percentages and their reset in view as one group.
    if (reveal && ImGui::GetWindowHeight() >= px(150)) ImGui::SetScrollHereY(1.0f);
    if (reset) choice.pbr = choice.parallax = 100;
    return reset;
}

// A modal draft can outlive a change in another menu. Only replace fields
// changed here, including both percentages on an explicit reset.
inline slyforge::packs::Choice savePackChanges(const slyforge::packs::Library& library,
                                             const slyforge::packs::Choice& original,
                                             const slyforge::packs::Choice& edited, bool reset) {
    const auto latest = library.selection();
    auto next = latest;
    if (edited.id != original.id) next.id = edited.id;
    if (!library.resources) {
        if (edited.watch != original.watch) next.watch = edited.watch;
        if (edited.paths != original.paths) next.paths = edited.paths;
        if (edited.mix != original.mix) next.mix = edited.mix;
        if (edited.saturation != original.saturation) next.saturation = edited.saturation;
        if (edited.sharpness != original.sharpness) next.sharpness = edited.sharpness;
        if (edited.bloom != original.bloom) next.bloom = edited.bloom;
        if (reset || edited.pbr != original.pbr) next.pbr = edited.pbr;
        if (reset || edited.parallax != original.parallax) next.parallax = edited.parallax;
    }
    if (next != latest) library.save(next);
    return next;
}

} // namespace cane::ui
