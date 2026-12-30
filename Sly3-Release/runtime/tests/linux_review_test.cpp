// Launcher's real package review -> game's library -> metered interpreter, without game assets.
#include "../../../launcher/editor/mod_guest.h"
#include "../library_reader.h"
#include "../guest.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <unistd.h>

namespace fs = std::filesystem;
namespace review = cane::ui::modguest;
namespace library = slyforge::library;

namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Scratch {
    fs::path root;
    explicit Scratch(const fs::path& build) {
        auto pattern = (fs::canonical(build) / "sly3 review XXXXXX").string();
        check(mkdtemp(pattern.data()) != nullptr, "creating private test profile");
        root = pattern;
    }
    ~Scratch() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

void exercise(const fs::path& archive, const fs::path& mods, const char* edition, const char* other) {
    using namespace slyforge;
    const auto candidate = review::reviewArchive(archive, mods, edition);
    check(candidate->runsHere && candidate->id == "outback-survey-jetpack", "reviewing Jetpack");
    const auto& id = candidate->id;
    const auto real = fs::canonical(mods);
    check(library::discover(real, edition).empty(), "unapproved package ran");
    review::approve(mods, *candidate);
    check(review::list(mods, edition).at(id).runs, "launcher did not recognize its grant");
    check(library::discover(real, other).empty(), "regional package admitted on wrong edition");
    auto packages = library::discover(real, edition);
    check(packages.size() == 1, "game did not recognize launcher grant");
    auto& package = packages.front();
    check(package.id == id && package.digest == candidate->digest && package.kind == "ability" &&
          package.extended && package.panel, "unexpected behavior contract");

    Host host;
    Guest guest(host);
    check(host.start() == Status::Ok && host.loadWorld(8) == Status::Ok &&
          host.beginFrame() == Status::Ok, "starting host");
    constexpr auto rights = Basic | AbilityControl | HudPanel;
    check(!guest.load(package.module, rights, Basic), "missing permissions accepted");
    check(guest.load(std::move(package.module), rights, rights), "loading approved module");
    check(guest.registration(false) && guest.update(1.f / 60.f), "running approved module");
    check(guest.shutdown() && host.endFrame() == Status::Ok && host.unloadWorld() == Status::Ok,
          "closing guest world");

    // A symlink above the library is normal on Linux. Links within the library
    // must not redirect either permissions or code, even to identical bytes.
    const auto grant = real / ".slyforge/grants" / (id + ".json");
    const auto copy = real / "saved.json";
    fs::rename(grant, copy);
    fs::create_symlink(copy, grant);
    check(library::discover(real, edition).empty(), "linked grant accepted");
    fs::remove(grant);
    fs::rename(copy, grant);
    const auto module = real / "Packages" / id / "binaries/main.wasm";
    const auto code = real / "saved.wasm";
    fs::rename(module, code);
    fs::create_symlink(code, module);
    check(library::discover(real, edition).empty(), "linked module accepted");
    fs::remove(module);
    fs::rename(code, module);
    check(library::discover(real, edition).size() == 1, "restored package unavailable");
    review::disable(mods, id);
    check(library::discover(real, edition).empty() && !review::list(mods, edition).at(id).approved,
          "disabled module still active");
    std::printf("%s: native review, grant, WAMR registration, frame, link rejection and disable passed\n", edition);
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 3 || !review::supported()) return 2;
    Scratch scratch(argv[1]);
    const auto profile = scratch.root / "profile";
    const auto link = scratch.root / "linked profile";
    fs::create_directory(profile);
    fs::create_directory_symlink(profile, link);
    const fs::path samples(argv[2]);
    exercise(samples / "PAL/dist/outback-survey-jetpack.sly3mod", link / "Mods", "Europe", "USA");
    exercise(samples / "USA/dist/outback-survey-jetpack.sly3mod", link / "Mods", "USA", "Europe");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
} catch (const char* reason) {
    std::fprintf(stderr, "%s\n", reason);
    return 1;
}
