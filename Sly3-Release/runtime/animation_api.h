#pragma once
#include "host.h"
#include <glm/glm.hpp>
#include <memory>
#include <vector>

struct SCENEGLOBSET;
struct VTXGLOB;
namespace slyforge::commands {
struct Session;

namespace animationApi {
struct Rig;
struct Binding;
unsigned boneCount(const std::shared_ptr<const Rig>&, unsigned node);
void weight(const std::shared_ptr<const Rig>&, unsigned node, unsigned primitive, unsigned vertex, VTXGLOB&);

class Store {
public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    Status prepare(Session&, uint32_t, const void*, uint32_t, uint32_t, std::vector<uint8_t>&);
    Status commit(Session&, uint32_t, const std::vector<uint8_t>&, uint64_t ticket);
    Status query(Session&, uint32_t, const void*, uint32_t, void*, uint32_t);
    void clear() { bindings.clear(); }
    void tick(Session&, float dt);
    Status seek(const Session&, uint64_t instance, float seconds, bool drive);
    bool socket(const Session&, uint64_t entity, unsigned node, glm::mat4& modelRelative) const;
    void apply(const Session&, uint64_t entity, SCENEGLOBSET&) const;
private:
    std::vector<std::shared_ptr<Binding>> bindings;
    Status change(Session&, uint32_t, const void*, uint32_t, uint64_t ticket);
};
}
}
