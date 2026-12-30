#pragma once

#include <memory>
#include "../../tools/SlyForgeSDK/guest/include/sly/atlas.h"
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/mat3x3.hpp>
#include <cmath>

struct SCENE;
struct ALO;
struct SW;

namespace slyforge::commands::atlasApi {
namespace harbour { struct Models; }
using HarbourArt = std::shared_ptr<const harbour::Models>;

// Renderer hooks for an isolated tile. The same SCENE address identifies
// the upload until release, even if its entries were copied for a draw.
void BuildAtlasSceneGpu(SCENE& scene);
void ReleaseAtlasSceneGpu(SCENE& scene);
bool holdPose(SW* world, ALO* ship, ALO* skipper);
glm::vec3 mooredWheel(glm::vec3 centre,glm::vec2 outward);

inline glm::mat3 islandBasis(const sly::atlas::Harbour* design) {
    if (!design || !design->yawDegrees) return glm::mat3(1.f);
    const float t=design->yawDegrees*.017453292519943295f;
    const float c=std::cos(t),s=std::sin(t);
    return glm::mat3(c,s,0,-s,c,0,0,0,1);
}

// Ship centre in metres. The coast is inland (-out), with the ship
// lying parallel to the local shoreline along (-outY, outX).
struct DockPlacement {
    float x, y, outX, outY;
    float landing = 15.f, height = 5.f;
    const sly::atlas::Harbour* design = nullptr;
    HarbourArt art{};
    void orient(const char* code);
};

// Game thread only. The owner ends the temporary draw scope, then clears
// the tile before unloading its source world and its shader tables.
class WorldTile {
public:
    WorldTile();
    ~WorldTile();
    WorldTile(const WorldTile&) = delete;
    WorldTile& operator=(const WorldTile&) = delete;

    bool attach(SW* active, SW* source, const char* code, float dx, float dy, float dz,
                const DockPlacement* dock = nullptr);
    bool moor(SW* active, SW* source, glm::vec3 centre, glm::vec2 outward, glm::vec3 shore,
              const sly::atlas::Harbour& design,const sly::atlas::Passage& passage,const HarbourArt& art);
    bool crossing(SW* active, glm::vec3 centre, glm::vec2 outward, glm::vec3 shore);
    // The checked native floor in world centimetres, with no foot lift.
    bool shore(glm::vec3& worldCm) const;
    bool walkRoute(glm::vec3& deck,glm::vec3& crown,glm::vec3& apron) const;
    void append(SCENE& scene, bool boarding = false) const;
    void filterShore(SCENE& scene) const;
    void clear();
    unsigned meshes() const;
    unsigned colliders() const;
    // Collision triangles in world centimetres, including the dock.
    void visitFaces(void (*visit)(void*, glm::vec3, glm::vec3, glm::vec3), void* user) const;

private:
    struct State;
    std::unique_ptr<State> state;
};

} // namespace slyforge::commands::atlasApi
