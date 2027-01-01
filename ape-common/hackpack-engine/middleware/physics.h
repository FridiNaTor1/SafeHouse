#pragma once
// Havok Physics + Animation 2011.3 (EBOOT 0x5abf90-0x88f970) stays fenced: not ported. The game's call sites go
// through interfaces named for the game's use (physics and collision behavior from the original,
// matched against RPCS3; animation from the install's HKX). Nothing at boot calls them yet: the level loaders keep
// the HavokFile / AnimFile elements for them (ape/leveldef.cpp).
#include <cstddef>
#include <cstdint>

namespace phys {

using WorldId = uint32_t;
using BodyId = uint32_t;

// a level's physics world (the original builds one per level from its HVKF .hkx packfiles)
WorldId PhysWorld_Create(const char* levelName);
void PhysWorld_Destroy(WorldId w);
bool PhysWorld_AddPackfile(WorldId w, const void* hkx, size_t size);   // HVKF payload (the install's hkx codec)
void PhysWorld_Step(WorldId w, float dt);                               // the game steps at its frame dt

BodyId PhysBody_Find(WorldId w, uint32_t nameHash);
void PhysBody_GetTransform(BodyId b, float pos[3], float rot[4]);
void PhysBody_SetVelocity(BodyId b, const float vel[3]);

} // namespace phys

namespace anim {

using SkeletonId = uint32_t;
using ClipId = uint32_t;
SkeletonId Anim_LoadSkeleton(const void* hkx, size_t size);   // HKSF
ClipId Anim_LoadClip(const void* hkx, size_t size);           // HKAF (spline / quantised)
void Anim_Sample(ClipId clip, float time, SkeletonId skel, float* localPoses);

} // namespace anim

namespace edge {
// PlayStation Edge (geometry on the SPUs; zlib in the loaders). The install decodes Edge geometry (HEDG) and the
// renderer draws it, so the game's Edge calls become no-ops or renderer calls; this is where they are listed.
inline void Edge_Init() {}
} // namespace edge
