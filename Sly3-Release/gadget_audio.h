#pragma once

#include <filesystem>
#include <memory>
#include <string>

struct ALO;
class CSndRef;

namespace sly3
{
struct MODGADGETSOUND;

std::shared_ptr<const MODGADGETSOUND> ReadGadgetSound(const std::filesystem::path& path, std::string& error);
CSndRef PlayGadgetClip(const std::shared_ptr<const MODGADGETSOUND>& clip, ALO* owner);
}
