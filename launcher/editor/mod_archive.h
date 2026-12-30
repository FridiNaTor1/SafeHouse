#pragma once

#include "../../platform/mod_package.h"
#include "../../Sly3-Release/runtime/level_package.h"
#include "../../Sly3-Release/modmotion_load.h"

#include <miniz.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cane::mods {
namespace archive_detail {
namespace fs = std::filesystem;

// Shared by the installed inventory and the Shaders picker. Ignore display
// names and filenames, including those of levels with custom lighting.
inline bool shaderManifest(const nlohmann::json& meta, const char* engine) {
    if (!meta.contains("format") || meta.at("format") != kFormat ||
        !meta.contains("format_version") || !meta.at("format_version").is_number_integer() || meta.at("format_version") != 3 ||
        !meta.contains("game") || meta.at("game") != "sly3" || !meta.contains("id") || meta.at("id") != engine ||
        meta.contains("resource_pack") || !meta.contains("runtime") || !meta.contains("permissions")) return false;
    const auto& runtime = meta.at("runtime");
    const auto& rights = meta.at("permissions");
    return runtime.contains("abi") && runtime.at("abi") == "0.1" &&
           runtime.contains("entrypoint") && runtime.at("entrypoint") == "binaries/main.wasm" &&
           !runtime.contains("behavior") && rights.is_array() &&
           std::find(rights.begin(), rights.end(), "hud.write") != rights.end() &&
           std::find(rights.begin(), rights.end(), "world.read") != rights.end();
}

inline std::string asciiLower(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return text;
}

inline bool safeComponent(std::string_view part) {
    if (part.empty() || part.back() == '.' || part.back() == ' ') return false;
    for (unsigned char c : part)
        if (c <= 31 || c == 127 || std::string_view("\"<>:\\|?*").find(char(c)) != std::string_view::npos) return false;
    std::string base = asciiLower(std::string(part.substr(0, part.find('.'))));
    while (base.ends_with(' ')) base.pop_back();
    if (base == "con" || base == "prn" || base == "aux" || base == "nul" || base == "conin$" || base == "conout$")
        return false;
    if (base.starts_with("com") || base.starts_with("lpt")) {
        const auto port = std::string_view(base).substr(3);
        if ((port.size() == 1 && port[0] >= '0' && port[0] <= '9')
            || port == "\xC2\xB9" || port == "\xC2\xB2" || port == "\xC2\xB3") return false;
    }
    return true;
}

inline bool safeRelative(std::string_view name) {
    while (true) {
        const auto separator = name.find('/');
        if (!safeComponent(name.substr(0, separator))) return false;
        if (separator == std::string_view::npos) return true;
        name.remove_prefix(separator + 1);
    }
}

inline bool idInstalled(const fs::path& packages, const std::string& id) {
    const std::string canonical = asciiLower(id);
    for (const auto& entry : fs::directory_iterator(packages)) {
        const std::string folder = asciiLower(utf8Of(entry.path().filename()));
        if (folder == canonical || folder == canonical + ".disabled") return true;
        if (folder.starts_with('.') || !entry.is_directory()) continue;
        Manifest found;
        std::string error;
        if (readManifest(entry.path(), found, error) && asciiLower(found.id) == canonical) return true;
    }
    return false;
}

struct Archive {
    mz_zip_archive reader{};
    ~Archive() { if (reader.m_pState) mz_zip_reader_end(&reader); }
};

struct Stage {
    fs::path packages;
    fs::path path;
    ~Stage() {
        if (path.empty()) return;
        std::error_code ec;
        const auto actual = fs::canonical(path, ec);
        if (!ec && actual == path && actual.parent_path() == packages)
            fs::remove_all(actual, ec);
    }
};

inline fs::path stagingDirectory(const fs::path& packages) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned i = 0; i < 64; ++i) {
        const auto path = packages / (".import-" + std::to_string(now) + "-" + std::to_string(i));
        if (fs::create_directory(path)) return path;
    }
    throw std::runtime_error("Cannot create a staging folder for the mod package.");
}

inline size_t writeArchiveFile(void* stream, mz_uint64, const void* data, size_t size) {
    auto& out = *static_cast<std::ofstream*>(stream);
    out.write(static_cast<const char*>(data), std::streamsize(size));
    return out ? size : 0;
}
}  // namespace archive_detail

// This is a handoff, never a successful legacy install. Keep format 3 out of
// the unpacker even for callers that don't support the SDK.
struct SdkReviewRequired : std::runtime_error {
    std::filesystem::path archive;
    explicit SdkReviewRequired(const std::filesystem::path& source)
        : std::runtime_error("Sly 3 format 3 packages require SlyForge review."), archive(source) {}
};

namespace archive_detail {
// A checked archive: every entry has a safe, unique path and a supported type, and the total size is known.
struct Contents {
    struct Entry { mz_uint index; fs::path path; };
    std::unique_ptr<FILE, decltype(&std::fclose)> input{nullptr, std::fclose};
    Archive archive;   // (reads from input: declared after it)
    std::vector<Entry> entries;
    mz_uint64 total = 0;
    bool hasPayload = false, hasLuaEntry = false, hasLevel = false;
    std::string manifest;
};

inline void open(Contents& contents, const fs::path& source) {
    constexpr mz_uint64 sizeLimit = 4ull * 1024 * 1024 * 1024;
    constexpr mz_uint64 manifestLimit = 512 * 1024;
    const std::string extension = asciiLower(utf8Of(source.extension()));
    if (extension != ".sly3mod" && extension != ".zip")
        throw std::runtime_error("Choose a .sly3mod or .zip mod package.");
    if (!fs::is_regular_file(source) || fs::file_size(source) > sizeLimit)
        throw std::runtime_error("The mod archive is missing or larger than 4 GiB.");
#ifdef _WIN32
    contents.input.reset(_wfopen(source.c_str(), L"rb"));
#else
    contents.input.reset(std::fopen(source.c_str(), "rb"));
#endif
    auto* reader = &contents.archive.reader;
    // miniz reads the central directory before the entry count is available.
    // Bound a hostile directory allocation independently of the payload size.
    reader->m_pAlloc = [](void*, size_t n, size_t width) -> void* {
        return width && n <= (64u << 20) / width ? std::malloc(n * width) : nullptr;
    };
    reader->m_pRealloc = [](void*, void* p, size_t n, size_t width) -> void* {
        return width && n <= (64u << 20) / width ? std::realloc(p, n * width) : nullptr;
    };
    reader->m_pFree = [](void*, void* p) { std::free(p); };
    if (!contents.input || !mz_zip_reader_init_cfile(reader, contents.input.get(), 0, MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY))
        throw std::runtime_error("Cannot read the mod ZIP archive.");

    std::set<std::string> paths;
    const auto count = mz_zip_reader_get_num_files(reader);
    if (count > 50000) throw std::runtime_error("The mod archive contains too many entries.");
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat{};
        char buffer[1024];
        const auto length = mz_zip_reader_get_filename(reader, i, buffer, sizeof(buffer));
        if (length <= 1 || length > sizeof(buffer) || !mz_zip_reader_file_stat(reader, i, &stat))
            throw std::runtime_error("The mod archive contains an invalid entry.");
        std::string_view name(buffer, length - 1);
        if (stat.m_is_directory && name.ends_with('/')) name.remove_suffix(1);
        const unsigned unixType = (stat.m_external_attr >> 16) & 0xF000;
        if (!safeRelative(name) || stat.m_is_encrypted || (stat.m_external_attr & 0x400)
            || (unixType != 0 && unixType != (stat.m_is_directory ? 0x4000u : 0x8000u)))
            throw std::runtime_error("The mod archive contains an unsafe path or unsupported file.");
        if (!paths.insert(asciiLower(std::string(name))).second)
            throw std::runtime_error("The mod archive contains duplicate paths.");
        if (stat.m_is_directory) continue;
        if (!stat.m_is_supported || stat.m_uncomp_size > sizeLimit - contents.total)
            throw std::runtime_error("The mod archive exceeds the extraction limit or uses an unsupported compression.");
        contents.total += stat.m_uncomp_size;
        if (name == kManifestName) {
            if (stat.m_uncomp_size == 0 || stat.m_uncomp_size > manifestLimit)
                throw std::runtime_error("The mod manifest is empty or too large.");
            contents.manifest.resize(std::size_t(stat.m_uncomp_size));
            if (!mz_zip_reader_extract_to_mem(reader, i, contents.manifest.data(), contents.manifest.size(), 0))
                throw std::runtime_error("Cannot read mod.json from the archive.");
        }
        contents.hasPayload |= name.starts_with("files/");
        contents.hasLevel |= asciiLower(std::string(name)).starts_with("files/slyforge/levels/");
        if (name == kLuaEntry) contents.hasLuaEntry = stat.m_uncomp_size > 0 && stat.m_uncomp_size <= kMaxLuaSourceBytes;
        contents.entries.push_back({i, pathOf(std::string(name))});
    }
    if (contents.manifest.empty()) throw std::runtime_error("The archive has no mod.json at its root.");
}

// Studio sets have exactly two files. Validate the same bytes the launcher
// will install, with the game's decoder, before creating a staging directory.
inline std::string verifiedMotion(Contents& contents, const Manifest& m, const std::string& region) {
    if (m.game != "sly3" || !m.extra.contains("motion_overlay")) return {};
    namespace input = ::sly3::motion::input;
    const int version = input::number(m.extra.at("motion_overlay"), 1, 3);
    // Keep multi-file legacy overlays on their existing extraction path. A
    // standalone v1 export must still contain a v1 clip, never a v2 envelope.
    if (version == 1 && (contents.entries.size() != 2 || region.empty())) return {};
    input::validateId(m.id);
    if (m.extra.contains("level_design") || m.extra.contains("resource_pack") || contents.entries.size() != 2)
        throw std::runtime_error("An animation set requires only mod.json and Motion.json.");
    const auto path = pathOf("files/SlyForge/Animations/" + m.id + "/Motion.json");
    const auto& file = contents.entries[contents.entries.front().path == kManifestName ? 1 : 0];
    auto* reader = &contents.archive.reader;
    mz_zip_archive_file_stat stat{};
    if (file.path != path || !mz_zip_reader_file_stat(reader, file.index, &stat) ||
        !stat.m_uncomp_size || stat.m_uncomp_size > input::limit)
        throw std::runtime_error("Missing or oversized Motion.json.");
    std::string bytes(size_t(stat.m_uncomp_size), '\0');
    if (!mz_zip_reader_extract_to_mem(reader, file.index, bytes.data(), bytes.size(), 0))
        throw std::runtime_error("Cannot read the animation set.");
    input::decode(m, bytes, region);
    return bytes;
}

inline void unpack(Contents& contents, const fs::path& folder, const std::string& verifiedPayload = {},
                   const std::string& atmosphereBytes = {}) {
    for (const auto& entry : contents.entries) {
        const auto output = folder / entry.path;
        fs::create_directories(output.parent_path());
        if (fs::exists(output)) throw std::runtime_error("Two mod archive paths refer to the same file.");
        std::ofstream out(output, std::ios::binary);
        if (!verifiedPayload.empty())
            out << (entry.path == kManifestName ? contents.manifest :
                    entry.path.filename() == "atmosphere.json" ? atmosphereBytes : verifiedPayload);
        else if (!out || !mz_zip_reader_extract_to_callback(&contents.archive.reader, entry.index, writeArchiveFile, &out, 0))
            throw std::runtime_error("Cannot unpack " + utf8Of(entry.path) + ".");
        out.close();
        if (!out) throw std::runtime_error("Cannot write " + utf8Of(entry.path) + ".");
    }
}
}  // namespace archive_detail

// An archive is published only after extracting all files to a private directory on the same filesystem.
inline Manifest importArchive(const std::filesystem::path& source, const std::filesystem::path& modsDir,
                              const std::string& game, const std::string& region, int filesFormat,
                              const std::function<void(archive_detail::Contents&)>& reviewResources = {}) {
    namespace fs = std::filesystem;
    using namespace archive_detail;
    Contents contents;
    archive_detail::open(contents, source);
    Manifest manifest;
    std::string error;
    const auto json = nlohmann::json::parse(contents.manifest, nullptr, false);
    if (!json.is_object()) throw std::runtime_error("The archive's mod.json is invalid.");
    if (json.contains("resource_pack")) {
        // A resource pack has its own allowlist and confirmation. Never fall
        // through to installing an overlay or approving a guest module.
        if (game == "sly3" && reviewResources) reviewResources(contents);
        throw std::runtime_error("This launcher cannot install this Sly 3 resource pack.");
    }
    if (game == "sly3" && json.contains("format") && json["format"] == kFormat &&
        json.contains("format_version") && json["format_version"].is_number_integer() && json["format_version"] == 3 &&
        json.contains("game") && json["game"] == "sly3")
        throw SdkReviewRequired(source);
    if (!manifestFromJson(json, manifest, error)) throw std::runtime_error(error);
    if (manifest.hasLua() && !contents.hasLuaEntry)
        throw std::runtime_error("The Lua mod needs a non-empty scripts/main.lua of at most 64 KiB.");
    if (!contents.hasPayload && !manifest.hasLua()) throw std::runtime_error("The package has no game files under files/.");
    if (!safeComponent(manifest.id) || asciiLower(manifest.id).ends_with(".disabled"))
        throw std::runtime_error("The package ID is not a usable folder name.");
    const bool level = game == "sly3" && (json.contains("level_design") || contents.hasLevel);
    const std::string levelRegion = level && region.starts_with("Europe v") ? "Europe" : region;
    if (const auto reason = mismatch(manifest, game, levelRegion, filesFormat); !reason.empty())
        throw std::runtime_error(reason);

    // Validate before creating a staging directory. Write these exact bytes,
    // even if the source archive changes between inspection and extraction.
    const auto motionBytes = verifiedMotion(contents, manifest, region);
    std::string levelBytes, atmosphereBytes;
    if (level) {
        const auto id = levels::validateManifest(contents.manifest, levelRegion);
        auto* reader = &contents.archive.reader;
        const auto& entries = contents.entries;
        if (mz_zip_reader_get_num_files(reader) != entries.size() || entries.size() < 2 || entries.size() > 3)
            throw std::runtime_error("A SlyForge level requires mod.json, LevelDesign.json and optional atmosphere.json.");
        for (const auto& file : entries) {
            if (file.path == kManifestName) continue;
            const bool atmosphere = file.path == pathOf(levels::atmospherePath(id));
            const auto limit = atmosphere ? levels::atmosphereLimit : levels::levelLimit;
            mz_zip_archive_file_stat stat{};
            if ((!atmosphere && file.path != pathOf(levels::payload(id))) ||
                !mz_zip_reader_file_stat(reader, file.index, &stat) ||
                stat.m_uncomp_size == 0 || stat.m_uncomp_size > limit)
                throw std::runtime_error("Invalid SlyForge level path or size.");
            auto& target = atmosphere ? atmosphereBytes : levelBytes;
            target.resize(size_t(stat.m_uncomp_size));
            if (!mz_zip_reader_extract_to_mem(reader, file.index, target.data(), target.size(), 0))
                throw std::runtime_error("Cannot read SlyForge level from the archive.");
        }
        levels::decode(levelBytes);
        if (!atmosphereBytes.empty()) levels::decodeAtmosphere(atmosphereBytes);
    }

    const auto requested = modsDir / kPackagesFolder;
    fs::create_directories(requested);
    if (!levelBytes.empty() || !motionBytes.empty()) config::safePath(fs::absolute(requested));
    const auto packages = fs::canonical(requested);
    if (idInstalled(packages, manifest.id)) throw std::runtime_error("A mod package with ID " + manifest.id + " is already installed.");
    Stage staging{packages, stagingDirectory(packages)};
    unpack(contents, staging.path, level ? levelBytes : motionBytes, atmosphereBytes);
    if (idInstalled(packages, manifest.id)) throw std::runtime_error("A mod package with ID " + manifest.id + " is already installed.");
    manifest.dir = packages / pathOf(manifest.id);
    fs::rename(staging.path, manifest.dir);
    staging.path.clear();
    return manifest;
}

struct PackageConflict {
    std::string path, previous, winner;
};

inline std::vector<PackageConflict> findPackageConflicts(const std::filesystem::path& packages, const std::string& game,
                                                        const std::string& region, int filesFormat, std::size_t limit) {
    namespace fs = std::filesystem;
    std::vector<PackageConflict> conflicts;
#ifdef _WIN32
    const auto pathLess = [](const fs::path& left, const fs::path& right) {
        return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    };
    std::map<fs::path, std::string, decltype(pathLess)> installedFiles(pathLess);
#else
    std::map<fs::path, std::string> installedFiles;
#endif
    if (limit == 0) return conflicts;
    for (const auto& package : discover(packages, game, region, filesFormat).packages) {
        const auto files = package.filesDir();
        std::error_code ec;
        fs::recursive_directory_iterator item(files, fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && item != end; item.increment(ec)) {
            std::error_code fileError;
            if (!item->is_regular_file(fileError)) continue;
            const auto relative = item->path().lexically_relative(files);
            const auto [found, isNew] = installedFiles.emplace(relative, package.id);
            if (isNew || found->second == package.id) continue;
            const auto display = relative.generic_u8string();
            conflicts.push_back({std::string(display.begin(), display.end()), found->second, package.id});
            if (conflicts.size() == limit) return conflicts;
            found->second = package.id;
        }
    }
    return conflicts;
}
}  // namespace cane::mods
