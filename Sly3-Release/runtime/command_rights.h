#pragma once
#include <cstdint>
#include <string_view>

namespace slyforge::commands {
// Extra grants are part of the reviewed package digest. They cannot be supplied
// by a guest or by the unapproved single-module preview path.
enum Right : uint32_t {
    EquipmentWrite = 1u << 0,
    PhysicsRead = 1u << 1,
    NavigationRead = 1u << 2,
    InputRead = 1u << 3,
    LocaleRead = 1u << 4,
    Subscribe = 1u << 5,
    SaveRead = 1u << 6,
    SaveWrite = 1u << 7,
    VehicleRead = 1u << 8,
    VehicleWrite = 1u << 9,
    AssetsRead = 1u << 10,
    AssetsWrite = 1u << 11,
    EntityWrite = 1u << 12,
    PlayerWrite = 1u << 13,
    PhysicsWrite = 1u << 14,
    RenderRead = 1u << 15,
    RenderWrite = 1u << 16,
};
inline constexpr uint32_t right(std::string_view name) {
    if (name == "equipment.write") return EquipmentWrite;
    if (name == "physics.read") return PhysicsRead;
    if (name == "navigation.read") return NavigationRead;
    if (name == "input.read") return InputRead;
    if (name == "localization.read") return LocaleRead;
    if (name == "events.subscribe") return Subscribe;
    if (name == "save.read") return SaveRead;
    if (name == "save.write") return SaveWrite;
    if (name == "vehicle.read") return VehicleRead;
    if (name == "vehicle.write") return VehicleWrite;
    if (name == "assets.read") return AssetsRead;
    if (name == "assets.write") return AssetsWrite;
    if (name == "entity.write") return EntityWrite;
    if (name == "player.write") return PlayerWrite;
    if (name == "physics.write") return PhysicsWrite;
    if (name == "render.read") return RenderRead;
    if (name == "render.write") return RenderWrite;
    return 0;
}
}
