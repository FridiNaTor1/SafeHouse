#pragma once

#include <cstddef>

struct SW;
struct SCENE;
struct CAMERA;

namespace sly3 {
void UpdateModTestObjects(SW* world, float dt);
void ApplyModTestCamera(SW* world, CAMERA& camera);

class ModTestObjectsDrawScope {
    SCENE& scene;
    std::size_t initial;
public:
    ModTestObjectsDrawScope(SCENE& scene, SW* world);
    ~ModTestObjectsDrawScope();
    ModTestObjectsDrawScope(const ModTestObjectsDrawScope&) = delete;
    ModTestObjectsDrawScope& operator=(const ModTestObjectsDrawScope&) = delete;
};
}
