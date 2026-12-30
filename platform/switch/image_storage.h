#pragma once
#include "../install.h"

#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>

namespace CaneSwitch::ImageStorage
{
namespace fs = std::filesystem;

// Both trees are removed during installation. A source there would be lost,
// and deleting the source at the end could delete the newly installed image.
inline bool SourceInInstallTree(const fs::path& source, const fs::path& directory)
{
    const auto key = [](const fs::path& p) {
        std::string s = p.lexically_normal().generic_string();
        while (!s.empty() && s.back() == '/') s.pop_back();
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const auto file = key(source), root = key(directory);
    return file == root || file.starts_with(root + "/") ||
           file == root + ".partial" || file.starts_with(root + ".partial/");
}

// A stale extraction manifest must not override a current ISO installation.
// Only consult the installation manifest when both layouts are present.
inline fs::path Sly3DataPath(const fs::path& root)
{
    std::error_code ec;
    const fs::path image = root / cane::sly2ImageName;
    if (!fs::is_regular_file(image, ec)) return root;
    if (!fs::is_regular_file(root / "extraction_manifest.json", ec)) return image;
    std::ifstream in(root / "installation.json");
    if (!in) return root;
    const auto manifest = cane::json::parse(in, nullptr, false);
    return cane::manifestCurrent(manifest, cane::GameId::Sly3) &&
           manifest.at("asset_version") == cane::sly3DiscImageAssetVersion ? image : root;
}

// A split source still becomes one logical disc.iso. FAT32 cannot represent a
// regular file of 4 GiB or more. Preallocate a concatenation file in that case,
// then reopen it for writing without O_CREAT or O_TRUNC. The staging folder is empty.
template <class CreateLargeFile>
bool OpenCopy(std::fstream& stream, const fs::path& path, uint64_t bytes, CreateLargeFile createLarge)
{
    const bool large = bytes >= (uint64_t{1} << 32);
    if (large && !createLarge(path, bytes)) return false;
    stream.open(path, std::ios::binary | std::ios::out | (large ? std::ios::in : std::ios::trunc));
    return bool(stream);
}

inline bool Installed(cane::GameId game, const fs::path& root)
{
    const auto* install = cane::discImageInstall(game);
    if (!install) return false;
    std::ifstream in(root / "installation.json");
    if (!in) return false;
    const auto manifest = cane::json::parse(in, nullptr, false);
    if (!cane::manifestCurrent(manifest, game)) return false;
    std::error_code ec;
    // DiscPath and CDisc::FOpenConverted already support the PC's files.
    // Avoid loading the second large JSON tree in the launcher. The game
    // verifies its format and the original executable before opening a world.
    if (game == cane::GameId::Sly3 && manifest.at("asset_version") != cane::sly3DiscImageAssetVersion)
    {
        const auto* variant = install->variantBySha1(manifest.at("disc_sha1").get<std::string>());
        const auto nonempty = [&](const fs::path& file) {
            return fs::is_regular_file(file, ec) && fs::file_size(file, ec) > 0 && !ec;
        };
        return variant && nonempty(root / "extraction_manifest.json") && nonempty(root / variant->bootFile) &&
               fs::is_directory(root / "Worlds", ec) && !fs::is_empty(root / "Worlds", ec) && !ec;
    }
    const auto image = manifest.find("image");
    if (image == manifest.end() || !image->is_object()) return false;
    const auto size = image->find("size");
    if (size == image->end() || !size->is_number_unsigned()) return false;
    const uint64_t expected = size->get<uint64_t>();
    return expected && fs::file_size(root / install->imageName, ec) == expected && !ec;
}
}  // namespace CaneSwitch::ImageStorage
