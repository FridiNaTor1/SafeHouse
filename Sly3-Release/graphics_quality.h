#pragma once

#include "../platform/sly3_quality.h"

#include <cstdio>
#include <cstdlib>

namespace sly3::quality {

// The native Display menu can switch while playing. Samplers and streamed
// geometry pick up the saved choice on their next initialization.
inline Mode requested = Mode::Custom;
inline Mode active = Mode::Custom;
inline Policy limits = policy(Mode::Custom);
inline Availability resources;
inline bool selectionChanged = false;
inline Policy customLimits = policy(Mode::Custom);
inline bool customEdited = false, rememberPrevious = false;

inline void select(Mode mode) {
    requested = mode;
    active = resolve(mode, resources);
    limits = active == Mode::Custom ? customLimits : policy(active);
}

inline void start(const cane::settings::Sly3Settings& settings) {
    readLimits(settings.unknown, section, customLimits);
    rememberPrevious = customEdited = false;
    select(read(settings));
    selectionChanged = false;
    // A caller can still set an explicit ceiling in Custom. The same process
    // may start another title on a console, so do not adopt our previous value.
    static const std::string original = [] {
        const auto* value = std::getenv("SLY3_MESH_QUALITY");
        return value && value[0] >= '0' && value[0] <= '4' && !value[1] ? std::string(value) : std::string("2");
    }();
    const auto value = active == Mode::Custom ? original : std::to_string(limits.mesh);
#ifdef _WIN32
    _putenv_s("SLY3_MESH_QUALITY", value.c_str());
#else
    setenv("SLY3_MESH_QUALITY", value.c_str(), 1);
#endif
    if (std::getenv("SLY3_QUALITY_TRACE"))
        std::printf("quality: preference=%s active=%s mesh=%s pack=%u maximum=%u budget-known=%u available=%u required=%u\n",
                    names[int(requested)], names[int(active)], value.c_str(), unsigned(resources.meshEnabled),
                    resources.maxMesh, unsigned(resources.budgetKnown), resources.freeMiB, resources.minCinematicMiB);
}

void beginCustomEdit();
void change(int direction);
} // namespace sly3::quality
