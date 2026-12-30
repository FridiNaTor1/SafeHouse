#pragma once
#include <cstdlib>
#include <filesystem>
#include <optional>

namespace slyforge {
// An environment variable as a path: Windows keeps these in UTF-16, the others in bytes.
inline std::optional<std::filesystem::path> envPath(const char* name)
{
#ifdef _WIN32
    const auto* value = _wgetenv(std::filesystem::path(name).c_str());
#else
    const auto* value = std::getenv(name);
#endif
    if (!value) return std::nullopt;
    return std::filesystem::path(value);
}
} // namespace slyforge
