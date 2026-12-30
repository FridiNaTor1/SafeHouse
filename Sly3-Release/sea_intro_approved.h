#pragma once
#include "runtime/library.h"
#include "sea_loading.h"

namespace sea_intro {
// Use only in-memory assets that passed the active package and approval checks.
// No game data, filesystem lookup, or guest execution on the loading thread.
inline void startApproved(Loading& loading) noexcept
{
    namespace library = slyforge::library;
    if (library::testProject.empty()) return;
    for (const auto& pkg : library::enabled) {
        if (!pkg.seaLaunch || !pkg.uiDraw || pkg.id != library::testProject) continue;
        bool show = false;
        for (const auto& [key, value] : pkg.settings)
            if (key == "sf_chart_intro") show = value == 1.;
        if (!show) return;
        using Image = std::vector<uint8_t>;
        const Image *chart = nullptr, *ports = nullptr, *mini = nullptr;
        for (const auto& [name, bytes] : pkg.assetFiles) {
            if (name == "chart.png") chart = &bytes;
            else if (name == "ports.png") ports = &bytes;
            else if (name == "mini.png") mini = &bytes;
        }
        const Image empty;
        if ((!pkg.loadingMovie.empty() || (chart && ports && mini)) &&
            loading.start(chart ? *chart : empty, ports ? *ports : empty, mini ? *mini : empty, pkg.loadingMovie))
            std::printf("studio: %s intro started before scene load (%zu movie bytes)\n",
                        pkg.id.c_str(),pkg.loadingMovie.size());
        return;
    }
}
} // namespace sea_intro
