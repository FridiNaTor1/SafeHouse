#pragma once

#include "work_budget.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace slyforge::dev {
enum class ReloadStatus { Rejected, RestartRequired, Applied };
using Vec3 = std::array<float, 3>;
inline constexpr unsigned MaxEntities = 4096;

struct Entity {
    uint64_t activation{}; // Internal only. Bind to the connection and world epoch on the wire.
    int oid{-1}, cid{-1};
    bool controlled{};
    std::array<float, 16> matrix{}; // Column major, world translation in cm at indices 12-14.
};

struct Camera {
    bool valid{};
    Vec3 position{}, forward{}, up{};
    float fovY{}; // Vertical degrees.
    std::string mode{};
};

struct ModProfile {
    std::string modId, kind;
    bool active{};
    Work work;
    uint64_t memoryBytes{};
    std::string reason;
};
struct Profile {
    TickTotals total;
    std::vector<ModProfile> mods;
};

// Immutable simulation samples. Never expose engine object addresses.
struct Snapshot {
    bool inWorld{};
    unsigned long long frame{};
    unsigned int worldSerial{};
    int record{-1};
    uint64_t worldEpoch{}; // Changes on in-place restarts, including serial reuse.
    bool paused{};
    uint64_t playerActivation{};
    Vec3 playerPosition{}, playerVelocity{}; // cm, cm/s
    Camera camera{};
    std::shared_ptr<const std::vector<Entity>> entities{};
    bool truncated{};
    std::shared_ptr<const Profile> profile{};
    bool editable{}; // Live Test World only. Never inferred from the data record.
};
}
