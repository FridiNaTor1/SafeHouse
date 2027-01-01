#pragma once
// The engine's collision layers: hkpGroupFilter's live table (+0x34, set up by FUN_00667b88 at start), read from
// RPCS3 memory in a System Cracker stage (SYSTEMCRACKER.md); one table for the whole game (Alter Ego's bodies use the
// same layers: hp-audit3 build/ref/runs/aeD_bodies.txt). The layers the minigames' bodies take: 1 the level's and the
// COL_ files' own, 2 an entity's fixed ColPart / item body, 3 a keyframed ColPart, 6 the projectiles, 8 the player,
// 9 the Alter Ego enemies (their COL_ templates), 17 / 18 System Cracker's ship / enemies.
#include <cstdint>

namespace game {

inline constexpr uint32_t kCollisionLayers[32] = {
    0xffffffff, 0x70013371, 0x7001f759, 0x70c17775, 0x7161775f, 0x0100500b, 0x7160d7df, 0x40000c41,
    0x71d21b5f, 0x71d4df5f, 0x308002dd, 0x00000381, 0x71d8137f, 0x1000001f, 0x2000027d, 0x00000245,
    0x1001001f, 0x00000101, 0x00000201, 0x00001001, 0x00001301, 0x10000051, 0x00001359, 0x40001709,
    0x20001371, 0x00000001, 0x00000001, 0x10000001, 0x7821375f, 0x7100575f, 0xb08013df, 0x40000001,
};

}  // namespace game
