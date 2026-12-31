#pragma once
#include <filesystem>
#include <string>
#include <system_error>

namespace cane::sly3mods {
// newlib treats a devoptab path as relative. Never prefix a process working
// directory or let a second device, a parent component or a link into a grant.
inline bool sdPath(const std::filesystem::path& path) {
    const auto text = path.generic_string();
    return text.starts_with("sdmc:/") && text.find_first_of(":\\", 5) == std::string::npos &&
           text.find('\0') == std::string::npos && path.lexically_normal() == path;
}
// On devkitA64, canonical() first prepends the working directory to sdmc:/.
// Keep the device path intact and reject links at every step instead.
inline std::filesystem::path sdPackageFile(const std::filesystem::path& root,
                                           const std::filesystem::path& relative) {
    namespace fs = std::filesystem;
    if (!sdPath(root) || relative.empty() || relative.has_root_path()) return {};
    const auto file = root / relative;
    if (!sdPath(file) || file.lexically_relative(root) != relative) return {};
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(file, ec)) || ec) return {};
    for (auto p = file.parent_path(); !p.empty() && p != "sdmc:"; p = p.parent_path())
        if (!fs::is_directory(fs::symlink_status(p, ec)) || ec) return {};
    return file;
}
} // namespace cane::sly3mods
