#include "mod_guest.h"

#include <stdexcept>

#ifndef SLY_RUNTIME_BEHAVIOR

namespace cane::ui::modguest {
namespace {
[[noreturn]] void unavailable() { throw std::runtime_error("Mods with program code do not run on this device."); }
}
Review::~Review() = default;
bool supported() { return false; }
std::shared_ptr<Review> reviewArchive(const std::filesystem::path&, const std::filesystem::path&, const std::string&, bool) { unavailable(); }
std::shared_ptr<Review> reviewInstalled(const std::filesystem::path&, const std::string&, const std::string&) { unavailable(); }
void approve(const std::filesystem::path&, Review&) { unavailable(); }
void disable(const std::filesystem::path&, const std::string&) { unavailable(); }
bool retire(const std::filesystem::path&, const std::string&, const std::string&) { unavailable(); }
std::map<std::string, State> list(const std::filesystem::path&, const std::string&) { return {}; }
}  // namespace cane::ui::modguest

#else

#include "mod_archive.h"
#include "../../Sly3-Release/runtime/library_reader.h"
#include "../../platform/install.h"
#include "../../platform/shader_packs.h"

namespace cane::ui::modguest {
namespace {

namespace fs = std::filesystem;
namespace library = slyforge::library;
namespace config = cane::mods::config;
namespace zip = cane::mods::archive_detail;

// Program code, levels and private assets have their own, smaller limits. This only bounds the unpacking.
constexpr std::uintmax_t kUnpackedLimit = 64 * 1024 * 1024;
constexpr std::uintmax_t kLevelPackageLimit = library::levelTotalLimit + 32 * 1024 * 1024;
constexpr std::uintmax_t kCoverLimit = 4 * 1024 * 1024;
constexpr const char* kCover = "cover.png";

// The reader reports with plain strings.
template <class F> auto checked(F&& f) {
    try { return f(); }
    catch (const char* reason) { throw std::runtime_error(reason); }
}

fs::path libraryRoot(const fs::path& mods, bool create) {
#ifdef __SWITCH__
    if (!cane::sly3mods::sdPath(mods)) throw std::runtime_error("Invalid SD mod library.");
    const auto absolute = mods;
#else
    const auto absolute = fs::absolute(mods).lexically_normal();
#endif
    if (create) fs::create_directories(absolute);
    return config::realFolder(absolute);
}

fs::path stateFolder(const fs::path& root, const char* name) {
    config::ensureDirectory(root / ".slyforge");
    const auto folder = root / ".slyforge" / name;
    config::ensureDirectory(folder);
    return folder;
}

fs::path grantFile(const fs::path& root, const std::string& id) { return root / ".slyforge" / "grants" / (id + ".json"); }

// Serialize native changes with the SDK's own writer.
fs::path libraryLock(const fs::path& root) {
    config::ensureDirectory(root / ".slyforge");
    const auto path = root / ".slyforge" / "library.lock";
    if (fs::exists(fs::symlink_status(path))) {
        config::safePath(path);
        config::require(fs::is_regular_file(path) && fs::hard_link_count(path) == 1, "Invalid mod library lock.");
    }
    return path;
}

bool granted(const fs::path& root, const library::Contents& contents) {
    const auto file = grantFile(root, contents.package.id);
    return fs::exists(fs::symlink_status(file)) &&
           slyforge::GuestJson(slyforge::ReadGuestFile(file, 4096)) == library::grantFor(contents);
}

bool supportsLaunch(const library::Package& package, const std::string& region) {
    return !package.seaLaunch || region == "Europe" || region == "USA";
}

// Check the exact module covered by the review digest. A regular guest
// can declare the same ID and permissions without shipping a look.
void verifyShaderEngine(const library::Contents& contents) {
    const auto& pkg = contents.package;
    if (pkg.kind != "hud" || !pkg.worldRead || !zip::shaderManifest(contents.manifest, slyforge::packs::engine))
        throw NotShader{};
    (void)slyforge::packs::embedded(pkg.module.data(), pkg.module.size());
}

void fill(Review& review, const fs::path& folder, const std::string& region, bool shaderOnly = false) {
    const auto contents = checked([&] { return library::readContents(folder, review.id, nullptr); });
    const auto& pkg = contents.package;
    const auto& manifest = contents.manifest;
#if defined(_WIN32) || defined(CANE_BUNDLED_SHADER_ENGINE)
    // Both import buttons, drops and re-enabling a disabled loader write
    // the same grant. Protect that slot even during a generic mod import.
    shaderOnly = shaderOnly || review.id == slyforge::packs::engine;
#endif
    if (shaderOnly) verifyShaderEngine(contents);
    review.name = manifest.at("name").get<std::string>();
    review.version = pkg.version;
    review.author = manifest.at("author").get<std::string>();
    review.description = manifest.at("description").get<std::string>();
    review.digest = pkg.digest;
    review.permissions = manifest.at("permissions").get<std::vector<std::string>>();
    review.regions = contents.regions;
    review.runsHere = contents.runsOn(region) && supportsLaunch(pkg, region);
    review.standalone = pkg.seaLaunch;
    for (const auto& part : pkg.levelParts) {
        const auto world = part.index.substr(0, part.index.rfind('/'));
        auto name = world.substr(world.rfind('/') + 1);
        if (!part.edition.empty()) name += " (" + part.edition + ")";
        if (std::find(review.levels.begin(), review.levels.end(), name) == review.levels.end()) review.levels.push_back(name);
    }
    if (!pkg.atmospheres.empty()) {
        for (const auto& edition : contents.regions) review.atmospheres.try_emplace(edition);
        for (const auto& entry : pkg.atmospheres)
            review.atmospheres.at(entry.edition).push_back(std::to_string(entry.record));
    }
    for (const auto& dependency : pkg.dependencies) review.needs.emplace_back(dependency.id, dependency.version);
}

// The caller must validate the complete folder with the game's reader.
fs::path installedFolder(const fs::path& root, const std::string& id) {
    const auto packages = root / "Packages";
    if (!fs::exists(fs::symlink_status(packages))) return {};
    config::safePath(packages);
    const auto folder = packages / id;
    if (fs::exists(fs::symlink_status(folder))) return folder;
    if (zip::idInstalled(packages, id)) throw std::runtime_error("A different mod package with ID " + id + " is already installed.");
    return {};
}

// Never infer ownership from a format number. readContents checks the id,
// exact inventory, links and digest, including assets for the other region.
std::string installedDigest(const fs::path& root, const std::string& id) {
    const auto folder = installedFolder(root, id);
    if (folder.empty()) return {};
    return checked([&] {
        const auto contents = library::readContents(folder, id, nullptr);
        const auto file = grantFile(root, id);
        if (fs::exists(fs::symlink_status(file))) {
            const auto bytes = slyforge::ReadGuestFile(file, 4096);
            try {
                config::require(slyforge::GuestJson(bytes) == library::grantFor(contents),
                                "The installed mod no longer matches its approval. Review it again.");
            } catch (const nlohmann::json::parse_error&) {
                // A damaged approval disables the package. Explicit review can repair it.
            }
        }
        return contents.package.digest;
    });
}

void removeGrant(const fs::path& root, const std::string& id) {
    const auto file = grantFile(root, id);
    if (!fs::exists(fs::symlink_status(file))) return;
    config::safePath(file.parent_path());
    fs::remove(file);
}

fs::path uniqueFolder(const fs::path& parent, const char* prefix) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned i = 0; i < 64; ++i) {
        const auto path = parent / (prefix + std::to_string(now) + "-" + std::to_string(i));
        if (fs::create_directory(path)) return path;
    }
    throw std::runtime_error("Cannot create a staging folder for the mod package.");
}

void verifyPackage(const fs::path& folder, const std::string& id, const std::string& digest) {
    checked([&] {
        const auto contents = library::readContents(folder, id, nullptr);
        config::require(contents.package.digest == digest, "The mod's files changed. Review it again.");
    });
}

// Each SDK rollback or interrupted update is empty or contains one complete
// package in a folder named after its digest. Never retire unrecognized data.
fs::path singleSnapshot(const fs::path& path) {
    config::safePath(path);
    fs::path found;
    for (const auto& entry : fs::directory_iterator(path)) {
        config::require(found.empty() && entry.is_directory(), "Unexpected mod snapshot.");
        found = entry.path();
    }
    return found;
}

fs::path verifySnapshot(const fs::path& path, const std::string& id) {
    const auto found = singleSnapshot(path);
    if (!found.empty()) verifyPackage(found, id, found.filename().string());
    return found;
}

// An interrupted update can leave the old package in pending before its
// replacement went live. Recover only that gap on a validated import retry.
// Retain the exact previous grant, including its absence for disabled mods.
std::string recoverMissingPackage(const fs::path& root, const std::string& id) {
    const auto pending = root / ".slyforge" / "pending" / id;
    if (!fs::exists(fs::symlink_status(pending))) return {};
    const FileLock lock(libraryLock(root));
    config::require(installedFolder(root, id).empty(), "The installed mod changed. Review it again.");
    if (!fs::exists(fs::symlink_status(pending))) return {};
    const auto snapshot = singleSnapshot(pending);
    if (snapshot.empty()) return {};
    const auto digest = snapshot.filename().string();
    checked([&] {
        const auto contents = library::readContents(snapshot, id, nullptr);
        config::require(contents.package.digest == digest, "The interrupted mod snapshot changed.");
        if (fs::exists(fs::symlink_status(grantFile(root, id))))
            config::require(granted(root, contents), "The interrupted mod does not match its approval.");
    });
    const auto live = root / "Packages" / id;
    config::ensureDirectory(live.parent_path());
    config::require(!fs::exists(fs::symlink_status(live)), "The installed mod changed. Review it again.");
    fs::rename(snapshot, live);
    return digest;
}

bool validCover(const std::vector<uint8_t>& bytes) {
    constexpr uint8_t header[] = {137,80,78,71,13,10,26,10,0,0,0,13,'I','H','D','R'};
    if (bytes.size() < 57 || !std::equal(std::begin(header), std::end(header), bytes.begin())) return false;
    const auto big = [&](size_t i) {
        return (uint32_t(bytes[i]) << 24) | (uint32_t(bytes[i+1]) << 16) | (uint32_t(bytes[i+2]) << 8) | bytes[i+3];
    };
    const auto w = big(16), h = big(20);
    if (!w || !h || w > 4096 || h > 4096 || w*h > 12*1024*1024) return false;
    bool pixels = false;
    for (size_t pos = 8; pos + 12 <= bytes.size();) {
        const auto size = big(pos);
        if (size > bytes.size() - pos - 12) return false;
        const std::string_view kind(reinterpret_cast<const char*>(bytes.data()+pos+4), 4);
        pos += 12 + size;
        if (kind == "IDAT" && size) pixels = true;
        if (kind == "IEND") return pixels && size == 0 && pos == bytes.size();
    }
    return false;
}

void writeApproval(const fs::path& root, const Review& review) {
    const auto contents = checked([&] { return library::readContents(root / "Packages" / review.id, review.id, nullptr); });
    config::require(contents.package.digest == review.digest, "The mod's files changed. Review it again.");
    const auto file = stateFolder(root, "grants") / (review.id + ".json");
    if (fs::exists(fs::symlink_status(file))) config::safePath(file);
    // approve() holds the exclusive library lock. A stale temporary grant
    // from a previous process must neither be reused nor block a new review.
    config::writeAtomic(file, library::grantFor(contents).dump(), true);
}

void install(const fs::path& root, Review& review) {
    const auto packages = root / "Packages";
    config::ensureDirectory(packages);
    const auto old = installedDigest(root, review.id);
    config::require(old == review.replacedDigest && review.replaces == !old.empty(),
                    "The installed mod changed. Review it again.");
    const auto live = packages / review.id;
    const auto metadata = root / ".slyforge";
    const auto pending = metadata / "pending" / review.id;
    if (fs::exists(fs::symlink_status(pending)))
        config::require(verifySnapshot(pending, review.id).empty(), "Finish the interrupted SlyForge update first.");

    // Keep recovery files outside the review's scratch directory. Cancelling
    // a review must never delete a backup if restoring a locked file failed.
    const auto stage = review.staged.parent_path();
    const auto backup = uniqueFolder(stateFolder(root, "stage"), "old-");
    std::vector<std::pair<fs::path, fs::path>> moves;
    std::vector<fs::path> created;
    const auto prepare = [&](const fs::path& path) {
        if (!fs::exists(fs::symlink_status(path))) created.push_back(path);
        config::ensureDirectory(path);
    };
    size_t moved = 0;
    std::error_code ignored;
    try {
        fs::path previous, snapshot;
        if (old != review.digest) {
            if (!old.empty()) {
                // Follow Studio's pending and rollback layout. A same-version
                // reinstall never rotates away the previous working build.
                const auto rollback = metadata / "rollback" / review.id;
                prepare(pending.parent_path());
                prepare(pending);
                prepare(rollback.parent_path());
                prepare(rollback);
                previous = verifySnapshot(rollback, review.id);
                snapshot = rollback / old;
                moves.emplace_back(live, pending / old);
            }
            moves.emplace_back(review.staged, live);
            if (!previous.empty()) moves.emplace_back(previous, backup / "previous");
            if (!snapshot.empty()) moves.emplace_back(pending / old, snapshot);
        }
        if (!review.cover.empty()) {
            const auto cover = metadata / "covers" / (review.id + ".png");
            prepare(cover.parent_path());
            if (fs::exists(fs::symlink_status(cover))) {
                checked([&] { slyforge::ReadGuestFile(cover, kCoverLimit); });   // (an earlier version kept pictures it did not check)
                moves.emplace_back(cover, backup / kCover);
            }
            config::writeAtomic(backup / "new.png", {review.cover.data(), review.cover.size()});
            moves.emplace_back(backup / "new.png", cover);
        }
        for (const auto& [from, to] : moves) {
            config::require(!fs::exists(fs::symlink_status(to)), "The mod library changed. Review it again.");
            fs::rename(from, to);
            ++moved;
        }
        if (!previous.empty()) verifyPackage(backup / "previous", review.id, previous.filename().string());
        if (!snapshot.empty()) verifyPackage(snapshot, review.id, old);
        // The game only accepts a matching digest. Leave the old grant in
        // place until the verified live package's atomic grant write commits.
        writeApproval(root, review);
    } catch (...) {
        bool restored = true;
        while (moved) {
            const auto& [from, to] = moves[--moved];
            try {
                if (fs::exists(fs::symlink_status(from))) { restored = false; continue; }
                fs::rename(to, from);
            } catch (const std::exception&) { restored = false; }
        }
        if (!restored)
            throw std::runtime_error("Could not restore every mod file. Recovery folder: " + cane::mods::utf8Of(backup));
        fs::remove_all(backup, ignored);
        for (auto it = created.rbegin(); it != created.rend(); ++it) fs::remove(*it, ignored);
        throw;
    }
    fs::remove_all(backup, ignored);
    if (old == review.digest) fs::remove_all(review.staged, ignored);
    fs::remove(stage, ignored);
    review.staged.clear();
}

}  // namespace

Review::~Review() {
    if (staged.empty()) return;
    std::error_code ignored;
    fs::remove_all(staged.parent_path(), ignored);
}

bool supported() { return true; }

std::shared_ptr<Review> reviewArchive(const fs::path& archive, const fs::path& mods, const std::string& region, bool shaderOnly) {
    zip::Contents contents;
    zip::open(contents, archive);
    const auto manifest = checked([&] {
        return slyforge::GuestJson({contents.manifest.begin(), contents.manifest.end()});
    });
    if (shaderOnly && !zip::shaderManifest(manifest, slyforge::packs::engine)) throw NotShader{};
    const auto unpackedLimit = manifest.contains("levelParts") ? kLevelPackageLimit : kUnpackedLimit;
    if (contents.total > unpackedLimit) throw std::runtime_error("The mod package is too large.");
    auto review = std::make_shared<Review>();
    review->id = manifest.at("id").get<std::string>();
    if (!library::validId(review->id)) throw std::runtime_error("Invalid mod id.");

    const auto root = libraryRoot(mods, true);
    review->replacedDigest = installedDigest(root, review->id);
    review->staged = uniqueFolder(stateFolder(root, "stage"), "new-") / review->id;
    fs::create_directory(review->staged);
    zip::unpack(contents, review->staged);
    // The picture belongs to the launcher. It is no part of the package the game checks.
    const auto cover = review->staged / kCover;
    if (fs::exists(cover)) {
        const auto bytes = checked([&] { return slyforge::ReadGuestFile(cover, kCoverLimit); });
        config::require(validCover(bytes), "Invalid mod picture.");
        review->cover.assign(bytes.begin(), bytes.end());
        fs::remove(cover);
    }
    fill(*review, review->staged, region, shaderOnly);
    if (review->replacedDigest.empty())
        review->replacedDigest = recoverMissingPackage(root, review->id);
    review->replaces = !review->replacedDigest.empty();
    return review;
}

std::shared_ptr<Review> reviewInstalled(const fs::path& mods, const std::string& id, const std::string& region) {
    if (!library::validId(id)) throw std::runtime_error("Invalid mod id.");
    auto review = std::make_shared<Review>();
    review->id = id;
    const auto folder = installedFolder(libraryRoot(mods, false), id);
    if (folder.empty()) throw std::runtime_error("The mod is no longer installed.");
    fill(*review, folder, region);
    return review;
}

void approve(const fs::path& mods, Review& review) {
    config::require(library::validId(review.id) && review.runsHere, "Invalid mod or region.");
    const auto root = libraryRoot(mods, false);
    const FileLock lock(libraryLock(root));
    if (!review.staged.empty()) {
        const auto stage = review.staged.parent_path();
        config::require(stage.parent_path() == root / ".slyforge" / "stage" &&
                        review.staged.filename() == review.id, "The mod library changed. Review it again.");
        // The SD card or package may have changed while the review was open.
        verifyPackage(review.staged, review.id, review.digest);
        install(root, review);
    } else writeApproval(root, review);
}

void disable(const fs::path& mods, const std::string& id) {
    if (!library::validId(id)) throw std::runtime_error("Invalid mod id.");
    const auto root = libraryRoot(mods, false);
    const FileLock lock(libraryLock(root));
    removeGrant(root, id);
}

std::map<std::string, State> list(const fs::path& mods, const std::string& region) {
    std::map<std::string, State> states;
    const auto root = libraryRoot(mods, false);
    const auto packages = root / "Packages";
    if (!fs::exists(packages)) return states;
    config::safePath(packages);
    // Removal has no selected disc. It still needs every approved dependent.
    const auto approvals = region.empty() ? library::Approvals{} : library::reviewApprovals(root, region.c_str());
    for (const auto& entry : fs::directory_iterator(packages)) {
        const auto id = cane::mods::utf8Of(entry.path().filename());
        if (!entry.is_directory() || !library::validId(id)) continue;
        auto& state = states[id];
        try {
            // Disabled and other-disc packages also need a verified digest for removal.
            const auto contents = library::readContents(entry.path(), id, nullptr);
            const auto& pkg = contents.package;
            state.digest = pkg.digest;
            state.standalone = pkg.seaLaunch;
            state.levelParts = !pkg.levelParts.empty();
#if defined(_WIN32) || defined(CANE_BUNDLED_SHADER_ENGINE)
            // Inspect the loader once on the inventory worker. A damaged
            // module must remain visible for disabling and removal.
            if (!region.empty() && pkg.id == slyforge::packs::engine) {
                try {
                    verifyShaderEngine(contents);
                    state.shaderEngine = true;
                } catch (const std::exception&) {}
            }
#endif
            if (!granted(root, contents)) continue;
            for (const auto& dep : pkg.dependencies) state.dependencies.push_back(dep.id);
            const auto found = approvals.find(id);
            state.approved = found != approvals.end() && supportsLaunch(pkg, region);
            state.runs = state.approved && found->second;
            state.sea = state.runs && pkg.seaLaunch;
        } catch (const char*) {  // Unknown, damaged or changed packages never count as approved.
        } catch (const std::exception&) {
        }
    }
    return states;
}

bool retire(const fs::path& mods, const std::string& id, const std::string& digest) {
    config::require(library::validId(id), "Invalid mod id.");
    const auto root = libraryRoot(mods, false);
    const FileLock lock(libraryLock(root));
    const auto live = root / "Packages" / id;
    verifyPackage(live, id, digest);
    for (const auto& [other, state] : list(root, {}))
        if (std::find(state.dependencies.begin(), state.dependencies.end(), id) != state.dependencies.end())
            throw std::runtime_error("Disable " + other + " before removing this mod.");

    // Match the SDK's removal transaction. Keep saves, settings and progress.
    const auto metadata = root / ".slyforge";
    std::vector<std::pair<fs::path, std::string>> moves;
    const auto grant = grantFile(root, id);
    if (fs::exists(fs::symlink_status(grant))) {
        checked([&] {
            config::require(slyforge::GuestJson(slyforge::ReadGuestFile(grant, 4096)).at("id") == id,
                            "Unexpected approval owner.");
        });
        moves.emplace_back(grant, "grant.json");
    }
    const auto cover = metadata / "covers" / (id + ".png");
    if (fs::exists(fs::symlink_status(cover))) {
        checked([&] { slyforge::ReadGuestFile(cover, kCoverLimit); });   // (an earlier version kept pictures it did not check)
        moves.emplace_back(cover, kCover);
    }
    for (const auto* bucket : {"rollback", "pending"}) {
        const auto path = metadata / bucket / id;
        if (!fs::exists(fs::symlink_status(path))) continue;
        verifySnapshot(path, id);
        moves.emplace_back(path, bucket);
    }
    moves.emplace_back(live, "package");
    const auto retired = uniqueFolder(metadata, "retired-");
    size_t moved = 0;
    try {
        for (const auto& [from, to] : moves) {
            fs::rename(from, retired / to);
            ++moved;
        }
        verifyPackage(retired / "package", id, digest);
    } catch (...) {
        // Restore the approval last, after restoring the package itself.
        while (moved) {
            const auto& [from, to] = moves[--moved];
            fs::rename(retired / to, from);
        }
        fs::remove(retired);
        throw;
    }
    std::error_code pending;
    fs::remove_all(retired, pending);
    return bool(pending);
}

}  // namespace cane::ui::modguest
#endif
