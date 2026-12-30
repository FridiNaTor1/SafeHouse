#pragma once
#include <glm/vec3.hpp>
#include <filesystem>
namespace level_design {
    bool packageCandidate(const std::filesystem::path& dir);
    bool load(const std::filesystem::path& path, const char* region, bool loose = false);
    bool active();
    bool water();
    char cell(int x,int y);
    glm::vec3 spawn();
}
