#pragma once

#include "scene.h"
#include "shd.h"

#include <filesystem>
#include <glm/gtc/quaternion.hpp>

namespace cane::editor::model { struct Scene; }

namespace sly3
{
// GLB metres with forward +Z and up +Y, to the native +X / +Z basis.
inline constexpr glm::mat4 kSlyFromGlb({0, 100, 0, 0}, {0, 0, 100, 0}, {100, 0, 0, 0}, {0, 0, 0, 1});

struct MODRIGIDMODEL
{
    struct Part { std::string name; std::size_t first, end, gltfNode; };
    struct DrawRange { std::size_t glob; uint32_t firstIndex, indexCount; };
    struct Door
    {
        std::string hinge, clipName;
        std::vector<std::string> parts;
        glm::vec3 pivot;
        glm::quat closed, open;
        float duration;
    };
    std::vector<BMP> bitmaps;
    std::vector<SHD> shaders;
    std::vector<Part> parts;
    // When GPU batches combine source primitives, Part ranges index this table instead of geometry->aglob.
    std::vector<DrawRange> sourcePrimitives;
    std::vector<Door> doors;
    std::shared_ptr<GLOBSET> geometry = std::make_shared<GLOBSET>();
    std::size_t triangles = 0;
};

std::shared_ptr<MODRIGIDMODEL> ReadVehicleModModel(const std::filesystem::path&, std::string&);
#ifdef SLY_RUNTIME_BEHAVIOR
std::shared_ptr<MODRIGIDMODEL> BuildPackageModel(cane::editor::model::Scene&);
std::shared_ptr<MODRIGIDMODEL> ReadTestObjectModel(const std::filesystem::path&);
std::shared_ptr<MODRIGIDMODEL> ReadTestObjectPreview(const std::filesystem::path&, bool ground);
#endif
}
