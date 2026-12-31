#pragma once

#ifdef SLY_RUNTIME_BEHAVIOR
#include <array>
#include <glm/glm.hpp>

struct ALO;
struct ALOPAIR;
struct SW;
struct LO;

namespace sly3::occupant
{
// Capture the final displayed pose before RestoreDriver rebuilds the native
// skeleton. An unrecognised rig always keeps the normal animated exit.
void Release(SW* world, ALO* actor, const std::array<ALOPAIR*, 4>& limbs,
             glm::vec3 offset, glm::vec2 travel, glm::vec2 outward, glm::vec2 carry);
void Clear();
ALO* Player(const SW* world);
void BeforeStep(SW* world);
bool Draw(SW* world);
}
#endif
