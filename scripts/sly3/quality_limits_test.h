#pragma once

#include "../../platform/sly3_quality_limits.h"

namespace sly3::quality::test {
static_assert(!Availability{}.cinematic());
static_assert(!Availability{false, 4}.cinematic());
static_assert(!Availability{true, 3}.cinematic());
static_assert(Availability{true, 4, 0, true, 0}.cinematic());
static_assert(Availability{true, 4, 1, false, 0}.cinematic());

constexpr bool BudgetChecks() {
    constexpr std::uint64_t unit = 1024u * 1024u;
    constexpr Availability pack{true, 4, 2};
    const auto unknown = detail::withBudget(pack, 0, 0);
    const auto exact = detail::withBudget(pack, 5 * unit, 3 * unit);
    const auto shortByOne = detail::withBudget(pack, 5 * unit, 3 * unit + 1);
    const auto exceeded = detail::withBudget(pack, 5 * unit, 6 * unit);
    return !unknown.budgetKnown && unknown.cinematic() &&
           exact.budgetKnown && exact.freeMiB == 2 && exact.cinematic() &&
           shortByOne.freeMiB == 1 && !shortByOne.cinematic() &&
           exceeded.freeMiB == 0 && !exceeded.cinematic();
}
static_assert(BudgetChecks());

inline bool ProbeChecks() {
    const auto empty = [](Availability a) {
        return !a.meshEnabled && !a.maxMesh && !a.minCinematicMiB && !a.budgetKnown && !a.freeMiB;
    };
    if (!empty(Probe({}, "pal")) || !empty(Probe({}, "usa")) ||
        !empty(Probe(".", "PAL")) || !empty(Probe(".", "eu")) || !empty(Probe(".", ""))) return false;
#if !__has_include("../../platform/sly3_mesh_contract.h") && !__has_include("sly3_mesh_contract.h")
    if (!empty(Probe(".", "pal")) || !empty(Probe(".", "usa"))) return false;
#endif
    // Exercise dynamic loading even on a CI host without a mesh pack or GPU.
    const auto sample = detail::checkBudget({true, 4, 1});
    return sample.meshEnabled && sample.maxMesh == 4 && sample.minCinematicMiB == 1 &&
           sample.cinematic() == (!sample.budgetKnown || sample.freeMiB >= 1);
}
} // namespace sly3::quality::test
