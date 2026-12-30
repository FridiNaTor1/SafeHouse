#ifdef SLY_RUNTIME
#include "modloader.h"
#include "runtime/game_host.h"

#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/library_reader.h"
#include "runtime/env_path.h"
#include "mod_test_object.h"
#include "runtime/dev_server.h"
#include "../platform/platform.h"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <set>
#endif

namespace slyforge {
#ifdef SLY_RUNTIME_BEHAVIOR
namespace {
bool developerEdit = false, developerReload = false, developerDebug = false, developerShader = false;
bool developerReloadAssets = false;
bool seaTrial = false;
std::string libraryRegion;

dev::ReloadQueue::Loader reloadSource() {
    // Capture only immutable values. The worker never reads world state or
    // mutable package lists, nor can a client provide a path or a target slot.
    if (!developerReload || library::enabled.size() != 1) return {};
    const auto& pkg = library::enabled.front();
    if (pkg.id != library::testProject || pkg.provides || !pkg.dependencies.empty()) return {};
    return [root = library::testRoot / ".slyforge" / "reload", id = pkg.id,
            region = libraryRegion, contract = pkg.contractDigest,
            assetContract = developerReloadAssets ? pkg.privateReloadContract : std::string{}]
        (const std::string& target, const std::string& digest, const std::string& stage)
        -> dev::ReloadQueue::Candidate {
        if (target != id || stage.size()!=32 || stage.find_first_not_of("0123456789abcdef")!=stage.npos) return {};
        auto candidate = library::load(root / stage, id, region.c_str());
        if (candidate.id != id || candidate.digest != digest) return {};
        if (!assetContract.empty()) {
            if (candidate.privateReloadContract != assetContract) return {{}, dev::ReloadStatus::RestartRequired};
            // Every accepted request installs the exact package bytes, even
            // when reverting to a previous file or sending a code-only edit.
            auto assets = GameHost::stageReloadAssets(candidate.assetFiles);
            if (!assets) return {};
            return {std::move(candidate.module), dev::ReloadStatus::Rejected, std::move(assets)};
        }
        if (candidate.contractDigest != contract) return {{}, dev::ReloadStatus::RestartRequired};
        return {std::move(candidate.module)};
    };
}
}
#endif
struct ModLoader::State {
#ifdef SLY_RUNTIME_BEHAVIOR
    dev::Server inspector; // Outlives the host's last teardown notification.
    bool inspecting = false, isolatedWorld = false;
#endif
    GameHost host;
};

ModLoader::ModLoader() : state(std::make_unique<State>()) {}
ModLoader::~ModLoader() = default;

bool ModLoader::worldReady(int record, bool testWorld)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (developerDebug) {
        const auto& mods = library::enabled;
        if (!testWorld || mods.size() != 1 || mods.front().id != library::testProject ||
            mods.front().kind != "hud" || mods.front().provides || !mods.front().dependencies.empty()) {
            std::fprintf(stderr, "sly-runtime: --dev-debug requires one independent HUD project\n");
            return false;
        }
    }
#endif
    if (!state->host.worldReady(record, testWorld)) return false;
#ifdef SLY_RUNTIME_BEHAVIOR
    state->isolatedWorld = testWorld;
    // A session may only start in an isolated Test World. Keep the
    // connection alive across its level changes, invalidating each old snapshot.
    if (dev::requested && !state->inspecting) {
        auto reload = reloadSource();
        if (!testWorld || (developerReload && !reload) || !state->inspector.start(developerEdit, std::move(reload),
                developerDebug ? library::testProject : std::string{}, developerShader)) {
            std::fprintf(stderr, "sly-runtime: local inspector unavailable\n");
            state->host.unload();
            return false;
        }
        state->inspecting = true;
        std::printf("sly-runtime: local inspector ready (%s)\n", developerDebug ? "guest debug" :
            developerShader ? "shader preview" : developerReload ? "code reload" : developerEdit ? "camera preview" : "read only");
    }
#endif
    return true;
}

void ModLoader::beginSimulation(int frame, unsigned int serial, bool paused)
{
    state->host.beginSimulation(frame);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (state->inspecting) {
        auto snapshot = state->host.inspect(frame, serial, paused);
        state->host.track(state->inspector.history(), snapshot);
        snapshot.editable = (developerEdit || developerReload || developerDebug || developerShader)
            && state->isolatedWorld && snapshot.inWorld;
        if (developerReload) state->inspector.pumpReload(snapshot, [this, frame](dev::ReloadQueue::Candidate batch) {
            return state->host.reload(std::move(batch.code), frame, std::move(batch.assets));
        }, library::testProject);
        state->inspector.pump(snapshot, [this](float degrees) { return state->host.previewFov(degrees); });
        state->inspector.publish(std::move(snapshot));
    }
#endif
}

void ModLoader::update(float seconds, bool transitioning)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (transitioning && state->inspecting) {
        state->isolatedWorld = false;
        state->host.previewFov(0);
        state->inspector.publish({});
    }
#endif
    state->host.update(transitioning ? 0.f : seconds);
}

void ModLoader::unload()
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (state->inspecting) state->inspector.publish({});
#endif
    state->host.unload();
}

std::string_view ModLoader::message() { return GameHost::message(); }

#ifdef SLY_RUNTIME_BEHAVIOR
bool ModLoader::preloadSea() { return state->host.preloadSea(); }
void ModLoader::applyCamera(CAMERA& camera) const { state->host.applyCamera(camera); }

void ModLoader::acceptedGadget(uint32_t item) { GameHost::acceptedGadget(item); }
bool ModLoader::uiEnabled() { return GameHost::uiEnabled(); }
std::vector<ArenaCard> ModLoader::arenaGallery() { return GameHost::arenaGallery(); }
bool ModLoader::openArena(std::string_view id, bool watch) { return GameHost::openArena(id, watch); }
bool ModLoader::uiModal() { return GameHost::uiModal(); }
void ModLoader::sampleUi(const ui::Input& input) { GameHost::sampleUi(input); }
void ModLoader::drawUi(void (*draw)(const ui::Canvas&)) { GameHost::drawUi(draw); }

ModLoader::Argument ModLoader::parseArgument(int& i, int argc, char** argv)
{
    if (!std::strcmp(argv[i], "--dev-inspect")) {
        slyforge::dev::requested = true;
    }
    else if (!std::strcmp(argv[i], "--dev-edit")) developerEdit = true;
    else if (!std::strcmp(argv[i], "--dev-reload")) developerReload = true;
    else if (!std::strcmp(argv[i], "--dev-reload-assets")) developerReloadAssets = true;
    else if (!std::strcmp(argv[i], "--dev-debug")) developerDebug = true;
    else if (!std::strcmp(argv[i], "--guest-reload-at")) {
        auto& replay = slyforge::library::replay;
        if (i+2>=argc || replay.size()>=4) return Argument::Invalid;
        std::string_view value(argv[++i]);
        int frame = 0;
        const auto result = std::from_chars(value.data(),value.data()+value.size(),frame);
        if (result.ec!=std::errc{} || result.ptr!=value.data()+value.size() || frame<=0 ||
            (!replay.empty() && frame<=replay.back().frame) || !*argv[i+1]) return Argument::Invalid;
        replay.push_back({frame,cane::absolutePath(cane::path(argv[++i])).lexically_normal(),{}});
    }
    else if (!std::strcmp(argv[i], "--guest-object")) {
        if (++i >= argc || privateObjectRequested()) return Argument::Invalid;
        if (!std::strcmp(argv[i], "air")) requestedObjectMode = behavior::ObjectAir;
        else if (!std::strcmp(argv[i], "water")) requestedObjectMode = behavior::ObjectWater;
        else if (!std::strcmp(argv[i], "ground")) requestedGroundPreview = true;
        else return Argument::Invalid;
    }
    else if (!std::strcmp(argv[i], "--guest-object-preview")) {
        if (++i >= argc || !*argv[i] || !requestedObjectPreview.empty()) return Argument::Invalid;
        const auto file = cane::path(argv[i]);
        if (!file.is_absolute() || file != file.lexically_normal() || file.filename() != "object-preview.glb")
            return Argument::Invalid;
#ifdef _WIN32
        const auto drive = file.root_name().native();
        if (drive.size() != 2 || drive.back() != L':') return Argument::Invalid;
        const auto type = GetDriveTypeW(file.root_path().c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_RAMDISK) return Argument::Invalid;
#endif
        requestedObjectPreview = file;
    }
    else if (!std::strcmp(argv[i], "--guest-required")) {
        if (++i>=argc || !*argv[i] || !slyforge::library::testProject.empty()) return Argument::Invalid;
        slyforge::library::testProject = argv[i];
    }
    else if (!std::strcmp(argv[i], "--guest-library")) {
        if (++i>=argc || !*argv[i] || !slyforge::library::testRoot.empty()) return Argument::Invalid;
        slyforge::library::testRoot = cane::absolutePath(cane::path(argv[i])).lexically_normal();
    }
    else return Argument::Unknown;
    return Argument::Accepted;
}

bool ModLoader::configure(bool testWorld, bool isolated, const std::vector<std::string>& packages, bool seaTest)
{
    developerShader = dev::requested && envPath("SLYFORGE_DEV_SHADER") == "1" &&
        !developerEdit && !developerReload && !developerDebug;
    if (developerDebug && (!dev::requested || developerEdit || developerReload || privateObjectRequested() ||
        !library::replay.empty() || library::testProject.empty() || library::testRoot.empty())) {
        std::fprintf(stderr, "sly-runtime: --dev-debug needs --dev-inspect, --guest-library and --guest-required without other edits or replay\n");
        return false;
    }
    if (const auto stage = envPath("SLY3_RUNTIME_TEST_BEHAVIOR"); testWorld && stage && !stage->empty()) {
        std::error_code ec;
        const auto expected = *stage / "Overlay";
        if (!isolated || packages.size() != 1 ||
            !std::filesystem::equivalent(cane::path(packages.front()), expected, ec)) {
            std::fprintf(stderr, "sly-runtime: staged behavior requires --no-mod-packages and its own Overlay\n");
            return false;
        }
        slyforge::library::requestedOverlay = expected;
    }
    if (privateObjectRequested() && (!testWorld || !isolated || cane::userOverride.empty() ||
        (library::requestedOverlay.empty() && (library::testProject.empty() || library::testRoot.empty())))) {
        std::fprintf(stderr, "sly-runtime: --guest-object requires one staged or required guest in an isolated Test World\n");
        return false;
    }
    if (requestedGroundPreview && requestedObjectPreview.empty()) {
        std::fprintf(stderr, "sly-runtime: --guest-object ground requires --guest-object-preview\n");
        return false;
    }
    if (!requestedObjectPreview.empty() && (!privateObjectRequested() || library::testProject.empty()
        || library::testRoot.empty() || !library::requestedOverlay.empty() || developerReload || developerEdit
        || !library::replay.empty() || requestedObjectPreview != (cane::userOverride / "object-preview.glb").lexically_normal())) {
        std::fprintf(stderr, "sly-runtime: --guest-object-preview requires object-preview.glb in the private profile of one required object\n");
        return false;
    }
    if (developerReloadAssets && !developerReload) {
        std::fprintf(stderr, "sly-runtime: --dev-reload-assets requires --dev-reload in an isolated Test World\n");
        return false;
    }
    if (developerReload && (!dev::requested || developerEdit || !library::replay.empty() ||
                            library::testProject.empty() || library::testRoot.empty())) {
        std::fprintf(stderr, "sly-runtime: --dev-reload requires --dev-inspect, --guest-library and --guest-required without other edits or replay\n");
        return false;
    }
    if (developerEdit && !dev::requested) {
        std::fprintf(stderr, "sly-runtime: --dev-edit requires --dev-inspect\n");
        return false;
    }
    if (slyforge::dev::requested && (!testWorld || cane::userOverride.empty() || !isolated)) {
        std::fprintf(stderr, "sly-runtime: --dev-inspect needs an isolated Test World profile\n");
        return false;
    }
    if (!slyforge::library::replay.empty() && slyforge::library::testProject.empty()) {
        std::fprintf(stderr,"sly-runtime: --guest-reload-at requires --guest-required in an isolated Test World\n");
        return false;
    }
    if (!slyforge::library::testProject.empty() && slyforge::library::testRoot.empty()) {
        std::fprintf(stderr,"sly-runtime: --guest-required needs --guest-library\n");
        return false;
    }
    if (!slyforge::library::testRoot.empty()) {
        if (!testWorld || !isolated || !packages.empty() || cane::userOverride.empty() ||
            envPath("SLY3_RUNTIME_TEST_MODULE") || envPath("SLY3_RUNTIME_TEST_BEHAVIOR")) {
            std::fprintf(stderr,"sly-runtime: --guest-library requires an isolated Test World profile without other packages\n");
            return false;
        }
    }
    seaTrial = seaTest && !library::testRoot.empty();
    return true;
}

bool ModLoader::privateLibrary() { return !library::testRoot.empty(); }
std::vector<VehicleCard> ModLoader::vehicleGallery()
{
    auto cards = GameHost::vehicles();
    // Stable across filesystem enumeration, changes to localized names and
    // dependency ordering. An ID always targets its own approved package.
    std::sort(cards.begin(), cards.end(), [](const VehicleCard& a, const VehicleCard& b) {
        const int group = std::strcmp(a.profile.category, b.profile.category);
        return group ? group < 0 : a.key < b.key;
    });
    return cards;
}

bool ModLoader::staged() { return !library::requestedOverlay.empty(); }

void ModLoader::resetOverlay()
{
    library::stagedContent.clear();
    library::stagedId.clear();
}

void ModLoader::stageOverlay(const std::string& id, const std::filesystem::path& content)
{
    library::stagedContent = content;
    library::stagedId = id;
}

void ModLoader::discover(const std::string& directory, const char* region,
                         const std::vector<std::string>& packageIds,
                         const std::map<std::string, std::string>& occupiedFiles,
                         const std::filesystem::path& installation, const nlohmann::json* manifest)
{
    namespace fs = std::filesystem;
    namespace lib = slyforge::library;
    lib::enabled.clear();
    libraryRegion = region ? region : "";
    fs::path root=lib::testRoot;
    if (root.empty() && !directory.empty())
        root=cane::absolutePath(cane::path(directory)).lexically_normal();
#if !defined(_WIN32) && !defined(__SWITCH__)
    // Links inside the library are refused. One above it (a home folder or a data folder on another drive) is normal.
    if (std::error_code ec; !root.empty()) root = fs::weakly_canonical(root, ec);
#endif
    if (!root.empty()) {
        const lib::LevelSource source{installation,manifest,[](const lib::LevelPart& part) {
            std::vector<WORLDOBJREC> records;
            std::string error;
            return FParseObjects(part.bytes.data(),part.bytes.size(),part.group,records,error);
        }};
        auto packages=lib::discover(root,region,source,seaTrial ? std::string_view(lib::testProject) : std::string_view{});
        std::set<std::string> occupied;
        if (std::any_of(packages.begin(),packages.end(),[](const auto& pkg){return !pkg.levelParts.empty();}))
            for (const auto& entry : occupiedFiles) occupied.insert(lib::foldedPath(entry.first));
        std::set<std::string> admitted;
        for (auto& pkg : packages) {
            if (std::any_of(pkg.dependencies.begin(),pkg.dependencies.end(),
                            [&](const auto& dep){return !admitted.contains(dep.id);})) {
                std::fprintf(stderr,"sly-runtime: skipped %s: dependency excluded by overlay conflict\n",pkg.id.c_str());
                continue;
            }
            if (std::find(packageIds.begin(),packageIds.end(),pkg.id)!=packageIds.end() ||
                std::any_of(pkg.files.begin(),pkg.files.end(),[&](const auto& f){return occupiedFiles.contains(f);}) ||
                std::any_of(pkg.levelParts.begin(),pkg.levelParts.end(),
                            [&](const auto& part){return lib::levelConflict(part,occupied);})) {
                std::fprintf(stderr,"sly-runtime: %s conflicts with an existing package or file\n",pkg.id.c_str());
                continue;
            }
            // Keep guest files private. A world-scoped owner publishes the
            // typed asset only after its full dependency chain has started.
            pkg.content = root/"Packages"/pkg.id/"files";
            admitted.insert(pkg.id);
            for (const auto& part : pkg.levelParts) {
                occupied.insert(lib::foldedPath(part.path));
                std::printf("sly-runtime: approved level part %s world %d %s\n",
                            pkg.id.c_str(),part.record,part.path.c_str());
            }
            if (pkg.id==lib::testProject) for (auto& step : lib::replay) {
                step.module.clear();
                try {
                    auto candidate=lib::load(step.root,pkg.id,region);
                    if (candidate.id!=pkg.id || candidate.contractDigest!=pkg.contractDigest ||
                        pkg.provides || !pkg.dependencies.empty()) {
                        std::fprintf(stderr,"sly-runtime: restart required for changed contract or dependencies at %d\n",step.frame);
                        continue;
                    }
                    step.module=std::move(candidate.module);
                } catch (...) {
                    std::fprintf(stderr,"sly-runtime: invalid replacement package or grant at %d\n",step.frame);
                }
            }
            lib::enabled.push_back(std::move(pkg));
        }
    }
}

std::map<std::string, const std::vector<uint8_t>*> ModLoader::levelParts(std::string_view index)
{
    std::map<std::string, const std::vector<uint8_t>*> result;
    for (const auto& pkg : library::enabled)
        for (const auto& part : pkg.levelParts)
            if (part.index == index) result.emplace(part.path,&part.bytes);
    return result;
}
#endif
} // namespace slyforge
#endif
