// The fenced Havok interfaces, empty until the physics / animation work fills them (middleware/physics.h).
#include "physics.h"

namespace phys {
WorldId PhysWorld_Create(const char*) { return 0; }
void PhysWorld_Destroy(WorldId) {}
bool PhysWorld_AddPackfile(WorldId, const void*, size_t) { return false; }
void PhysWorld_Step(WorldId, float) {}
BodyId PhysBody_Find(WorldId, uint32_t) { return 0; }
void PhysBody_GetTransform(BodyId, float pos[3], float rot[4]) {
    pos[0] = pos[1] = pos[2] = 0;
    rot[0] = rot[1] = rot[2] = 0, rot[3] = 1;
}
void PhysBody_SetVelocity(BodyId, const float[3]) {}
} // namespace phys

namespace anim {
SkeletonId Anim_LoadSkeleton(const void*, size_t) { return 0; }
ClipId Anim_LoadClip(const void*, size_t) { return 0; }
void Anim_Sample(ClipId, float, SkeletonId, float*) {}
} // namespace anim
