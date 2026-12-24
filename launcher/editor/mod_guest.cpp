#include "mod_guest.h"

#include <stdexcept>

#ifndef SLY_RUNTIME_BEHAVIOR

namespace cane::ui::modguest {
namespace {
[[noreturn]] void unavailable() { throw std::runtime_error("Mods with program code do not run on this device."); }
}
Review::~Review() = default;
bool supported() { return false; }
std::shared_ptr<Review> reviewArchive(const std::filesystem::path&, const std::filesystem::path&, const std::string&) { unavailable(); }
std::shared_ptr<Review> reviewInstalled(const std::filesystem::path&, const std::string&, const std::string&) { unavailable(); }
void approve(const std::filesystem::path&, Review&) { unavailable(); }
void disable(const std::filesystem::path&, const std::string&) { unavailable(); }
std::map<std::string, State> list(const std::filesystem::path&, const std::string&) { return {}; }
}  // namespace cane::ui::modguest

#else

#include "mod_archive.h"
#include "../../Sly3-Release/runtime/library_reader.h"

namespace cane::ui::modguest {
namespace {

namespace fs = std::filesystem;
namespace library = slyforge::library;
namespace config = cane::mods::config;
namespace zip = cane::mods::archive_detail;

// Program code, levels and private assets have their own, smaller limits. This only bounds the unpacking.
constexpr std::uintmax_t kUnpackedLimit = 64 * 1024 * 1024;
constexpr std::uintmax_t kCoverLimit = 4 * 1024 * 1024;
constexpr const char* kCover = "cover.png";

// The reader reports with plain strings.
template <class F> auto checked(F&& f) {
    try { return f(); }
    catch (const char* reason) { throw std::runtime_error(reason); }
}

fs::path libraryRoot(const fs::path& mods, bool create) {
    const auto absolute = fs::absolute(mods).lexically_normal();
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

void fill(Review& review, const fs::path& folder, const std::string& region) {
    const auto contents = checked([&] { return library::readContents(folder, review.id, nullptr); });
    const auto& pkg = contents.package;
    const auto& manifest = contents.manifest;
    review.name = manifest.at("name").get<std::string>();
    review.version = pkg.version;
    review.author = manifest.at("author").get<std::string>();
    review.description = manifest.at("description").get<std::string>();
    review.digest = pkg.digest;
    review.permissions = manifest.at("permissions").get<std::vector<std::string>>();
    review.regions = contents.regions;
    review.runsHere = contents.runsOn(region);
    for (const auto& part : pkg.levelParts) {
        const auto world = part.index.substr(0, part.index.rfind('/'));
        const auto name = world.substr(world.rfind('/') + 1);
        if (std::find(review.levels.begin(), review.levels.end(), name) == review.levels.end()) review.levels.push_back(name);
    }
    for (const auto& dependency : pkg.dependencies) review.needs.emplace_back(dependency.id, dependency.version);
}

// The folder of an installed format 3 package, or empty. A package of another format with this id is an error.
fs::path installedFolder(const fs::path& root, const std::string& id) {
    const auto packages = root / "Packages";
    if (!fs::exists(packages)) return {};
    const auto folder = packages / id;
    if (fs::exists(fs::symlink_status(folder))) {
        const auto manifest = checked([&] { return slyforge::GuestJson(slyforge::ReadGuestFile(folder / "mod.json", 65536)); });
        if (manifest.value("format_version", nlohmann::json()) == 3) return folder;
    }
    if (zip::idInstalled(packages, id)) throw std::runtime_error("A different mod package with ID " + id + " is already installed.");
    return {};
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

void install(const fs::path& root, Review& review) {
    const auto packages = root / "Packages";
    config::ensureDirectory(packages);
    const auto old = installedFolder(root, review.id);
    const auto live = packages / review.id;
    // An approval belongs to the exact files. It goes first: whatever happens next, no unreviewed files run.
    removeGrant(root, review.id);
    fs::path retired;
    if (!old.empty()) {
        retired = uniqueFolder(stateFolder(root, "stage"), "old-") / review.id;
        fs::rename(old, retired);
    }
    std::error_code failed;
    fs::rename(review.staged, live, failed);
    if (failed) {
        std::error_code ignored;
        if (!retired.empty()) fs::rename(retired, live, ignored);
        throw std::runtime_error("Cannot install the mod package: " + failed.message());
    }
    std::error_code ignored;
    fs::remove(review.staged.parent_path(), ignored);
    review.staged.clear();
    if (!retired.empty()) fs::remove_all(retired.parent_path(), ignored);
    if (!review.cover.empty()) {
        const auto file = stateFolder(root, "covers") / (review.id + ".png");
        config::writeAtomic(file, {review.cover.data(), review.cover.size()});
    }
}

}  // namespace

Review::~Review() {
    if (staged.empty()) return;
    std::error_code ignored;
    fs::remove_all(staged.parent_path(), ignored);
}

bool supported() { return true; }

std::shared_ptr<Review> reviewArchive(const fs::path& archive, const fs::path& mods, const std::string& region) {
    zip::Contents contents;
    zip::open(contents, archive);
    if (contents.total > kUnpackedLimit) throw std::runtime_error("The mod package is too large.");
    const auto manifest = checked([&] {
        return slyforge::GuestJson({contents.manifest.begin(), contents.manifest.end()});
    });
    auto review = std::make_shared<Review>();
    review->id = manifest.at("id").get<std::string>();
    if (!library::validId(review->id)) throw std::runtime_error("Invalid mod id.");

    const auto root = libraryRoot(mods, true);
    const auto installed = installedFolder(root, review->id);
    review->staged = uniqueFolder(stateFolder(root, "stage"), "new-") / review->id;
    fs::create_directory(review->staged);
    zip::unpack(contents, review->staged);
    // The picture belongs to the launcher. It is no part of the package the game checks.
    const auto cover = review->staged / kCover;
    if (fs::exists(cover)) {
        if (fs::file_size(cover) > kCoverLimit) throw std::runtime_error("The mod's picture is too large.");
        std::ifstream in(cover, std::ios::binary);
        review->cover.assign(std::istreambuf_iterator<char>(in), {});
        in.close();
        fs::remove(cover);
    }
    fill(*review, review->staged, region);
    review->replaces = !installed.empty();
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
    const auto root = libraryRoot(mods, false);
    if (!review.staged.empty()) install(root, review);
    const auto contents = checked([&] { return library::readContents(root / "Packages" / review.id, review.id, nullptr); });
    if (contents.package.digest != review.digest) throw std::runtime_error("The mod's files changed. Review it again.");
    const auto file = stateFolder(root, "grants") / (review.id + ".json");
    config::writeAtomic(file, library::grantFor(contents).dump());
}

void disable(const fs::path& mods, const std::string& id) {
    if (!library::validId(id)) throw std::runtime_error("Invalid mod id.");
    removeGrant(libraryRoot(mods, false), id);
}

std::map<std::string, State> list(const fs::path& mods, const std::string& region) {
    std::map<std::string, State> states;
    const auto root = libraryRoot(mods, false);
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(root / "Packages", ec)) {
        const auto id = cane::mods::utf8Of(entry.path().filename());
        if (!entry.is_directory(ec) || !library::validId(id)) continue;
        states[id];
        if (!fs::exists(grantFile(root, id), ec)) continue;
        try {
            if (!library::load(root, id, region.c_str()).id.empty()) states[id].approved = true;
        } catch (const char*) {   // changed since its approval: it does not run, and must be reviewed again
        } catch (const std::exception&) {
        }
    }
    for (const auto& package : library::discover(root, region.c_str())) states[package.id].runs = true;
    return states;
}

}  // namespace cane::ui::modguest
#endif
