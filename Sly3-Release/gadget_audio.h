#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include <glm/glm.hpp>

struct ALO;
class CSndRef;

namespace sly3
{
struct MODGADGETSOUND;

std::shared_ptr<const MODGADGETSOUND> ReadGadgetSound(const std::filesystem::path& path, std::string& error);
bool FPlayGadgetSound(const std::shared_ptr<const MODGADGETSOUND>& clip, const glm::vec3& position);
CSndRef PlayGadgetClip(const std::shared_ptr<const MODGADGETSOUND>& clip, ALO* owner);
}
