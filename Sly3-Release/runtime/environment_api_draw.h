#pragma once
#include <glm/glm.hpp>
#include <vector>

struct RENDEROPTS;
namespace slyforge::commands::environmentApi {
// Same vertex streams as the native sky fade and particle passes, GS units.
struct ScreenVertex { glm::vec2 pos; glm::vec4 rgba; float z; glm::vec2 uv; };
struct ParticleVertex { glm::vec4 clip; glm::vec2 uv; float layer, pad; glm::vec4 rgba; };
void applyFog(RENDEROPTS& options);
bool hasSky();
bool hasPost();
bool hasParticles();
void sky(const glm::mat4& worldToClip, std::vector<ScreenVertex>& out);
void post(std::vector<ScreenVertex>& out);
void particles(const glm::mat4& worldToClip, glm::vec3 camera, std::vector<ParticleVertex>& out);
}
