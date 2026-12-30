// Run against generated guest and native sample objects. Use an isolated, empty scratch folder.
#include "sly3_mod_library.h"
#if defined(CANE_MOBILE_GUEST) || defined(CANE_BUNDLED_SHADER_ENGINE)
#include "../../Sly3-Release/runtime/library_reader.h"
#endif
#include <iostream>

namespace fs = std::filesystem;
using namespace cane::sly3mods;
static size_t checks;
static std::string err;
static void check(bool result, const char* message) {
    ++checks;
    if (!result) throw std::runtime_error(std::string(message) + " " + err);
}
static void file(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), data.size());
    out.close();
    check(bool(out), "write fixture");
}
static std::string get(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
#ifdef CANE_BUNDLED_SHADER_ENGINE
static void checkShaderEngine(const fs::path& base) {
    namespace guest = cane::ui::modguest;
    for (const std::string region : {"Europe", "USA"}) {
        const auto root = base / region / "Mods";
        const auto package = root / "Packages" / kShaderEngine;
        const auto marker = root / ".samples" / kShaderEngine;
        const auto grant = root / ".slyforge" / "grants" / "shader-engine.json";
        const auto selection = root / ".slyforge" / "shader-engine.json";
        const auto personal = root / "ShaderPacks" / "custom" / "post.frag";
        const auto save = root.parent_path() / "Saves" / "slot1.sav";
        const std::string prefs = R"({"selected":"custom","watch":true,"mix":42})";
        file(selection, prefs);
        file(personal, "custom source");
        file(save, "save data");
        Library lib(root, region, 3);
        check(lib.seed(err) && fs::is_regular_file(marker) && !fs::exists(grant) &&
              fs::is_regular_file(package / "binaries" / "main.wasm") && !fs::exists(package / "cover.png") &&
              fs::is_regular_file(root / "Packages" / kJetpack / "mod.json"), "offer both samples");
        const auto originals = root / "ShaderPacks";
        size_t count = 0;
        for (const auto& source : bundledShaderFiles()) {
            const auto body = get(originals / source.profile / source.name);
            check(!body.empty() && body == std::string(reinterpret_cast<const char*>(source.bytes.data()),
                                                        source.bytes.size()), "exact bundled profile");
            ++count;
        }
        check(count == 5 && shaderSamplesOffered(root / ".samples"), "adaptive and weather assets");
        const auto edited = originals / "venice-adaptive" / "post.frag";
        file(edited, "user edits");
        fs::remove_all(originals / "venice-weather");
        check(lib.seed(err) && get(edited) == "user edits" && !fs::exists(originals / "venice-weather"),
              "never replace an edit or reinstall a removed look");
        const auto original = get(package / "mod.json");
        const auto items = lib.list(err);
        check(err.empty() && std::any_of(items.begin(), items.end(), [](const Item& m) {
            return m.id == kShaderEngine && m.bundled && !m.enabled && m.cover.empty();
        }), "shader starts off");
        check(slyforge::library::discover(fs::canonical(root), region.c_str()).empty(),
              "no bundled code runs before consent");
        auto review = guest::reviewInstalled(root, kShaderEngine, region);
        check(review && review->runsHere && !review->digest.empty() && review->staged.empty(),
              "shader can be reviewed");
        const auto digest = review->digest;
        review.reset();
        check(lib.seed(err) && !fs::exists(grant) && !lib.setEnabled(kShaderEngine, true, err),
              "cancelling review keeps shader off");
#ifdef CANE_MOBILE_GUEST
        check(lib.prepareEnable(kShaderEngine, review, err) && lib.approve(review, err), "approve on handheld");
#else
        review = guest::reviewInstalled(root, kShaderEngine, region);
        guest::approve(root, *review);
#endif
        const auto approved = get(grant);
        const auto other = region == "USA" ? "Europe" : "USA";
        const auto running = slyforge::library::discover(fs::canonical(root), other);
        check(!approved.empty() && running.size() == 1 && running.front().id == kShaderEngine &&
              running.front().kind == "hud" && running.front().worldRead && running.front().digest == digest,
              "the approved loader works across editions");
        check(lib.seed(err) && get(grant) == approved && get(package / "mod.json") == original,
              "preserve approved engine");
        // Simulate an upgrade after external removal, with an exact matching
        // grant still on disk. A matching module would otherwise run instantly.
        const auto detached = root.parent_path() / "detached";
        fs::rename(package, detached);
        check(fs::remove(marker) && lib.seed(err) && !fs::exists(package) && get(grant) == approved &&
              fs::is_regular_file(marker), "never revive a stale shader grant");
        fs::rename(detached, package);
        check(lib.uninstall(kShaderEngine, err, digest) && !fs::exists(grant) &&
              Library(root, other, 3).seed(err) && !fs::exists(package), "shader removal persists across regions");
        check(get(selection) == prefs && get(personal) == "custom source" && get(save) == "save data" &&
              fs::is_regular_file(root / "Packages" / kJetpack / "mod.json"), "preserve profile and Astra");
    }
    for (const std::string name : {"shader-engine", "shader-engine.disabled", "renamed", "pending", "rollback"}) {
        const auto root = base / name / "Mods";
        const auto path = (name == "pending" || name == "rollback") ?
            root / ".slyforge" / name / kShaderEngine : root / "Packages" / name;
        const std::string contents = R"({"game":"sly3","id":"shader-engine","format":"safehouse-mod"})";
        file(path / "mod.json", contents);
        file(root / ".samples" / kJetpack, "already offered");
        Library lib(root, "Europe v1.00", 3);
        check(lib.seed(err) && get(path / "mod.json") == contents &&
              !fs::exists(root / "Packages" / kShaderEngine / "binaries") &&
              !fs::exists(root / ".slyforge" / "shader-engine.json") &&
              !fs::exists(root / ".slyforge" / "grants" / "shader-engine.json") &&
              fs::is_regular_file(root / ".samples" / kShaderEngine),
              "preserve installed, disabled, relocated or interrupted shader");
    }
    {
        const auto root = base / "upgrade" / "Mods";
        const auto old = root / "ShaderPacks" / "venice-adaptive" / "post.frag";
        file(root / ".samples" / kShaderEngine, "removed");
        file(old, "custom source");
        file(root / ".slyforge" / "shader-engine.json", R"({"selected":"venice-weather"})");
        Library lib(root, "USA", 3);
        check(lib.seed(err) && get(old) == "custom source" &&
              !fs::exists(root / "ShaderPacks" / "venice-weather") &&
              !fs::exists(root / "Packages" / kShaderEngine), "never reconnect an old selection");
    }
    const auto root = base / "unsafe" / "Mods";
    file(root / ".samples" / kJetpack, "already offered");
    const auto external = base / "outside" / "shader-engine.json";
    file(external, "keep outside grant");
    fs::create_directories(root / ".slyforge");
    std::error_code ec;
    fs::create_directory_symlink(external.parent_path(), root / ".slyforge" / "grants", ec);
    if (!ec) {
        Library lib(root, "USA", 3);
        check(!lib.seed(err) && get(external) == "keep outside grant" &&
              !fs::exists(root / "Packages" / kShaderEngine) && !fs::exists(root / ".samples" / kShaderEngine),
              "do not follow a linked grants directory");
    }
}
#endif
// The menu must not claim a package runs if game discovery filters it out.
static void checkDependencies(const fs::path& root) {
    namespace mods = cane::mods;
    const auto packages = root / mods::kPackagesFolder;
    Library lib(root, "USA", 3);
    const auto add = [&](const char* id, const char* version, const char* dependency = nullptr) {
        mods::Manifest m;
        m.id = id;
        m.game = "sly3";
        m.version = version;
        if (dependency) m.dependencies.push_back({dependency, ">=2"});
        file(packages / id / mods::kManifestName, mods::manifestToJson(m).dump());
    };
    const auto expect = [&](const char* id, const std::string& required) {
        const auto entries = lib.list(err);
        const auto game = mods::discover(packages, "sly3", "USA", 0, true);
        const auto item = std::find_if(entries.begin(), entries.end(), [&](const Item& m) { return m.id == id; });
        const bool runs = std::any_of(game.packages.begin(), game.packages.end(), [&](const auto& m) { return m.id == id; });
        check(err.empty() && item != entries.end() && item->enabled && item->compatible == runs &&
              runs == required.empty() && item->requirement == required, "launcher and game agree on dependencies");
    };
    add("addon", "2.0", "kit");
    add("kit", "2.0", "core");
    expect("kit", "core >=2");
    expect("addon", "kit >=2");
    add("core", "1.9");
    expect("addon", "kit >=2");
    add("core", "2.0");
    expect("addon", "");
    check(lib.setEnabled("core", false, err), "turn off dependency");
    expect("addon", "kit >=2");
    check(lib.setEnabled("core", true, err), "restore dependency");
    expect("addon", "");
    file(packages / "core" / mods::kManifestName,
         R"({"format":"safehouse-mod","format_version":2,"game":"sly3","id":"core","version":"2.0","runtime":{"api":1,"entry":"scripts/main.lua"}})");
    expect("kit", "core >=2");
    check(lib.setEnabled("core", false, err) && !lib.setEnabled("core", true, err), "broken Lua cannot be enabled");
    file(packages / "core.disabled" / mods::kLuaEntry, "return 1");
    check(lib.setEnabled("core", true, err), "fixed Lua can be enabled");
    expect("kit", "");
    expect("addon", "");
}

int main(int argc, char** argv) try {
    if (argc != 4) throw std::runtime_error("expected scratch folder, native archive and universal archive");
    const auto base = cane::mods::pathOf(argv[1]);
    check(fs::create_directory(base), "new test folder");
    const auto nativeFile = cane::mods::pathOf(argv[2]), guestFile = cane::mods::pathOf(argv[3]);
    const auto package = std::string(kJetpack);
    checkDependencies(base / "dependency-check" / "Mods");
#ifdef CANE_BUNDLED_SHADER_ENGINE
    checkShaderEngine(base / "shader-check");
    // Keep the original single-package assertions in the Astra tests below.
    for (const char* profile : {"mobile", "Europe v1.00", "USA"})
        file(base / profile / "sly3" / "Mods" / ".samples" / kShaderEngine, "already offered");
    file(base / "nested" / ".samples" / kShaderEngine, "already offered");
#endif
    const auto data = base / "data";
    file(data / "extraction_manifest.json", "{\"nested\":{\"format_version\":99},\"format_version\":3,\"files\":[" + std::string(8192,' '));
    check(filesFormat(data)==3, "bounded manifest read");
    file(data / "extraction_manifest.json", "{\"nested\":{\"format_version\":7}}");
    check(filesFormat(data)==0 && filesFormat({})==0, "nested or missing format");
#ifdef CANE_MOBILE_GUEST
    // Exercise the non-editor launcher with the actual review, grant and game discovery code.
    const auto root = base / "mobile" / "sly3" / "Mods";
    const auto installed = root / "Packages" / package;
    const auto grant = root / ".slyforge" / "grants" / (package + ".json");
    const auto settings = root / ".slyforge" / "settings" / (package + ".json");
    const auto save = root.parent_path() / "Saves" / "slot1.sav";
    file(settings, R"({"schema":1,"id":"astra-jetpack-pro","version":"1.0.0","values":{}})");
    file(save, "keep save");
    const auto originalSettings = get(settings);
    Library pal(root, "Europe v1.00", 3);
    check(pal.seed(err), "install bundled guest");
    const auto state = [&](const char* region, bool enabled) {
        const auto items = Library(root, region, 3).list(err);
        check(err.empty() && items.size() == 1 && items.front().id == package && items.front().guest &&
              items.front().compatible && items.front().enabled == enabled && items.front().digest &&
              !items.front().digest->empty(), "reopened launcher state");
        const auto guests = slyforge::library::discover(fs::canonical(root), region);
        check(fs::exists(grant) == enabled && (enabled ?
              guests.size() == 1 && guests.front().id == package && guests.front().kind == "ability" &&
              guests.front().digest == *items.front().digest && !guests.front().module.empty() :
              guests.empty()), "game and launcher agree on approved package");
        return *items.front().digest;
    };
    const auto digest = state("Europe", false);
    check(!pal.setEnabled(package, true, err), "no approval through the data-only toggle");
    Review review;
    check(pal.prepareEnable(package, review, err) && review && review->runsHere && review->staged.empty() &&
          review->digest == digest && !review->permissions.empty(), "review installed Astra");
    review.reset(); // Closing the permission dialog must keep the package off.
    state("Europe", false);
    check(pal.prepareEnable(package, review, err) && pal.approve(review, err), "approve on PAL");
    check(state("Europe", true) == digest && state("USA", true) == digest, "same approval across regions");
    Library usa(root, "USA", 3);
    check(usa.setEnabled(package, false, err) && fs::is_regular_file(installed / "mod.json"), "disable on USA");
    state("USA", false);
    state("Europe", false);
    check(!usa.uninstall(package, err, "stale") && fs::exists(installed), "reject stale removal");
    check(usa.uninstall(package, err, digest) && !fs::exists(installed) && pal.seed(err) &&
          pal.list(err).empty() && err.empty(), "removed sample stays absent");

    check(usa.prepareImport(guestFile, review, err) && review && !review->staged.empty(), "review archive");
    const auto stage = review->staged;
    review.reset();
    check(!fs::exists(stage) && !fs::exists(installed) && !fs::exists(grant), "cancel staged import");
    check(usa.prepareImport(guestFile, review, err) && usa.approve(review, err), "approve imported Astra");
    check(state("Europe", true) == digest, "imported and bundled copies agree");
    check(pal.uninstall(package, err, digest) && !fs::exists(grant) && !fs::exists(installed),
          "remove approved copy and grant");
    check(pal.prepareImport(nativeFile, review, err) && !review, "data-only import needs no guest approval");
    const auto disabled = root / "Packages" / (package + ".disabled");
    check(fs::exists(disabled) && pal.setEnabled(package, true, err) && fs::exists(installed), "turn on data package");
    const auto dataItems = usa.list(err);
    check(dataItems.size() == 1 && !dataItems.front().guest && dataItems.front().enabled &&
          usa.setEnabled(package, false, err) && fs::exists(disabled) && !fs::exists(grant), "turn off data package");
    check(usa.uninstall(package, err) && !fs::exists(disabled) && get(settings) == originalSettings &&
          get(save) == "keep save", "removal preserves settings and saves");
#else
    for (const std::string region : {"Europe v1.00", "USA"}) {
        const auto root = base / region / "sly3" / "Mods";
        const auto packages = root / "Packages";
        const auto grant = root / ".slyforge" / "grants" / (package+".json");
        const auto config = root / ".slyforge" / "config" / (package+".json");
        const auto saves = root.parent_path() / "Saves" / "slot1.sav";
        const auto other = base / region / "sly2" / "Mods" / "Packages" / package / "mod.json";
        const auto external = root / ".slyforge" / "grants" / "other.json";
        file(config, "keep preferences"); file(saves, "keep saves"); file(other,"keep Sly 2"); file(external,"keep other grants");
        const auto keep = [&] {
            check(get(config)=="keep preferences" && get(saves)=="keep saves" && get(other)=="keep Sly 2"
                  && get(external)=="keep other grants","private state intact");
        };
        Library lib(root,region,3);
        check(lib.list(err).empty() && err.empty(), "empty library");
#ifdef CANE_JETPACK_GUEST
        const auto start = packages / package;
        file(grant,"stale approval");
#else
        const auto start = packages / (package + ".disabled");
#endif
        check(lib.seed(err), "install");
        auto items=lib.list(err);
        check(items.size()==1 && items[0].id==package && items[0].bundled && !items[0].enabled
              && items[0].author=="Mr-Shakos" && items[0].version=="1.0.0" && !items[0].cover.empty(), "metadata");
        check(fs::is_regular_file(start/"mod.json") && !fs::exists(grant), "off by default");
        check(!lib.restore(err) && !lib.importFile(nativeFile,err), "no duplicate");
#ifdef CANE_JETPACK_GUEST
        check(!lib.setEnabled(package,true,err), "grant required");
        check(fs::is_regular_file(start/"binaries"/"main.wasm"), "guest code present");
        check(!fs::exists(start / "cover.png") && items[0].cover == root/".slyforge"/"covers"/(package+".png"),
              "strictly separated thumbnail");
        size_t count = 0;
        for (auto& f : fs::recursive_directory_iterator(start)) if (f.is_regular_file()) ++count;
        check(count==7, "only seven reviewed guest files");
        file(grant,"user reviewed");
#else
        check(items[0].compatible && !fs::exists(start/"binaries"),"native data only");
        check(lib.setEnabled(package,true,err) && lib.list(err).front().enabled,"enable");
        check(lib.seed(err) && lib.list(err).front().enabled,"enabled after update");
        check(lib.setEnabled(package,false,err) && !lib.list(err).front().enabled,"disable");
#endif
        file(start/"custom","local edit");
        check(lib.seed(err) && get(start/"custom")=="local edit", "no overwrite");
#ifdef CANE_JETPACK_GUEST
        check(get(grant)=="user reviewed", "preserve existing approval");
#endif
        check(!lib.uninstall("../sly2",err) && !lib.uninstall("..",err) && !lib.uninstall(package+".disabled",err),"invalid IDs");
        const auto twin = packages / (start.filename() == package ? package+".disabled" : package);
        check(fs::create_directory(twin),"duplicate folder fixture");
        check(!lib.uninstall(package,err) && !lib.setEnabled(package,false,err),"ambiguous folder");
        fs::remove(twin);
        check(lib.uninstall(package,err) && !fs::exists(grant) && !fs::exists(start) && !fs::exists(items[0].cover), "remove");
        check(lib.seed(err) && lib.list(err).empty(), "removed sample stays absent");
        Library updated(root,"Europe",3);
        check(updated.seed(err) && !fs::exists(start), "no reappearance after region or version change");
        check(lib.restore(err) && fs::is_regular_file(start/"mod.json"), "manual restore");
        check(lib.uninstall(package,err), "uninstall again");
        auto fake = get(guestFile);
        check(!fake.empty(),"guest archive");
        fake.back() ^= 1;
        file(base/"changed.sly3mod",fake);
        check(!lib.importFile(base/"changed.sly3mod",err), "reject modified guest code");
        check(lib.list(err).empty(),"rollback failed import");
#ifndef CANE_JETPACK_GUEST
        check(lib.importFile(guestFile,err) && !fs::exists(start/"binaries") && fs::exists(start/"mod.json"),
              "reviewed universal to native");
        check(lib.uninstall(package,err), "remove reinsertion");
#endif
        check(lib.importFile(nativeFile,err) && !lib.list(err).front().enabled, "manual data import");
        check(lib.uninstall(package,err),"remove data import");
        file(packages/package/"mod.json", R"({"game":"sly2","format":"safehouse-mod","id":"astra-jetpack-pro"})");
        check(!lib.uninstall(package,err) && !lib.restore(err),"reject changed game and preserve named folder");
        keep();
    }
    // Existing Survey users keep both their package state and their approvals.
    // In particular a deleted starter cannot return after a change of package ID.
    for (const std::string state : {"removed", "renamed", "disabled"}) {
        const auto root = base / state / "Mods";
        const auto oldGrant = root / ".slyforge" / "grants" / "outback-survey-jetpack.json";
        const auto legacy = state == "removed" ? root / ".samples" / kPreviousJetpack :
            root / "Packages" / (state == "renamed" ? "custom" : "outback-survey-jetpack.disabled") / "mod.json";
        const std::string oldContent = state == "removed" ? "offered" :
            R"({"game":"sly3","format":"safehouse-mod","id":"outback-survey-jetpack"})";
        file(legacy, oldContent);
        file(oldGrant, "prior choice");
        Library upgrade(root, "USA", 3);
        check(upgrade.seed(err) && fs::exists(root / ".samples" / package) &&
              !fs::exists(root / "Packages" / package) && !fs::exists(root / "Packages" / (package+".disabled")),
              "honor previous sample status");
        check(upgrade.restore(err) && !fs::exists(root / ".slyforge" / "grants" / (package+".json")),
              "offer Astra on demand without inheriting permission");
        check(upgrade.uninstall(package,err) && upgrade.seed(err) && get(legacy)==oldContent &&
              get(oldGrant)=="prior choice","leave previous sample untouched");
    }
    const auto original = base / "prior" / "Mods";
    file(original / "Packages" / "renamed" / "mod.json",R"({"game":"sly3","format":"safehouse-mod","id":"astra-jetpack-pro"})");
    Library previous(original,"USA",0);
    check(previous.seed(err) && fs::exists(original/".samples"/package)
          && !fs::exists(original/"Packages"/package) && !fs::exists(original/"Packages"/(package+".disabled")),
          "honor renamed package");
    Library other(base / "other", "Korea", 3);
    check(other.seed(err) && !other.restore(err) && !fs::exists(base / "other"), "unsupported region");
    Library empty({}, "USA", 0);
    check(!empty.seed(err),"no working directory fallback");
    std::error_code ec;
    fs::create_directory_symlink(original,base/"link",ec);
    if (!ec) {
        Library linked(base / "link","USA",3);
        check(!linked.seed(err),"no linked folder");
        Library nested(base / "nested","USA",3);
        check(nested.seed(err),"seed nested test");
        const auto dir = base/"nested"/"Packages"/(nested.list(err).front().id);
        const auto installed = fs::exists(dir) ? dir : dir.parent_path()/(package+".disabled");
        fs::create_directory_symlink(original, installed/"linked");
        check(!nested.uninstall(package,err) && fs::is_directory(original), "preserve linked children");
    } else std::cout << "Directory link test unavailable on this host. ";
#endif
    std::cout << checks << " passed\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr << "check " << checks << " failed - " << e.what() << "\n";
    return 1;
}
