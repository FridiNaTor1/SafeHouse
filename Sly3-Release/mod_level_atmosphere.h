#pragma once
#include "mod_atmosphere_io.h"
#include <array>
#include <cstdlib>

namespace slyforge {
// The same ID can mean a campaign level or the host of an isolated level.
// Keep the two scopes disjoint, including profiles that explicitly turn
// every effect off. enabled() is a draw decision, not a presence check.
template<size_t Count>
struct LevelAtmospheres {
    std::array<Atmosphere, Count> levels{};
    std::array<bool, Count> specified{};
    int preview = -1;

    bool read(const std::filesystem::path& path, int record) {
        if (record < 0 || size_t(record) >= Count || !atmosphere_file::load(path, record, levels[record])) return false;
        specified[record] = true;
        return true;
    }

    bool stage(const std::filesystem::path& path, int only = -1) {
        const auto data = atmosphere_file::readProfile(path);
        if (!data.is_object() || !data.contains("world")) return false;
        const auto& id = data.at("world");
        if (!id.is_number_integer() || id < 0 || id >= Count || (only >= 0 && id != only)) return false;
        const auto record = id.get<int>();
        Atmosphere staged;
        if (!atmosphere_file::decode(data, record, staged) ||
            (only >= 0 && (staged.waterOid || staged.waterGroup != -1))) return false;
        levels[record] = std::move(staged);
        specified[record] = true;
        preview = record;
        return true;
    }

    void generated(int record, bool sea, const Atmosphere* profile) {
        auto& env = levels.at(record);
        if (profile) {
            env = *profile;
        } else {
            env = {};
            env.sky = env.clouds = true;
            env.water = sea;
            env.waterCenter = {0, 0, -95};
            env.waterHalfSize = {24000, 24000};
        }
        specified[record] = true;
    }
};

inline std::filesystem::path studioEnvironmentPath() {
#ifdef _WIN32
    if (const auto* path = _wgetenv(L"SLY3_STUDIO_ATMOSPHERE")) return path;
#else
    if (const auto* path = std::getenv("SLY3_STUDIO_ATMOSPHERE")) return path;
#endif
    return {};
}
} // namespace slyforge
