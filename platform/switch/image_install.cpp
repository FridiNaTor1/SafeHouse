// See image_install.h.
#include "image_install.h"
#include "../disc_image.h"
#include "image_storage.h"

#include <switch.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace CaneSwitch
{
namespace
{
namespace fs = std::filesystem;

std::string Hex(const u8* hash)
{
    char text[SHA256_HASH_SIZE * 2 + 1];
    for (size_t i = 0; i < SHA256_HASH_SIZE; ++i) std::snprintf(text + i * 2, 3, "%02x", hash[i]);
    return text;
}

// "(USA, SCUS-97464)" for the error message: the accepted releases
std::string Releases(const cane::DiscImageInstall& d)
{
    std::string text;
    for (size_t k = 0; k < d.variantCount; ++k)
        text += std::string(k ? "; " : "") + d.variants[k].region + ", " + d.variants[k].serial;
    return text.empty() ? text : " (" + text + ")";
}
}  // namespace

std::string InstallDiscImage(cane::GameId game, const std::string& isoPath, const std::string& directory, const InstallProgress& progress)
{
    const cane::DiscImageInstall* install = cane::discImageInstall(game);
    if (!install) return "This game is not installed from a whole disc image.";
    const cane::DiscImageInstall& d = *install;
    std::string error;
    const std::unique_ptr<cane::DiscImage> image = cane::DiscImage::open(isoPath, &error);
    if (!image) return error;
    if (!progress(0.0f, "Checking your ISO", fs::path(isoPath).filename().string())) return "cancelled";
    const cane::DiscReader read = image->reader();
    const cane::IsoVolume volume = cane::readIsoVolume(read);
    const uint64_t imageSize = uint64_t(volume.blocks) * cane::kIsoSector;
    const auto identity = cane::identifyDisc(read);
    const cane::DiscVariant* variant = cane::matchDiscImageVariant(d, volume, read, image->size(), identity.bootFile);
    if (!variant)
        return std::string("That disc image is damaged or not an original ") + cane::game(game).title + " disc" + Releases(d) + ".";

    // one pass: the image copied and hashed
    cane::json files = cane::json::array();
    {
        std::fstream copy;
        const fs::path path = fs::path(directory) / d.imageName;
        if (!ImageStorage::OpenCopy(copy, path, imageSize, [](const fs::path& file, uint64_t bytes) {
                // Horizon exposes the numbered parts as one normal file to the game.
                return R_SUCCEEDED(fsdevCreateFile(file.string().c_str(), size_t(bytes), FsCreateOption_BigFile));
            }))
            return "The disc image copy cannot be created on the SD card.";
        Sha256Context sha;
        sha256ContextCreate(&sha);
        std::vector<char> buffer(4u << 20);
        for (uint64_t copied = 0; copied < imageSize;)
        {
            const size_t chunk = size_t(std::min<uint64_t>(buffer.size(), imageSize - copied));
            if (!image->read(copied, buffer.data(), chunk)) return "The disc image could not be read.";
            copy.write(buffer.data(), std::streamsize(chunk));
            if (!copy) return "The disc image could not be copied (is the SD card full?).";
            sha256ContextUpdate(&sha, buffer.data(), chunk);
            copied += chunk;
            if (!progress(float(double(copied) / double(imageSize)), "Copying the disc image", d.imageName)) return "cancelled";
        }
        copy.close();
        if (!copy) return "The disc image could not be copied (is the SD card full?).";
        std::error_code ec;
        if (fs::file_size(path, ec) != imageSize || ec) return "The size of the copied disc image is incorrect.";
        u8 hash[SHA256_HASH_SIZE];
        sha256ContextGetHash(&sha, hash);
        files.push_back({{"path", d.imageName}, {"size", imageSize}, {"sha256", Hex(hash)}});
    }
    for (size_t i = 0; i < variant->systemFileCount; ++i)
    {
        const char* name = variant->systemFiles[i];
        const cane::IsoFile* file = volume.find(name);
        std::vector<uint8_t> data(file->size);
        if (!image->read(uint64_t(file->sector) * cane::kIsoSector, data.data(), data.size()))
            return std::string("The disc image's ") + name + " could not be read.";
        std::ofstream out(fs::path(directory) / name, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        out.close();
        if (!out) return std::string(name) + " could not be written.";
        u8 hash[SHA256_HASH_SIZE];
        sha256CalculateHash(hash, data.data(), data.size());
        files.push_back({{"path", name}, {"size", data.size()}, {"sha256", Hex(hash)}});
    }
    const cane::json manifest = {{"schema", 1}, {"game", cane::game(d.game).key}, {"asset_version", d.assetVersion},
                                 {"extractor_version", "0.2.0"}, {"disc", variant->bootFile}, {"serial", variant->serial},
                                 {"region", variant->region}, {"disc_sha1", variant->executableSha1}, {"iso_path", isoPath},
                                 {"image", {{"path", d.imageName}, {"size", imageSize}, {"sectors", volume.blocks}}},
                                 {"files", files}};
    std::ofstream out(fs::path(directory) / "installation.json", std::ios::trunc);
    out << manifest.dump(2) << '\n';
    out.close();
    if (!out) return "installation.json could not be written.";
    return {};
}

bool DiscImageInstalled(cane::GameId game, const std::string& directory)
{
    return ImageStorage::Installed(game, directory);
}
}  // namespace CaneSwitch
