#pragma once
// The user's installed copy (installations/sly4, written by the launcher's installer: install/), asset version 3
// (notes/FORMATS.md): installation.json, data/ (the shared install reader ape-common/install_pack.h over index.hpi and
// its packs) and the Bink movies. Loose files read in their original bytes (XMB in its installed little-endian form),
// cooked levels as their native chunk trees (ape-common/install_cooked.h). Every read is bounded.

#include "cooked_havok.h"
#include "private_ps3_manifest.h"
#include "install.h"
#include "xmbl.h"

#include "install_cooked.h"
#include "install_pack.h"
#include "xmb.h"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cane::sly4 {

constexpr uint64_t maxXmbSize = 2 * 1024 * 1024;
constexpr uint64_t maxGuiResourceSize = 16 * 1024 * 1024;

inline nlohmann::json readInstallationManifest(const fs::path& root) {
    const auto path = paths::ioPath(safeAssetPath(root, "installation.json"));
    if (!fs::is_regular_file(path))
        throw std::runtime_error("Missing installation.json in the installation directory.");
    auto manifest = readJson(path);
    if (!cane::manifestCurrent(manifest, GameId::Sly4)) {
        if (manifestUpgradable(manifest))
            throw std::runtime_error("The Sly 4 assets are from an older version of SafeHouse: the launcher updates them "
                                     "(or run cane-extractor --game sly4 --output " + utf8(root) + ").");
        throw std::runtime_error("Assets need reinstalling with this version of SafeHouse.");
    }
    return manifest;
}

// the mounted installation
class Assets {
public:
    explicit Assets(const fs::path& root) : m_root(root), m_manifest(readInstallationManifest(root)) {
        std::string why;
        if (!m_pack.Mount(paths::ioPath(safeAssetPath(root, "data")), &why)) throw std::runtime_error("Sly 4 assets: " + why);
        if (!m_manifest.contains("archive_members") || m_manifest.at("archive_members") != m_pack.FileCount())
            throw std::runtime_error("The installed index does not match the installation manifest.");
    }
    Assets(const Assets&) = delete;
    Assets& operator=(const Assets&) = delete;

    const fs::path& root() const { return m_root; }
    const nlohmann::json& manifest() const { return m_manifest; }
    const ape::InstallPack& pack() const { return m_pack; }
    size_t fileCount() const { return m_pack.FileCount(); }
    bool contains(std::string_view path) const { return m_pack.Find(path) != nullptr; }

    // a loose file's stored form (codec: Raw, or Xmb = XMBL); nullopt when there is no such file
    std::optional<hp::Bytes> tryReadStored(std::string_view path, uint64_t limit, ape::BlobCodec* codec = nullptr) const {
        const auto* file = m_pack.Find(path);
        if (!file) return std::nullopt;
        if (file->kind != 0) throw std::runtime_error("Not a loose archive file: " + std::string(path));
        if (file->originalSize > limit) throw std::runtime_error("Archive member exceeds its size limit: " + std::string(path));
        if (codec) *codec = ape::BlobCodec(m_pack.BlobAt(file->first).codec);
        return m_pack.ReadBlob(file->first);
    }
    // a loose file's original bytes; nullopt when there is no such file
    std::optional<hp::Bytes> tryRead(std::string_view path, uint64_t limit) const {
        ape::BlobCodec codec{};
        auto bytes = tryReadStored(path, limit, &codec);
        if (!bytes) return bytes;
        if (codec == ape::BlobCodec::Xmb) return hp::XmbDoc::toBigEndian(*bytes);
        if (codec != ape::BlobCodec::Raw) throw std::runtime_error("Unsupported stored form for " + std::string(path));
        return bytes;
    }
    std::shared_ptr<const ape::CookedTree> openCooked(std::string_view path) const {
        auto tree = m_pack.OpenCooked(path);
        if (!tree) throw std::runtime_error("Missing cooked archive member: " + std::string(path));
        if (tree->OriginalSize() > maxCookedLevelSize)
            throw std::runtime_error("Cooked level exceeds its size limit: " + std::string(path));
        return tree;
    }

private:
    fs::path m_root;
    nlohmann::json m_manifest;
    ape::InstallPack m_pack;
};

// archive members and documents (XMB in the runtime's little-endian form)
std::vector<uint8_t> readMember(const Assets& assets, const std::string& path, uint64_t limit);
ape::XmblDocument readXmb(std::vector<uint8_t> bytes, const std::string& path);
ape::XmblDocument readXmb(const Assets& assets, const std::string& path);
// a loose installed file listed in the manifest (MOVIES/SANZARUSPLASH.BIK ...), its size checked against it
fs::path installedFile(const fs::path& root, const nlohmann::json& manifest, const std::string& path);

// a cooked level as the runtime reads it: native leaves, external textures / mesh buffers fetched from the packs while
// agl uploads them (the tree stays alive with the level), the scene table (SLY4_SCENE_WALK=1: the chunk walk, for
// comparisons), the resource groups, and the animations counted (a leaf a codec could not convert is converted here)
inline hp::Cooked readCookedLevel(const Assets& assets, const std::string& member, HavokStats* havok = nullptr) {
    auto tree = assets.openCooked(member);
    hp::Cooked cooked = ape::NativeCooked(*tree);
    if (!std::getenv("SLY4_SCENE_WALK")) cooked.sceneTable = tree->SceneTable();
    cooked.fetch = [tree](const hp::CookedChunk& chunk) { return tree->LeafData(chunk.node); };
    cooked.collectResources();
    const auto stats = convertCookedHavok(cooked);
    if (havok) *havok = stats;
    return cooked;
}

}  // namespace cane::sly4
