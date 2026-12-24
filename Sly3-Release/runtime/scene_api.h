#pragma once
#include "host.h"
#include <glm/glm.hpp>
#include <memory>
#include <vector>

struct SW;
struct SCENE;
namespace sly3 { struct MODRIGIDMODEL; }
namespace slyforge::commands {
struct Session;

namespace sceneApi {
class Store {
public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    ~Store() { clear(); }

    Status prepare(Session&, uint32_t, const void*, uint32_t, uint32_t, std::vector<uint8_t>&);
    Status commit(Session&, uint32_t, const std::vector<uint8_t>&, uint64_t ticket);
    Status query(Session&, uint32_t, const void*, uint32_t, void*, uint32_t);
    void clear();
    void tick(Session&, float dt);

    // All lookups are local to this session and the active SW serial. Callers
    // of these native helpers enforce their own command-specific permissions.
    bool owns(uint64_t entity) const;
    bool transform(uint64_t entity, glm::mat4& world) const;
    Status setTransform(uint64_t entity, const glm::mat4& world);
    Status despawn(uint64_t entity);
    uint64_t asset(uint64_t entity) const;
    std::shared_ptr<sly3::MODRIGIDMODEL> model(uint64_t entity) const;
};

class DrawScope {
public:
    DrawScope(SCENE&, SW*, glm::vec3 eye);
    ~DrawScope();
    DrawScope(const DrawScope&) = delete;
    DrawScope& operator=(const DrawScope&) = delete;
private:
    SCENE& scene;
    size_t initial;
};
}
}
