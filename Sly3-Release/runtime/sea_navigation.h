#pragma once

#include <glm/glm.hpp>
#include "../../tools/SlyForgeSDK/guest/include/sly/ship.h"

struct LO;
struct SW;
void UpdateTrialPatrols3(SW* world, bool release);
namespace slyforge::commands::atlasApi {
const sly::ship::Handling& handling();
struct Lookout {
    float turn{}, hold{}, speed{}, nextScan{};
    int route{-1};
    unsigned leg{};
};
bool patrolCourse(Lookout& lookout,glm::vec2 p,glm::vec2& towards);
bool patrolChase(glm::vec2 start,glm::vec2 target);
bool patrolRouteClear(glm::vec2 p);
bool patrolSpawn(glm::vec2 player, unsigned taken, glm::vec2& position,
                 glm::vec2& heading, Lookout& path);
bool clearPatrolStart(glm::vec2 p, glm::vec2 bow);
bool avoidShore(Lookout& lookout, glm::vec2 position, glm::vec2 forward, float length,
                float dt, glm::vec2& velocity, float& yaw);
// Only the owner of a reviewed v2 sea trial can steer the controlled vessel.
// Desired velocity in world centimetres/second, yaw in radians/second.
bool pilot(LO* ship, glm::vec2 p, glm::vec2 forward, float dt, glm::vec2& velocity, float& yaw);
bool disembarking(LO* ship);
}
