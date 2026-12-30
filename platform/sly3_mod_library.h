#pragma once

// User-owned Sly 3 package library, shared by the desktop and handheld launchers.
// The launcher offers each bundled sample once per profile. No code permission
// or save data travels with a sample. Imports always start switched off.
#include "../launcher/editor/mod_archive.h"
#if defined(CANE_MOBILE_GUEST) || defined(CANE_BUNDLED_SHADER_ENGINE)
#include "../launcher/editor/mod_guest.h"
#endif
#ifdef CANE_BUNDLED_SHADER_ENGINE
#include "install.h"
#include "sly3_shader_data.h"
#endif
#if defined(CANE_BUNDLED_JETPACK) && !defined(CANE_JETPACK_GUEST)
#include "sha256.h"
#endif
#include <optional>
#include <span>
#include <stdexcept>
#include <tuple>

namespace cane::sly3mods {
namespace fs = std::filesystem;
namespace zip = cane::mods::archive_detail;
using cane::mods::utf8Of;
using cane::mods::pathOf;
inline constexpr const char* kJetpack = "astra-jetpack-pro";
inline constexpr const char* kPreviousJetpack = "outback-survey-jetpack";
#ifdef CANE_BUNDLED_SHADER_ENGINE
inline constexpr const char* kShaderEngine = "shader-engine";
inline bool shaderSamplesOffered(const std::filesystem::path& samples) {
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(samples / kShaderEngine))) return false;
    for (const auto& file : bundledShaderFiles()) {
        if (std::string_view(file.name) == "post.frag" &&
            !std::filesystem::is_regular_file(std::filesystem::symlink_status(samples / file.profile))) return false;
    }
    return true;
}
#endif
#ifdef CANE_MOBILE_GUEST
using Review = std::shared_ptr<ui::modguest::Review>;
#endif

#ifdef CANE_BUNDLED_JETPACK
std::span<const unsigned char> bundledJetpack();
#ifndef CANE_JETPACK_GUEST
std::size_t universalJetpackSize();
const char* universalJetpackDigest();
#endif
#endif

// Read only the metadata prefix. A full installation manifest can be many MiB.
// Stop at the top-level value, never a lookalike nested inside a file record.
inline int filesFormat(const fs::path& dataDir) {
    if (dataDir.empty()) return 0;
    std::ifstream in(dataDir / "extraction_manifest.json", std::ios::binary);
    char prefix[4096];
    if (!in) return 0;
    in.read(prefix, sizeof(prefix));
    using J = nlohmann::json;
    bool matched = false;
    struct Found { int value; };
    try {
        const auto ignored = J::parse(prefix, prefix + in.gcount(), [&](int depth, J::parse_event_t event, J& value) {
            if (depth == 1 && event == J::parse_event_t::key)
                matched = value == "format_version";
            if (depth == 1 && matched && event == J::parse_event_t::value &&
                value.is_number_integer() && value > 0 && value <= 65535)
                throw Found{value.get<int>()};
            return true;
        }, false);
        (void)ignored;
    } catch (const Found& version) { return version.value; }
    return 0;
}

struct Item {
    std::string id, name, author, version, description, warning, requirement;
    // Absent for legacy packages. An empty guest digest means verification failed.
    std::optional<std::string> digest;
    fs::path cover;
    bool enabled = false, compatible = false, bundled = false;
#ifdef CANE_MOBILE_GUEST
    bool guest = false;
#endif
};

class Library {
    fs::path root;
    std::string region;
    int filesFormat;
    using Json = nlohmann::json;

#ifndef N_
#define N_(text) text
#define CANE_LOCAL_MOD_LABEL
#endif
    // The compact launcher starts a campaign, with no separate level or sea session.
    // These are also checked in mod_package::discover and the game's library reader.
    std::string launchIssue(bool standalone, bool levels) const {
        if (standalone) return N_("This mod needs a separate launch from the desktop mod manager.");
        if (levels && filesFormat != 3) return N_("This mod needs extracted Sly 3 files in format 3.");
        return {};
    }
    static constexpr const char* guestConflict = N_("Does not run: another mod is missing, or does the same.");
#ifdef CANE_LOCAL_MOD_LABEL
#undef CANE_LOCAL_MOD_LABEL
#undef N_
#endif
    std::string mismatch(const mods::Manifest& m) const {
        if (m.extra.contains("level_design")) return launchIssue(true, false);
        return mods::mismatch(m, "sly3", region, filesFormat);
    }
#ifdef CANE_MOBILE_GUEST
    void checkReview(const Review& review) const {
        require(review != nullptr, "Invalid mod.");
        const auto issue = launchIssue(review->standalone, !review->levels.empty());
        require(issue.empty(), issue);
    }
#endif
    static void require(bool test, const std::string& message) {
        if (!test) throw std::runtime_error(message);
    }
    template<class Func> static bool attempt(std::string& error, Func&& f) {
        error.clear();
        try { f(); return true; }
        catch (const std::exception& e) { error = e.what(); return false; }
    }
    // Never use absolute() on devoptab paths. Probe each descendant before
    // touching it, including dangling links and Windows directory junctions.
    static fs::file_type kind(const fs::path& path) {
        std::error_code ec;
        auto type = fs::symlink_status(path, ec).type();
        if (ec == std::errc::no_such_file_or_directory) return fs::file_type::not_found;
        if (ec) throw fs::filesystem_error("Cannot inspect the mod path", path, ec);
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            type = fs::file_type::symlink;
#endif
        return type;
    }
    static void checkId(const std::string& id) {
        require(mods::validId(id) && zip::safeComponent(id) &&
                !zip::asciiLower(id).ends_with(".disabled"), "Invalid Sly 3 package ID.");
    }
    static void ensureDir(const fs::path& dir, bool create) {
        if (create && kind(dir) == fs::file_type::not_found) fs::create_directories(dir);
        require(kind(dir) == fs::file_type::directory, "Expected a normal mod folder.");
    }
    fs::path packages(bool create) const {
        require(!root.empty(), "Choose a Sly 3 mods folder.");
        ensureDir(root, create);
        const auto folder = root / mods::kPackagesFolder;
        ensureDir(folder, create);
        return folder;
    }
    fs::path statusDir() const {
        ensureDir(root, true);
        const auto dir = root / ".samples";
        ensureDir(dir, true);
        return dir;
    }
    static void mark(const fs::path& marker,
                     const char* notice = "Offered once. Use Restore Jetpack or import a package to get it back.\n") {
        if (kind(marker) == fs::file_type::regular) return;
        require(kind(marker) == fs::file_type::not_found, "Unsafe mod sample marker.");
        std::ofstream file(marker, std::ios::binary);
        file << notice;
        file.close();
        require(bool(file), "Cannot record the mod sample preference.");
    }
    static Json manifest(const fs::path& file) {
        require(kind(file) == fs::file_type::regular && fs::file_size(file) <= 512 * 1024, "Invalid mod.json.");
        std::ifstream in(file, std::ios::binary);
        Json doc;
        in >> doc;
        return doc;
    }
    static bool isSly(const Json& doc) {
        return doc.is_object() && doc.value("format", "") == mods::kFormat && doc.value("game", "") == "sly3";
    }
    static bool reserved(const fs::path& folder, const std::string& id) {
        const auto wanted = zip::asciiLower(id);
        for (const auto& file : fs::directory_iterator(folder)) {
            const auto leaf = zip::asciiLower(utf8Of(file.path().filename()));
            if (leaf == wanted || leaf == wanted + ".disabled") return true;
            if (leaf.starts_with('.') || kind(file.path()) != fs::file_type::directory) continue;
            try {
                const auto doc = manifest(file.path() / mods::kManifestName);
                if (zip::asciiLower(doc.value("id", "")) == wanted) return true;
            } catch (const std::exception&) {
                // Invalid unrelated packages should not prevent new imports.
            }
        }
        return false;
    }
    struct Temp {
        fs::path path;
        explicit Temp(const fs::path& folder) : path(zip::stagingDirectory(folder)) {}
        Temp(const Temp&) = delete;
        ~Temp() {
            if (path.empty()) return;
            std::error_code ec;
            if (fs::is_directory(fs::symlink_status(path, ec)) && !ec) fs::remove_all(path, ec);
        }
    };
    fs::path locate(const std::string& id) const {
        checkId(id);
        auto parent = packages(false);
        auto on = parent / pathOf(id), off = parent / pathOf(id + ".disabled");
        auto exists = kind(on) != fs::file_type::not_found;
        require(exists != (kind(off) != fs::file_type::not_found), "Missing or ambiguous mod folder.");
        auto dir = exists ? on : off;
        ensureDir(dir, false);
        const auto doc = manifest(dir / mods::kManifestName);
        require(isSly(doc) && doc.value("id", "") == id, "The package has changed. Refresh the mod list.");
        return dir;
    }
    fs::path sidecar(const char* type, const std::string& filename, bool create = false) const {
        auto parent = root;
        for (const char* segment : {".slyforge", type}) {
            parent /= segment;
            if (!create && kind(parent) == fs::file_type::not_found) return {};
            ensureDir(parent, create);
        }
        const auto file = parent / pathOf(filename);
        const auto mode = kind(file);
        require(mode == fs::file_type::not_found || mode == fs::file_type::regular,
                "Unsafe SlyForge metadata path.");
        return mode == fs::file_type::regular || create ? file : fs::path{};
    }
    // Never resurrect approval if an old copy was removed outside the launcher.
    // Grant changes are scoped to one validated package ID, never its settings.
    void revoke(const std::string& id) const {
        const auto grant = sidecar("grants", id + ".json");
        if (!grant.empty()) require(fs::remove(grant), "Could not revoke the previous mod approval.");
    }
#if defined(CANE_BUNDLED_JETPACK) && !defined(CANE_JETPACK_GUEST)
    // Classic targets only understand this exact reviewed sample. A third party
    // using the same display name, manifest ID or model never runs through here.
    static bool isUniversalJetpack(const fs::path& input) {
        if (kind(input) != fs::file_type::regular || fs::file_size(input) != universalJetpackSize()) return false;
        std::ifstream file(input, std::ios::binary);
        Sha256 digest;
        char block[8192];
        while (file.read(block, sizeof(block)) || file.gcount() > 0)
            digest.update(block, static_cast<size_t>(file.gcount()));
        return file.eof() && !file.bad() &&
               digest.hex() == universalJetpackDigest();
    }
#endif
    void install(const fs::path& source, bool builtIn) {
        zip::Contents contents;
        zip::open(contents, source);
        const auto doc = Json::parse(contents.manifest);
        require(isSly(doc), "This is not a Sly 3 package.");
        const auto id = doc.value("id", "");
        checkId(id);
        if (builtIn) require(id == kJetpack, "Unexpected mod sample ID.");
        const bool guest = doc.value("format_version", 0) == 3;
        std::string motionBytes;
        if (guest) {
#ifdef CANE_MOBILE_GUEST
            if (!builtIn) throw mods::SdkReviewRequired(source);
#endif
            // Only our built-in reviewed bytes can enter this branch. Installation
            // deliberately creates no .slyforge/grants file. The user must review
            // v3 permissions in the normal SDK dialog before it can run.
#ifdef CANE_JETPACK_GUEST
            require(builtIn, "Review this mod in SlyForge before installing it.");
#else
            throw std::runtime_error("This device supports data and Lua packages only.");
#endif
        } else {
            mods::Manifest m;
            std::string message;
            if (!mods::manifestFromJson(doc, m, message)) throw std::runtime_error(message);
            require(!m.hasLua() || contents.hasLuaEntry, "Missing or oversized Lua script.");
            require(contents.hasPayload || m.hasLua(), "The mod has no game files.");
            const auto why = mismatch(m);
            require(why.empty(), why);
            motionBytes = zip::verifiedMotion(contents, m, region);
        }
        const auto folder = packages(true);
        require(!reserved(folder, id), "This mod is already installed.");
        Temp stage(folder);
        zip::unpack(contents, stage.path, motionBytes);
        const auto next = folder / pathOf(guest ? id : id + ".disabled");
        require(!reserved(folder, id), "This mod was installed by another window.");
        // A v3 guest has a strictly enumerated set of files. The launcher
        // thumbnail belongs beside the approvals, never in the guest's tree.
        fs::path addedCover;
        if (guest) {
            const auto picture = stage.path / "cover.png";
            require(kind(picture) == fs::file_type::regular && fs::file_size(picture) <= 4u * 1024 * 1024,
                    "Invalid Jetpack picture.");
            const auto cover = sidecar("covers", id + ".png", true);
            revoke(id);
            if (kind(cover) == fs::file_type::not_found) {
                fs::rename(picture, cover);
                addedCover = cover;
            } else {
                // Keep a picture the user already supplied under this ID.
                fs::remove(picture);
            }
        }
        try {
            fs::rename(stage.path, next);
        } catch (...) {
            std::error_code ec;
            if (!addedCover.empty()) fs::remove(addedCover, ec);
            throw;
        }
        stage.path.clear();
    }
#ifdef CANE_BUNDLED_SHADER_ENGINE
    static void markShader(const fs::path& marker) {
        mark(marker, "Offered once. Import a shader package to get it back.\n");
    }
    // Profiles are independent of the approved module. Never replace a
    // custom profile, revive a deleted one or change a saved selection.
    void seedShaderProfiles(const fs::path& samples, const fs::path& state) const {
        const auto profiles = root / "ShaderPacks";
        const auto prefs = state / "shader-engine.json";
        for (const auto& first : bundledShaderFiles()) {
            if (std::string_view(first.name) != "post.frag") continue;
            const auto marker = samples / first.profile;
            if (kind(marker) == fs::file_type::regular) continue;
            require(kind(marker) == fs::file_type::not_found, "Unsafe shader profile marker.");
            ensureDir(profiles, true);
            const auto dest = profiles / first.profile;
            bool reservedName = kind(dest) != fs::file_type::not_found;
            if (!reservedName && kind(prefs) != fs::file_type::not_found) {
                // In particular, do not make a dangling selection start running.
                try {
                    const auto choice = manifest(prefs);
                    reservedName = choice.at("selected").get<std::string>() == first.profile;
                } catch (const std::exception&) { reservedName = true; }
            }
            if (!reservedName) {
                Temp stage(profiles);
                for (const auto& file : bundledShaderFiles()) {
                    if (file.profile != first.profile) continue;
                    std::ofstream out(stage.path / file.name, std::ios::binary);
                    out.write(reinterpret_cast<const char*>(file.bytes.data()), std::streamsize(file.bytes.size()));
                    out.close();
                    require(bool(out), "Cannot stage the shader profile.");
                }
                if (kind(dest) == fs::file_type::not_found) {
                    fs::rename(stage.path, dest);
                    stage.path.clear();
                }
            }
            mark(marker, "Offered once. Import a profile to get it back.\n");
        }
    }
    void seedShader() {
        if (region != "Europe" && region != "USA") return;
        require(!root.empty(), "Choose a Sly 3 mods folder.");
        const auto marker = statusDir() / kShaderEngine;
        if (shaderSamplesOffered(marker.parent_path())) return;
        require(kind(marker) == fs::file_type::not_found || kind(marker) == fs::file_type::regular,
                "Unsafe mod sample marker.");

        // Share the SDK's writer lock with imports, approvals and removal.
        const auto state = root / ".slyforge";
        ensureDir(state, true);
        const auto writer = state / "library.lock";
        const auto type = kind(writer);
        require(type == fs::file_type::not_found ||
                (type == fs::file_type::regular && fs::hard_link_count(writer) == 1), "Unsafe mod library lock.");
        const FileLock lock(writer);
        seedShaderProfiles(marker.parent_path(), state);
        if (kind(marker) == fs::file_type::regular) return;
        const auto folder = packages(true);
        // Never reconnect a leftover approval to an identical bundled module.
        // An interrupted update also belongs to the user, even without a live folder.
        bool occupied = reserved(folder, kShaderEngine) || !sidecar("grants", "shader-engine.json").empty();
        for (const char* bucket : {"pending", "rollback"}) {
            const auto dir = state / bucket;
            if (kind(dir) == fs::file_type::not_found) continue;
            ensureDir(dir, false);
            occupied |= kind(dir / kShaderEngine) != fs::file_type::not_found;
        }
        if (occupied) {
            markShader(marker);
            return;
        }
        Temp tmp(marker.parent_path());
        const auto path = tmp.path / "shader-engine.sly3mod";
        const auto data = bundledShaderEngine();
        require(!data.empty(), "Missing bundled Shader Engine.");
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        out.close();
        require(bool(out), "Cannot stage the Shader Engine.");

        // Run the same v3 manifest, file and embedded-profile checks as Import
        // shader in a private library. No update recovery or approval in the live one.
        const auto review = ui::modguest::reviewArchive(path, tmp.path, region, true);
        require(review && review->id == kShaderEngine && review->runsHere && !review->replaces &&
                review->cover.empty() && !review->staged.empty(), "Invalid bundled Shader Engine.");
        require(!reserved(folder, kShaderEngine) && sidecar("grants", "shader-engine.json").empty(),
                "The mod library changed. Review it again.");
        fs::rename(review->staged, folder / kShaderEngine);
        markShader(marker);
    }
#endif
    bool installSample(std::string& error, bool automatic) {
        return attempt(error, [&] {
#ifdef CANE_BUNDLED_JETPACK
            if (region != "Europe" && !region.starts_with("Europe v") && region != "USA") {
                require(automatic, "The Jetpack supports Europe and USA.");
                return;
            }
            require(!root.empty(), "Choose a Sly 3 mods folder.");
            const auto marker = statusDir() / kJetpack;
            if (automatic && kind(marker) == fs::file_type::regular) return;
            require(kind(marker) == fs::file_type::not_found || kind(marker) == fs::file_type::regular,
                    "Unsafe mod sample marker.");
            // Keep the user's choice on upgrade. A previous Survey offer or
            // import consumes the automatic offer, but not manual restoration.
            if (automatic && (kind(marker.parent_path() / kPreviousJetpack) == fs::file_type::regular ||
                              reserved(packages(true), kPreviousJetpack))) {
                mark(marker);
                return;
            }
            if (reserved(packages(true), kJetpack)) {
                mark(marker);
                require(automatic, "The Jetpack is already installed.");
                return;
            }
            Temp tmp(statusDir());
            const auto path = tmp.path / "jetpack.sly3mod";
            std::ofstream out(path, std::ios::binary);
            const auto data = bundledJetpack();
            out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
            out.close();
            require(bool(out) && !data.empty(), "Could not write the Jetpack package.");
            install(path, true);
            mark(marker);
#else
            require(automatic, "This build does not include a mod sample.");
#endif
        });
    }
public:
    Library(const fs::path& modsDir, std::string installationRegion, int format)
        : root(modsDir), region(std::move(installationRegion)), filesFormat(format) {
        if (region.starts_with("Europe v")) region = "Europe";
    }
    bool seed(std::string& error) {
        if (!installSample(error, true)) return false;
#ifdef CANE_BUNDLED_SHADER_ENGINE
        return attempt(error, [&] { seedShader(); });
#else
        return true;
#endif
    }
    bool restore(std::string& error) { return installSample(error, false); }
    bool importFile(const fs::path& archive, std::string& error) {
#if defined(CANE_BUNDLED_JETPACK) && !defined(CANE_JETPACK_GUEST)
        bool official = false;
        if (!attempt(error, [&] { official = isUniversalJetpack(archive); })) return false;
        if (official) return restore(error);
#endif
        return attempt(error, [&] { install(archive, false); });
    }
#ifdef CANE_MOBILE_GUEST
    // A v3 archive remains outside Packages until the user accepts this exact
    // review. Closing the dialog destroys its staging folder without a grant.
    bool prepareImport(const fs::path& archive, Review& review, std::string& error) {
        review.reset();
        return attempt(error, [&] {
            try { install(archive, false); }
            catch (const mods::SdkReviewRequired&) {
                auto staged = ui::modguest::reviewArchive(archive, root, region);
                checkReview(staged);
                review = std::move(staged);
            }
        });
    }
    bool prepareEnable(const std::string& id, Review& review, std::string& error) const {
        review.reset();
        return attempt(error, [&] {
            require(locate(id).filename() == pathOf(id), "Invalid installed mod folder.");
            auto current = ui::modguest::reviewInstalled(root, id, region);
            checkReview(current);
            review = std::move(current);
        });
    }
    bool approve(const Review& review, std::string& error) const {
        return attempt(error, [&] {
            checkReview(review);
            require(review->runsHere, "This mod is for another region of the game.");
            checkId(review->id);
            ui::modguest::approve(root, *review);
        });
    }
#endif
    std::vector<Item> list(std::string& error) const {
        std::vector<Item> items;
        attempt(error, [&] {
            if (root.empty() || kind(root) == fs::file_type::not_found) return;
            ensureDir(root, false);
            if (kind(root / mods::kPackagesFolder) == fs::file_type::not_found) return;
#ifdef CANE_MOBILE_GUEST
            std::map<std::string, ui::modguest::State> states;
            bool scanned = false;
#endif
            // Resolve dependencies in memory from the bounded, link-checked manifest reads.
            std::map<std::string, mods::Manifest> classic;
            for (const auto& e : fs::directory_iterator(packages(false))) {
                const auto leaf = utf8Of(e.path().filename());
                if (leaf.starts_with('.') || kind(e.path()) != fs::file_type::directory) continue;
                try {
                    const auto doc = manifest(e.path() / mods::kManifestName);
                    if (!isSly(doc)) continue;
                    Item item;
                    item.id = doc.value("id", "");
                    checkId(item.id);
                    item.enabled = leaf == item.id;
                    if (!item.enabled && leaf != item.id + ".disabled") continue;
                    item.name = doc.value("name", item.id);
                    item.description = doc.value("description", "");
                    item.author = doc.value("author", "");
                    item.version = doc.value("version", "");
                    item.bundled = item.id == kJetpack;
#ifdef CANE_BUNDLED_SHADER_ENGINE
                    item.bundled |= item.id == kShaderEngine;
#endif
                    const bool guest = doc.value("format_version", 0) == 3;
                    const auto cover = guest ? sidecar("covers", item.id + ".png") : e.path() / "cover.png";
                    if (!cover.empty() && kind(cover) == fs::file_type::regular && fs::file_size(cover) <= 8u * 1024 * 1024)
                        item.cover = cover;
#ifdef CANE_MOBILE_GUEST
                    if (guest) {
                        if (!scanned) {
                            scanned = true;
                            try { states = ui::modguest::list(root, region); }
                            catch (const std::exception&) { /* Still offer removal and a fresh review. */ }
                        }
                        item.guest = true;
                        item.compatible = leaf == item.id && ui::modguest::supported();
                        const auto& state = states[item.id];
                        item.digest = state.digest;
                        item.enabled = item.compatible && state.approved;
                        if (!item.compatible) item.warning = "Invalid installed mod folder.";
                        else if (auto issue = launchIssue(state.standalone, state.levelParts); !issue.empty()) {
                            item.compatible = false;
                            item.warning = std::move(issue);
                        } else if (item.enabled && !state.runs) {
                            // Keep the permission switch usable even when the game cannot load this mod.
                            item.compatible = false;
                            item.warning = guestConflict;
                        }
                    } else
#endif
                    {
                        mods::Manifest m;
                        if (mods::manifestFromJson(doc, m, item.warning) &&
                            mods::validateEntry(e.path(), m, item.warning)) {
                            item.warning = mismatch(m);
                            if (item.enabled && item.warning.empty())
                                classic.emplace(item.id, std::move(m));
                        }
                        if (guest) item.enabled = false;
                        item.compatible = item.warning.empty();
                    }
                    items.emplace_back(std::move(item));
                } catch (const std::exception&) {
                    // A broken mod must not hide the rest of the library.
                }
            }
            mods::filterDependencies(classic, [&](const std::string& id, const mods::Dependency& dep) {
                for (auto& item : items) {
                    if (!item.enabled || item.id != id) continue;
                    // Keep the user's choice and let them turn it off even if it cannot load.
                    item.compatible = false;
                    item.warning = "Enable or update the required mod.";
                    item.requirement = dep.id + (dep.version.empty() ? "" : " " + dep.version);
                }
            });
            std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
                return std::tie(a.name, a.id) < std::tie(b.name, b.id);
            });
        });
        return items;
    }
    bool setEnabled(const std::string& id, bool enabled, std::string& error) {
        return attempt(error, [&] {
            const auto dir = locate(id);
            mods::Manifest m;
            std::string reason;
            const auto doc = manifest(dir / mods::kManifestName);
#ifdef CANE_MOBILE_GUEST
            if (doc.value("format_version", 0) == 3) {
                require(!enabled, "Review mod");
                ui::modguest::disable(root, id);
                return;
            }
#endif
            if (!mods::manifestFromJson(doc, m, reason))
                throw std::runtime_error(reason);
            if (enabled) {
                if (!mods::validateEntry(dir, m, reason)) throw std::runtime_error(reason);
                reason = mismatch(m);
                require(reason.empty(), reason);
            }
            const auto to = dir.parent_path() / pathOf(enabled ? id : id + ".disabled");
            if (to != dir) fs::rename(dir, to);
        });
    }
    bool uninstall(const std::string& id, std::string& error,
                   [[maybe_unused]] const std::optional<std::string>& reviewedDigest = {},
                   bool* cleanupPending = nullptr) {
        if (cleanupPending) *cleanupPending = false;
        return attempt(error, [&] {
            const auto dir = locate(id);
            if (id == kJetpack) mark(statusDir() / kJetpack);
#ifdef CANE_BUNDLED_SHADER_ENGINE
            if (id == kShaderEngine) markShader(statusDir() / kShaderEngine);
#endif
            const auto doc = manifest(dir / mods::kManifestName);
#ifdef CANE_MOBILE_GUEST
            // Bind removal to the files shown before confirmation, including a change of package type.
            if (reviewedDigest || doc.value("format_version", 0) == 3) {
                require(reviewedDigest && !reviewedDigest->empty() && doc.value("format_version", 0) == 3,
                        "The package has changed. Refresh the mod list.");
                const bool pending = ui::modguest::retire(root, id, *reviewedDigest);
                if (cleanupPending) *cleanupPending = pending;
                return;
            }
#endif
            for (const auto& child : fs::recursive_directory_iterator(dir)) {
                const auto type = kind(child.path());
                require(type == fs::file_type::regular || type == fs::file_type::directory,
                        "Remove links or special files from this mod first.");
            }
            // Revoke permission, but retain user preferences, progress and saves.
            const auto cover = doc.value("format_version", 0) == 3 ? sidecar("covers", id + ".png") : fs::path{};
            Temp removed(dir.parent_path());
            revoke(id);
            fs::rename(dir, removed.path / "removed");
            if (!cover.empty()) fs::remove(cover);
            fs::remove_all(removed.path);
            removed.path.clear();
        });
    }
};
} // namespace cane::sly3mods
