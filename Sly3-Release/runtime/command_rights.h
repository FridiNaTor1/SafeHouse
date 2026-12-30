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
    LevelWrite = 1u << 17,
    MeshWrite = 1u << 18,
    TerrainWrite = 1u << 19,
    AnimationRead = 1u << 20,
    AnimationWrite = 1u << 21,
    MaterialRead = 1u << 22,
    MaterialWrite = 1u << 23,
    EffectsWrite = 1u << 24,
    InteractionWrite = 1u << 25,
    GameplayWrite = 1u << 26,
    AiWrite = 1u << 27,
    MissionWrite = 1u << 28,
    AudioWrite = 1u << 29,
    DialogueWrite = 1u << 30,
    CinematicWrite = 1u << 31,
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
    if (name == "level.write") return LevelWrite;
    if (name == "mesh.write") return MeshWrite;
    if (name == "terrain.write") return TerrainWrite;
    if (name == "animation.read") return AnimationRead;
    if (name == "animation.write") return AnimationWrite;
    if (name == "render.material.read") return MaterialRead;
    if (name == "render.material.write") return MaterialWrite;
    if (name == "effects.write") return EffectsWrite;
    if (name == "interaction.write") return InteractionWrite;
    if (name == "gameplay.write") return GameplayWrite;
    if (name == "ai.write") return AiWrite;
    if (name == "mission.write") return MissionWrite;
    if (name == "audio.write") return AudioWrite;
    if (name == "dialogue.write") return DialogueWrite;
    if (name == "cinematic.write") return CinematicWrite;
    return 0;
}
}
