// Build with C++20, the launcher include paths and its miniz object.
// Pass a format 3 .sly3mod and an empty scratch directory. On Windows,
// optionally pass a test profile's Mods directory and its enabled PAL ID
// to check the real SlyForge library placed beside the test executable.
#include "../launcher/editor/mod_sdk.h"
#include <iostream>

namespace sdk = cane::ui::modsdk;
namespace fs = std::filesystem;

static void check(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
}

int main(int argc, char** argv) try {
    check(argc == 3 || argc == 5, "Expected package, empty directory and optional Mods path and ID");
    const auto root = fs::absolute(argv[2]);
    check(fs::is_directory(root) && fs::is_empty(root), "Use an empty scratch directory");
    const auto package = fs::absolute(argv[1]);
    bool review = false;
    try {
        cane::mods::importArchive(package, root, "sly3", "Europe", 1);
    } catch (const cane::mods::SdkReviewRequired& request) {
        review = request.archive == package;
    }
    check(review && fs::is_empty(root), "Format 3 must reach review before extraction");

    const auto list = R"([
        {"Id":"enabled","Enabled":true,"Regions":["Europe"],"ActiveRegions":["Europe"]},
        {"Id":"disabled","Enabled":false,"Regions":["Europe"],"ActiveRegions":[]},
        {"Id":"blocked","Enabled":true,"Regions":["Europe","USA"],"ActiveRegions":["USA"]},
        {"Id":"../outside","Enabled":false,"Regions":["Europe"],"ActiveRegions":[]}
    ])";
    const auto pal = sdk::readList(list, "Europe");
    const auto usa = sdk::readList(list, "USA");
    check(pal.status == sdk::Status::Done && pal.enabled.size() == 2 &&
          pal.enabled.at("enabled") && !pal.enabled.at("disabled"), "Wrong PAL switches");
    check(usa.status == sdk::Status::Done && usa.enabled.size() == 1 &&
          usa.enabled.at("blocked"), "Wrong USA switches");
    check(sdk::readList("[{}]", "Europe").status == sdk::Status::Failed, "Incomplete SDK response");
    check(!sdk::validId("demo.disabled") && !sdk::validId("..") &&
          !sdk::validId("bad/name") && !sdk::validId("NUL"), "Invalid package name");
#ifdef _WIN32
    if (argc == 5) {
        const auto result = sdk::run({sdk::Action::List, fs::absolute(argv[3]), "Europe", {}, {}}, std::atomic<bool>{false});
        check(result.status == sdk::Status::Done && result.enabled.at(argv[4]), "Bundled CLI status mismatch");
    }
#endif
    std::cout << "Sly 3 package routing and permissions passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
