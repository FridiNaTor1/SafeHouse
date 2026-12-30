#pragma once
#include <filesystem>
#include <string>

namespace cane::sly3mods {
// newlib treats a devoptab path as relative. Never prefix a process working
// directory or let a second device, a parent component or a link into a grant.
inline bool sdPath(const std::filesystem::path& path) {
    const auto text = path.generic_string();
    return text.starts_with("sdmc:/") && text.find_first_of(":\\", 5) == std::string::npos &&
           path.lexically_normal() == path;
}
} // namespace cane::sly3mods
