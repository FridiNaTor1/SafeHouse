#pragma once
#include <glm/vec3.hpp>
struct LO;
struct ALO;

namespace debug_encounters {
enum class Weapon { Plane, Car, Firework };
// Callers only queue fire. Create/start objects on the game thread after updates.
void fire(ALO* owner, Weapon weapon, glm::vec3 direction, int count = 1);
void blast(ALO* source, glm::vec3 center, float radius);
glm::vec3 clipFlight(glm::vec3 position, glm::vec3 wing, glm::vec3 velocity, float dt);
glm::vec3 rideAim(ALO* owner, glm::vec3 forward, Weapon weapon);
}
