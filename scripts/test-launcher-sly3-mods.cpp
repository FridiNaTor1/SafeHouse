// Build with C++20, the launcher include paths and its miniz object.
// Pass a format 3 .sly3mod and an empty scratch directory. On Windows,
// optionally pass a test profile's Mods directory and its enabled PAL ID
// to check the real SlyForge library placed beside the test executable.
#include "../launcher/editor/mod_sdk.h"
#include "../launcher/editor/mod_removal.h"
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
    check(pal.status == sdk::Status::Done && pal.enabled.size() == 3 &&
          pal.enabled.at("enabled") && !pal.enabled.at("disabled"), "Wrong PAL switches");
    check(pal.enabled.at("blocked") && pal.blocked == std::vector<std::string>{"blocked"},
          "A blocked PAL grant must remain switchable");
    check(usa.status == sdk::Status::Done && usa.enabled.size() == 1 &&
          usa.enabled.at("blocked") && usa.blocked.empty(), "Wrong USA switches");
    check(sdk::readList(R"([{"Id":"invalid","Enabled":false,"Regions":["Europe"],"ActiveRegions":["Europe"]}])",
                        "Europe").status == sdk::Status::Failed, "Active package without permission");
    check(sdk::readList("[{}]", "Europe").status == sdk::Status::Failed, "Incomplete SDK response");
    check(!sdk::validId("demo.disabled") && !sdk::validId("..") &&
          !sdk::validId("bad/name") && !sdk::validId("NUL"), "Invalid package name");
    const std::string digest(64, 'A');
    auto active = nlohmann::json::parse(list);
    for (auto& entry : active) {
        entry["Digest"] = digest;
        entry["Launch"] = "sea";
        entry["Abi"] = "0.1";
    }
    active[0]["Dependencies"] = {{{"Id","library"}}};
    auto eligible = sdk::readList(active.dump(), "Europe");
    check(eligible.sea == std::set<std::string>{"enabled"} && eligible.digests.size() == 3 &&
          eligible.dependents.at("library") == "enabled", "Unapproved or wrong-region launch");
    check(eligible.enabled.at("blocked") && eligible.blocked == std::vector<std::string>{"blocked"},
          "A blocked standalone grant must remain switchable");
    check(sdk::readList(active.dump(), "USA").sea == std::set<std::string>{"blocked"},
          "Only the running US package can launch");
    active[0].erase("Digest");
    check(sdk::readList(active.dump(), "Europe").sea.empty(), "Standalone launch without a digest");
    active[0]["Digest"] = digest;
    active[0]["Abi"] = "behavior.2";
    check(sdk::readList(active.dump(), "Europe").sea.empty(), "Behavior mod must not launch sea");
    active[0]["Digest"] = "../invalid";
    check(sdk::readList(active.dump(), "Europe").status == sdk::Status::Failed, "Unsafe digest");
    const sdk::Request removal{sdk::Action::Remove, root, "Europe", "enabled", {}, {}, digest};
    nlohmann::json response{{"Removed",true},{"Id","enabled"},{"Digest",digest},{"CleanupPending",true}};
    auto result = sdk::readRemoval(response.dump(), removal);
    check(result.status == sdk::Status::Done && result.cleanupPending, "Delayed cleanup lost");
    response["Digest"] = std::string(64, '0');
    check(sdk::readRemoval(response.dump(), removal).status == sdk::Status::Failed, "Unexpected removal digest");

    namespace legacy = cane::ui::modremoval;
    const auto mods = root / "Mods", folder = mods / "Packages/demo";
    fs::create_directories(folder);
    cane::mods::Manifest sample;
    std::string error;
    sample.id = "demo";
    sample.game = "sly3";
    sample.dir = folder;
    check(cane::mods::writeManifest(sample, error), "Could not create fixture");
    const auto legacyReview = legacy::reviewLegacy(mods, folder, sample.id, sample.game);
    check(!legacyReview.empty() && legacy::reviewLegacy(mods, folder, "other", sample.game).empty() &&
          legacy::reviewLegacy(mods, folder, sample.id, "sly2").empty() &&
          legacy::reviewLegacy(root, folder, sample.id, sample.game).empty(), "Wrong legacy target");
    sample.version = "2.0.0";
    check(cane::mods::writeManifest(sample, error) &&
          !legacy::retireLegacy(mods, folder, sample.id, sample.game, legacyReview), "Stale legacy review");
    const auto changed = legacy::reviewLegacy(mods, folder, sample.id, sample.game);
    auto consumer = sample;
    consumer.id = "consumer";
    consumer.dir = folder.parent_path() / consumer.id;
    consumer.dependencies.push_back({"demo", ""});
    check(cane::mods::writeManifest(consumer, error) &&
          !legacy::retireLegacy(mods, folder, sample.id, sample.game, changed), "Dependent legacy package");
    fs::rename(consumer.dir, folder.parent_path() / "consumer.disabled");
    std::error_code linkError;
    fs::create_hard_link(folder / "mod.json", root / "foreign.json", linkError);
    if (!linkError) {
        check(!legacy::retireLegacy(mods, folder, sample.id, sample.game, changed), "Linked manifest");
        fs::remove(root / "foreign.json");
    }
    check(legacy::retireLegacy(mods, folder, sample.id, sample.game, changed) &&
          !fs::exists(folder) && fs::is_directory(mods / "Removed"), "Confirmed legacy retirement");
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
