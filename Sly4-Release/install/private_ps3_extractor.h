#pragma once

#include "cooked_havok.h"
#include "private_ps3_archive.h"
#include "../File Extractor/hackpack/hp_install.h"
#include "../File Extractor/trophy_pack.h"
#include "private_ps3_manifest.h"
#include "../ape-common/param_sfo.h"
#include "../platform/install.h"
#include "../platform/ps3disc.h"

#include <iostream>
#include <limits>

namespace cane::sly4 {

// Map a logical ISO file to the sectors that hold it, in directory-record order.
class IsoFile final : public hp::Source {
public:
    IsoFile(hp::SourcePtr image, const ps3::Disc::File& file) : m_image(std::move(image)), m_size(file.size) {
        uint64_t start = 0;
        for (const auto& extent : file.extents) {
            const uint64_t at = extent.lba * 2048;
            if (!extent.size || at > m_image->size() || extent.size > m_image->size() - at ||
                extent.size > m_size - start)
                throw std::runtime_error("Invalid or truncated disc extent for " + file.path);
            m_extents.push_back({start, at, extent.size});
            start += extent.size;
        }
        if (start != m_size) throw std::runtime_error("Incomplete disc extents for " + file.path);
    }
    uint64_t size() const override { return m_size; }

    void read(uint64_t offset, void* buffer, size_t length) const override {
        if (offset > m_size || length > m_size - offset) throw std::runtime_error("Read past the end of an ISO file");
        if (!length) return;
        auto extent = std::upper_bound(m_extents.begin(), m_extents.end(), offset,
                                       [](uint64_t value, const Extent& entry) { return value < entry.start; });
        --extent;
        auto* out = static_cast<uint8_t*>(buffer);
        while (length) {
            const uint64_t relative = offset - extent->start;
            const size_t count = size_t(std::min<uint64_t>(length, extent->size - relative));
            m_image->read(extent->at + relative, out, count);
            offset += count;
            out += count;
            length -= count;
            ++extent;
        }
    }

private:
    struct Extent { uint64_t start, at, size; };
    hp::SourcePtr m_image;
    uint64_t m_size;
    std::vector<Extent> m_extents;
};

class RetailSource {
public:
    explicit RetailSource(const fs::path& path) {
        if (!fs::is_directory(path)) {
            if (ps3::detail::upper(utf8(path.extension())) != ".ISO")
                throw std::runtime_error("Choose a decrypted PS3 ISO or a game folder containing PARAM.SFO and USRDIR.");
            m_image = std::make_shared<hp::FileSource>(path);
        } else if (!fs::is_directory(path / "USRDIR")) {
            throw std::runtime_error("Choose the game folder containing PARAM.SFO and USRDIR.");
        }
        std::string error;
        if (!m_disc.open(path, error, 3)) throw std::runtime_error("Unknown or unsupported game source. " + error);

        const auto* param = m_disc.find("../PARAM.SFO");
        if (!param || param->size > 65536) throw std::runtime_error("Missing or invalid PARAM.SFO.");
        const auto metadata = hp::parseSfo(open(*param)->readAll());
        const auto id = metadata.find("TITLE_ID");
        if (id == metadata.end() || id->second != titleId)
            throw std::runtime_error("This source must contain the USA PS3 release (BCUS98247).");

        const auto* archive = m_disc.find(std::string(archivePath));
        if (!archive) throw std::runtime_error("This source has no USRDIR/SLY4.PSARC. Choose the full game data folder.");
        m_archive = open(*archive);
    }

    bool isIso() const { return bool(m_image); }
    const std::map<std::string, ps3::Disc::File>& files() const { return m_disc.files(); }

    hp::SourcePtr open(const ps3::Disc::File& file) const {
        if (m_image) return std::make_shared<IsoFile>(m_image, file);
        auto source = std::make_shared<hp::FileSource>(file.local);
        if (source->size() != file.size) throw std::runtime_error("Source changed while reading " + file.path);
        return source;
    }

    hp::Psarc archive() const { return openArchive(m_archive); }

private:
    ps3::Disc m_disc;
    hp::SourcePtr m_image, m_archive;
};

inline int dump(const fs::path& path) {
    const RetailSource source(path);
    const auto archive = source.archive();
    const auto& entries = archive.entries();
    const auto emit = [](const json& event) { std::cout << event.dump(-1, ' ', false, json::error_handler_t::replace) << '\n'; };
    emit({{"title_id", titleId}, {"source", source.isIso() ? "iso" : "folder"}, {"version", archive.version()},
          {"compression", archive.compression()}, {"members", entries.size() - 1}});
    for (size_t i = 1; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        emit({{"path", entry.name}, {"offset", entry.offset}, {"size", entry.size}});
    }
    return 0;
}

using Progress = std::function<void(const std::string&, size_t, size_t, const std::string&)>;

// The archive into our install format (asset version 3, notes/FORMATS.md "Install format"): every member read once,
// converted to its native form (codecs 1-8: XMBL, HTEX, HVTX, HIDX, HEDG, native Havok, the levels' scene tables),
// de-duplicated by content across the 87 cooked levels and the loose files (shared.hpk: what two or more levels use),
// LZ4-compressed where that saves space, and checked: every original file is rebuilt bit-exactly from the packs
// before the manifest is written.
inline constexpr int compressLevel = 9;   // LZ4HC (the runtime decompresses at several GB/s)

struct ConvertedArchive {
    hp::InstallReport report;
    size_t members = 0;
};

inline ConvertedArchive convertArchive(const hp::Psarc& archive, const fs::path& directory, const Progress& progress) {
    for (size_t i = 1; i < archive.entries().size(); ++i) {
        const auto& entry = archive.entries()[i];
        if (isCookedLevel(entry.name) && entry.size > maxCookedLevelSize)
            throw std::runtime_error("Cooked level exceeds the installer size limit: " + entry.name);
    }
    hp::InstallerOptions options;
    options.compressLevel = compressLevel;
    options.isCooked = [](const std::string& name) { return isCookedLevel(name); };
    hp::Installer installer(archive, directory, [&](const std::string& stage, size_t done, size_t total, const std::string& item) {
        if (stage == "unpack" && done % 64 && done + 1 != total) return;
        progress(stage == "unpack" ? "convert" : stage, done, total, item);
    }, options);
    ConvertedArchive out;
    out.report = installer.run();
    out.members = archive.entries().size() - 1;
    const size_t bad = hp::checkInstall(directory, nullptr, [&](size_t done, size_t total, const std::string& item) {
        if (done % 256 == 0 || done == total) progress("verify", done, total, item);
    }, 4);
    if (bad) throw std::runtime_error("The installation did not verify (" + std::to_string(bad) + " files differ from the archive).");
    return out;
}

inline json inventoryJson(const ConvertedArchive& converted) {
    const auto& r = converted.report;
    json codecs = json::object();
    for (const auto& [k, v] : r.codecs) codecs[k] = {{"blobs", v.first}, {"original_bytes", v.second}};
    json fallbacks = json::object();
    for (const auto& [k, v] : r.fallbacks) fallbacks[k] = v;
    json havokKept = json::object();
    for (const auto& [k, v] : r.havokKept) havokKept[k.empty() ? "(loose)" : k] = v;
    return {{"files", r.files}, {"cooked_levels", r.cookedLevels}, {"blobs", r.blobs}, {"shared_blobs", r.sharedBlobs},
            {"compressed_blobs", r.compressedBlobs}, {"nodes", r.nodes}, {"original_bytes", r.originalBytes},
            {"unique_bytes", r.uniqueBytes}, {"stored_bytes", r.storedBytes}, {"codecs", codecs},
            {"codec_fallbacks", fallbacks}, {"havok_not_native", havokKept}};
}

// the manifest's "files": every file under data/ (packs and index) and the movies, with SHA-256s
inline json packFiles(const fs::path& directory, json movies, const Progress& progress) {
    std::vector<fs::path> list;
    for (auto& e : fs::recursive_directory_iterator(directory / "data"))
        if (e.is_regular_file()) list.push_back(e.path());
    std::sort(list.begin(), list.end());
    json files = json::array();
    size_t n = 0;
    for (const auto& f : list) {
        const std::string rel = utf8(fs::relative(f, directory));
        files.push_back({{"path", rel}, {"size", fs::file_size(f)}, {"sha256", hashFile(f)}});
        progress("hash", ++n, list.size(), rel);
    }
    for (auto& m : movies) files.push_back(std::move(m));
    return files;
}

inline void writeManifest(const fs::path& directory, const std::string& source, const ConvertedArchive& converted, json files,
                          std::optional<int> upgradedFrom, const json& trophies = {}) {
    json manifest = {{"schema", 1},
                     {"game", "sly4"},
                     {"asset_version", assetVersion},
                     {"format", installFormat},
                     {"serial", titleId},
                     {"source", source},
                     {"archive_members", converted.members},
                     {"inventory", inventoryJson(converted)},
                     {"files", std::move(files)}};
    if (upgradedFrom) manifest["upgraded_from"] = *upgradedFrom;
    if (trophies.is_object()) manifest["trophies"] = trophies;
    writeJson(directory / "installation.json", manifest);
}

// The trophy set (NPWR03581_00, docs/TROPHIES.md): the disc's PS3_GAME/TROPDIR/<NP>/TROPHY.TRP, else RPCS3's installed
// copy (dev_hdd0/home/<user>/trophy/<NP>). Optional: an install without it plays the same (the list shows ids only).
inline constexpr const char* trophySet = "NPWR03581_00";
inline std::optional<trophypack::Pack> findTrophies(const RetailSource* source) {
    if (source) {
        const auto& files = source->files();
        if (auto it = files.find(std::string("../TROPDIR/") + trophySet + "/TROPHY.TRP"); it != files.end() && it->second.size < (64u << 20)) {
            try {
                const auto data = source->open(it->second)->readAll();
                return trophypack::readTrp(trophypack::Bytes(data.begin(), data.end()), "PS3_GAME/TROPDIR/" + std::string(trophySet) + "/TROPHY.TRP");
            } catch (const std::exception& e) {
                std::cerr << "The disc's trophy set could not be read: " << e.what() << '\n';
            }
        }
    }
    return trophypack::findInRpcs3(hp::rpcs3Dev0Candidates(), {}, trophySet);
}
// cane-extractor --game sly4 --output INSTALL --add-trophies [--source ISO]: the trophy set into an existing install
// (the launcher runs it before Play when an install has none)
inline int addTrophies(const fs::path& output, const fs::path& path) {
    const json manifest = readJson(output / "installation.json");
    if (manifest.value("game", std::string{}) != "sly4") throw std::runtime_error("Not a Sly 4 installation: " + utf8(output));
    std::optional<RetailSource> source;
    if (!path.empty()) source.emplace(path);
    const auto pack = findTrophies(source ? &*source : nullptr);
    if (!pack) throw std::runtime_error("No trophy set for Sly 4 was found: give the disc image with --source.");
    const auto summary = trophypack::addToInstall(output, *pack, trophySet);
    std::cout << "Added " << summary.value("count", 0) << " trophies to " << utf8(output) << " (" << pack->origin << ")\n";
    return 0;
}

inline void reportSizes(const ConvertedArchive& converted, uint64_t archiveBytes) {
    const auto& r = converted.report;
    std::cout << r.files << " files (" << r.cookedLevels << " cooked levels): " << (r.originalBytes >> 20) << " MiB of members ("
              << (archiveBytes >> 20) << " MiB archive), " << (r.uniqueBytes >> 20) << " MiB distinct, " << (r.storedBytes >> 20)
              << " MiB installed\n";
}

// An install from asset version 1 or 2 (the disc's SLY4.PSARC copied): converted from that archive into a staging
// folder beside it (the movies hard-linked, or copied where links fail), checked, then swapped in; the old archive goes
// with the previous folder. An interrupted upgrade leaves the old install as it was.
inline bool upgrade(const fs::path& output, const Progress& progress) {
    const fs::path target = fs::weakly_canonical(fs::absolute(output));
    json old;
    try {
        old = readJson(target / "installation.json");
    } catch (...) {
        return false;
    }
    if (!manifestUpgradable(old)) return false;
    const int from = old.at("asset_version").get<int>();
    std::cout << "Upgrading the Sly 4 installation in place (asset version " << from << " -> " << assetVersion << ")\n";
    progress("upgrade", 0, 1, "asset version " + std::to_string(from) + " -> " + std::to_string(assetVersion));
    InstallationTransaction transaction(target);
    const fs::path directory = transaction.directory();
    // the archive and movies the old manifest lists must be there and intact (a damaged install is reinstalled)
    json movies = json::array();
    uint64_t archiveBytes = 0;
    for (const auto& entry : old.at("files")) {
        const std::string name = entry.at("path").get<std::string>();
        if (name.starts_with("ANIMATIONS/")) continue;   // (asset version 2's overlays: the packs replace them)
        const fs::path file = safeAssetPath(target, name);
        if (!fs::is_regular_file(paths::ioPath(file)) || fs::file_size(paths::ioPath(file)) != entry.at("size").get<uint64_t>())
            throw std::runtime_error("The old installation is incomplete (" + name + "): install Sly 4 again from the disc.");
        if (name == archivePath) {
            progress("check", 0, 1, name);
            if (hashFile(file) != entry.at("sha256").get<std::string>())
                throw std::runtime_error("The old installation's archive is damaged: install Sly 4 again from the disc.");
            archiveBytes = entry.at("size").get<uint64_t>();
            continue;
        }
        if (!name.starts_with("MOVIES/")) continue;
        const fs::path destination = paths::ioPath(safeAssetPath(directory, name));
        fs::create_directories(destination.parent_path());
        std::error_code ec;
        fs::create_hard_link(paths::ioPath(file), destination, ec);
        if (ec) fs::copy_file(paths::ioPath(file), destination, fs::copy_options::overwrite_existing);
        movies.push_back(entry);
    }
    const auto staged = openArchive(std::make_shared<hp::FileSource>(paths::ioPath(safeAssetPath(target, std::string(archivePath)))));
    if (fs::space(directory).available < archiveBytes)
        throw std::runtime_error("Free up disk space for the Sly 4 upgrade (it needs about as much as the old archive while it runs).");
    const auto converted = convertArchive(staged, directory, progress);
    writeManifest(directory, old.value("source", std::string("upgrade")), converted, packFiles(directory, std::move(movies), progress), from);
    transaction.commit();
    reportSizes(converted, archiveBytes);
    progress("assets-installed", 1, 1, "");
    std::cout << "Upgraded Sly Cooper: Thieves in Time assets in " << utf8(target) << '\n';
    return true;
}

inline void install(const fs::path& path, const fs::path& output, bool validateOnly, const Progress& progress,
                    bool reinstall = false) {
    if (!validateOnly && !reinstall && !output.empty() && fs::is_regular_file(output / "installation.json") && upgrade(output, progress))
        return;
    if (path.empty()) throw std::runtime_error("Specify a PS3 ISO or game folder with --source.");
    const RetailSource source(path);
    const auto archive = source.archive();
    if (validateOnly) {
        std::cout << "Validated " << titleId << " with " << archive.entries().size() - 1 << " PSARC members.\n";
        return;
    }
    if (output.empty()) throw std::runtime_error("Specify an installation directory with --output.");

    const fs::path target = fs::weakly_canonical(fs::absolute(output));
    const auto checkSource = [&](const fs::path& input) {
        const auto canonical = fs::canonical(input);
        for (const char* suffix : {"", ".staging", ".previous", ".lock"}) {
            fs::path destination = target;
            destination += suffix;
            const auto mismatch = std::mismatch(destination.begin(), destination.end(), canonical.begin(), canonical.end());
            if (mismatch.first == destination.end()) throw std::runtime_error("The source is inside the installation directory.");
        }
    };
    checkSource(path);
    if (!source.isIso()) {
        const auto input = fs::canonical(path);
        const auto mismatch = std::mismatch(input.begin(), input.end(), target.begin(), target.end());
        if (mismatch.first == input.end()) throw std::runtime_error("The installation directory is inside the source folder.");
    }
    const auto checkTarget = [&] {
        if (!fs::exists(target) || (fs::is_directory(target) && fs::is_empty(target))) return;
        if (!fs::is_regular_file(target / "installation.json") ||
            readJson(target / "installation.json").value("game", std::string{}) != "sly4")
            throw std::runtime_error("Choose an empty directory or an existing Sly 4 installation.");
    };
    checkTarget();

    std::vector<const ps3::Disc::File*> movies;
    for (const auto& [name, file] : source.files()) {
        if (name.starts_with("MOVIES/") && name.ends_with(".BIK")) movies.push_back(&file);
    }
    const auto* archiveFile = &source.files().at(std::string(archivePath));
    if (!archiveFile->local.empty()) checkSource(archiveFile->local);
    uint64_t total = 0;
    for (const auto* asset : movies) {
        if (asset->path.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_-.") != std::string::npos)
            throw std::runtime_error("Unexpected characters in an asset path.");
        if (!asset->local.empty()) checkSource(asset->local);
        if (asset->size > std::numeric_limits<uint64_t>::max() - total)
            throw std::runtime_error("Invalid total size for the installation.");
        total += asset->size;
    }

    InstallationTransaction transaction(target);
    checkTarget(); // A previous installation may have been recovered after taking the lock.
    const auto directory = transaction.directory();
    // (the packs come to about two thirds of the archive: room for the archive's size covers them with the movies)
    if (fs::space(directory).available < total + archiveFile->size)
        throw std::runtime_error("Free up disk space for the Sly 4 installation.");
    // the archive straight from the source (no copy): converted, de-duplicated and checked
    const auto converted = convertArchive(archive, directory, progress);
    json files = json::array();
    std::vector<uint8_t> buffer(4u << 20);
    uint64_t done = 0;
    constexpr uint64_t MiB = 1u << 20;
    const size_t totalMiB = size_t(total / MiB + (total % MiB != 0));
    for (const auto* asset : movies) {
        const auto outputFile = paths::ioPath(safeAssetPath(directory, asset->path));
        fs::create_directories(outputFile.parent_path());
        std::ofstream out(outputFile, std::ios::binary);
        if (!out) throw std::runtime_error("Cannot write " + asset->path);
        const auto in = source.open(*asset);
        Sha256 hash;
        for (uint64_t offset = 0; offset < asset->size;) {
            const size_t count = size_t(std::min<uint64_t>(buffer.size(), asset->size - offset));
            in->read(offset, buffer.data(), count);
            out.write(reinterpret_cast<const char*>(buffer.data()), count);
            if (!out) throw std::runtime_error("Cannot write " + asset->path);
            hash.update(buffer.data(), count);
            offset += count;
            done += count;
            progress("copy-assets", size_t(done / MiB), totalMiB, asset->path);
        }
        out.close();
        if (!out) throw std::runtime_error("Cannot finish writing " + asset->path);
        files.push_back({{"path", asset->path}, {"size", asset->size}, {"sha256", hash.hex()}});
    }
    json allFiles = packFiles(directory, std::move(files), progress);
    json trophies;
    if (const auto pack = findTrophies(&source)) {
        try {
            auto [summary, trophyFiles] = trophypack::writeInto(directory, *pack, trophySet);
            for (auto& f : trophyFiles) allFiles.push_back(f);
            trophies = summary;
            std::cout << "Trophies: " << summary.value("count", 0) << " (" << pack->origin << ")\n";
        } catch (const std::exception& e) {
            std::cerr << "The trophy set could not be installed: " << e.what() << '\n';
        }
    }
    writeManifest(directory, source.isIso() ? "iso" : "folder", converted, std::move(allFiles), std::nullopt, trophies);
    transaction.commit();
    reportSizes(converted, archiveFile->size);
    progress("assets-installed", 1, 1, "");
    std::cout << "Installed Sly Cooper: Thieves in Time assets into " << utf8(target) << '\n';
}

} // namespace cane::sly4
