#pragma once
#include <span>
#include <string_view>

namespace cane::sly3mods {
struct ShaderFile {
    std::string_view profile;
    const char* name;
    std::span<const unsigned char> bytes;
};
std::span<const unsigned char> bundledShaderEngine();
std::span<const ShaderFile> bundledShaderFiles();
} // namespace cane::sly3mods
