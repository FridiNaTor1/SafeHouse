#pragma once

#if BENTLEY_AGL && BENTLEY_PHYSICS
#include <utility>
#include <vector>

#include "bphys.h"

namespace ape { class Director; class XmbNode; }

namespace game {

// The chunks spawned by the authored SpawnDebris director action.
class Debris {
public:
    static constexpr int CollisionLayer = 5;
    static constexpr uint32_t CollisionMask = 0x0100500b;

    void SetTemplate(bphys::BodyCinfo body) { m_template = std::move(body); }
    void Spawn(bphys::World& physics, ape::Director& d, const ape::XmbNode& a, const char* trace);
    void Update(bphys::World& physics, float dt);

private:
    struct Chunk {
        int entity;
        bphys::BodyId body;
        float lifetime, fade, age = 0;
    };

    bphys::BodyCinfo m_template;
    std::vector<Chunk> m_chunks;
    int m_group = 0x100;
};

}  // namespace game
#endif
