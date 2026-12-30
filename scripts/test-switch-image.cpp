// Host regression for platform/switch/image_storage.h. No game files or devkit required.
// c++ -std=c++20 -Iplatform -ILibraries/include scripts/test-switch-image.cpp -o test-switch-image
#include "switch/image_storage.h"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using CaneSwitch::ImageStorage::Installed;
using CaneSwitch::ImageStorage::OpenCopy;

static void Require(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(message);
}

struct Temp
{
    fs::path root = fs::temp_directory_path() /
        ("safehouse-switch-image-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Temp() { Require(fs::create_directory(root), "test directory"); }
    ~Temp() { std::error_code ec; fs::remove_all(root, ec); }
};

static void Write(const fs::path& path, const std::string& data)
{
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), std::streamsize(data.size()));
    out.close();
    Require(bool(out), "write fixture");
}

static void CheckSize(const fs::path& file, uint64_t size, bool large)
{
    fs::remove(file);
    int creates = 0;
    std::fstream copy;
    Require(OpenCopy(copy, file, size, [&](const fs::path& path, uint64_t bytes) {
        Require(path == file && bytes == size, "lost size or incorrect logical name");
        ++creates;
        Write(file, "......END"); // A short sentinel instead of allocating 4 GiB.
        return true;
    }), "open copy");
    Require(creates == int(large), "wrong storage policy");
    copy.write("COPY", 4);
    copy.close();
    Require(bool(copy), "close copy");
    std::ifstream in(file, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    Require(contents == (large ? "COPY..END" : "COPY"), "preallocated file truncated or appended");
}

int main()
{
    try
    {
        Temp dir;
        const auto game = cane::GameId::Sly3;
        const auto* install = cane::discImageInstall(game);
        Require(install && install->variantCount >= 3, "missing retail variants");
        const auto image = dir.root / install->imageName;
        using CaneSwitch::ImageStorage::SourceInInstallTree;
        using CaneSwitch::ImageStorage::Sly3DataPath;
        const fs::path data = "sdmc:/switch/SafeHouse/sly3";
        Require(SourceInInstallTree(data / "disc.iso", data), "source would replace itself");
        Require(SourceInInstallTree(data / "../SLY3.PARTIAL/game.iso.00", data), "source in staging");
        Require(SourceInInstallTree(data / "folder/game.chd", data), "source under installation");
        Require(!SourceInInstallTree(data / "../sly3-copy/game.iso", data), "sibling rejected");
        Require(!SourceInInstallTree("ums0:/switch/SafeHouse/sly3/game.iso", data), "USB source rejected");
        CheckSize(image, (uint64_t{1} << 32) - 1, false);
        CheckSize(image, uint64_t{1} << 32, true);
        for (size_t i = 0; i < install->variantCount; ++i)
        {
            const auto& variant = install->variants[i];
            const bool pal = std::string(variant.bootFile) == "SCES_534.09";
            CheckSize(image, uint64_t(variant.volumeBlocks) * cane::kIsoSector, pal);
        }
        fs::remove(image);
        std::fstream failed;
        Require(!OpenCopy(failed, image, uint64_t{1} << 32, [](const fs::path&, uint64_t) { return false; }) &&
                !fs::exists(image), "large-file failure fell back to a normal file");
        const auto manifest = dir.root / "installation.json";
        const auto& pal = cane::sly3Variants[1];
        cane::json meta = {{"game", "sly3"}, {"schema", 1}, {"asset_version", cane::sly3DiscImageAssetVersion},
                           {"disc_sha1", pal.executableSha1}, {"image", {{"size", 5}}}};
        Write(manifest, meta.dump());
        Write(image, "1234");
        Require(!Installed(game, dir.root), "truncated image accepted");
        Write(image, "12345");
        Require(Installed(game, dir.root), "image install rejected");
        Require(Sly3DataPath(dir.root) == image, "missing ISO path");
        Write(dir.root / "extraction_manifest.json", "old");
        Require(Sly3DataPath(dir.root) == image, "stale extraction manifest masked disc.iso");
        fs::remove(dir.root / "extraction_manifest.json");
        fs::remove(image);
        meta.erase("image");
        meta["asset_version"] = cane::sly3AssetVersion;
        meta["layout"] = "files";
        Write(manifest, meta.dump());
        Require(!Installed(game, dir.root), "bare installation manifest accepted");
        Write(dir.root / "extraction_manifest.json", "{\"game\":\"sly3\",\"format\":\"sly3-files\"}");
        fs::create_directory(dir.root / "Worlds");
        Write(dir.root / "Worlds" / "entry", "sample");
        Require(!Installed(game, dir.root), "missing executable accepted");
        Write(dir.root / pal.bootFile, "fixture");
        Require(Installed(game, dir.root), "PC layout not detected");
        Require(Sly3DataPath(dir.root) == dir.root, "missing converted path");
        Write(image, "old");
        Require(Sly3DataPath(dir.root) == dir.root, "stale disc.iso masked PC conversion");
        meta["disc_sha1"] = "unknown";
        Write(manifest, meta.dump());
        Require(!Installed(game, dir.root), "unknown disc accepted");
        std::cout << "Switch image layout checks passed\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
