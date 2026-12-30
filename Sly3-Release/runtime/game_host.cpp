#include "game_host.h"
#include "dispatch_status.h"

#include <algorithm>
#include <cstdio>
#ifdef SLY_RUNTIME_BEHAVIOR
#include "library.h"
#include "player_events.h"
#include "world_map.h"
#include "panel_draw.h"
#include "cmworld.h"
#include "cplcy.h"
#include <cmath>
#include "actor.h"
#include "cls.h"
#include "game/sly3.h"
#include "po.h"
#include "so.h"
#include "gadget.h"
#include "modgadget.h"
#include "vehicle_host.h"
#include "../modloader.h"
#include "mod_vehicle_appearance.h"
#include "mod_test_object.h"
#include "mod_test_world.h"
#include "player3.h"
#include "sw.h"
#include "command_session_impl.h"
#endif
#ifdef SLY_RUNTIME_WASM
#include "../guest_package.h"
#include "env_path.h"
#include <cstdlib>
#endif

namespace slyforge {
namespace {
thread_local GameHost* current{};
#ifdef SLY_RUNTIME_BEHAVIOR
thread_local PlayerEvents playerEvents;

CameraView cameraView(const CAMERA& c)
{
    const auto vec = [](glm::vec3 v) { return Position{v.x, v.y, v.z}; };
    return c.fMat ? CameraView{vec(c.pos), vec(c.mat[0]), vec(c.mat[2]), c.fovY} : CameraView{};
}

void sampleControlledEntity(Host& host, const PlayerEvents& events = {})
{
    LO* player = g_psw ? PloPoCurrent(g_psw) : nullptr;
    if (!player || !player->fInWorld || !player->nAdd || !FCidDerivedFrom(player->Cid(), S3CID(0x30))) {
        host.samplePlayer(0, {});
        return;
    }
    auto* actor = static_cast<ALO*>(player);
    const auto p = PosAloCenter(actor);
    const auto v = VelAloPos(actor);
    uint32_t flags = EntityState::HasVelocity | events.flags(player->nAdd);
    if (sly3::FModVehicleDriverActive(g_psw, player)) flags |= EntityState::DrivenVehicle;
    host.samplePlayerState(player->nAdd,
        {player->oid, player->Cid(), flags, {p.x, p.y, p.z}, {v.x, v.y, v.z}});
}

dev::Vec3 components(glm::vec3 v)
{
    return {v.x, v.y, v.z};
}

bool finiteVector(glm::vec3 v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

const char* activeCameraMode()
{
    auto* active = g_cm.ccpr > 0 ? g_cm.acpr[0].pcplcy : nullptr;
    if (active == &g_cmpolicies.cpdefault) return "default";
    if (active == &g_cmpolicies.cpfollow) return "follow";
    if (active == &g_cmpolicies.cprecon) return "recon";
    if (active == &g_cmpolicies.cplookat) return "lookAt";
    if (active == &g_cmpolicies.cp4C0) return "actuated";
    if (active == &g_cmpolicies.cptimed) return "timed";
    if (active == &g_cmpolicies.cpfree) return "free";
    if (active == &g_cmpolicies.cpattach) return "attach";
    if (active == &g_cmpolicies.cppair) return "pair";
    return "unknown";
}

bool appendEntity(std::vector<dev::Entity>& out, LO* object, bool controlled)
{
    if (!object || !object->fInWorld || !object->nAdd || !FCidDerivedFrom(object->Cid(), S3CID(0x30)))
        return false;
    const XF* xf = PxfObj(static_cast<ALO*>(object));
    if (!xf) return false;
    dev::Entity entry{object->nAdd, object->oid, object->Cid(), controlled};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float value = xf->matWorld[c][r];
            if (!std::isfinite(value)) return false;
            entry.matrix[4*c+r] = value;
        }
    out.push_back(entry);
    return true;
}
#endif
}

#ifdef SLY_RUNTIME_BEHAVIOR
void observePlayerEvent(const LO* subject, uint32_t bits) noexcept
{
    // A vehicle can restore its driver and apply a water hit during the
    // same simulation. Check control at the source and activation at readout.
    if (playerEvents.active && subject && g_psw && PloPoCurrent(g_psw) == subject && subject->fInWorld)
        playerEvents.observe(subject->nAdd, bits);
}
#endif

GameHost::GameHost()
{
    if (!current && host.start() == Status::Ok) current = this;
}

GameHost::~GameHost()
{
    unload();
    if (current == this) current = nullptr;
}

std::string_view GameHost::message()
{
    return current ? current->host.message() : std::string_view{};
}

#ifdef SLY_RUNTIME_WASM
bool GameHost::start(std::vector<uint8_t> module, const std::string& kind, const std::string& key,
                     uint32_t readGrants, int record, bool testWorld, const Guest::Services* services,
                     const std::filesystem::path& content, bool extended, bool panelGranted, bool menuGranted)
{
    budget.prepare(slots.size());
    auto slot = std::make_unique<Slot>(host, budget, slots.size());
    uint32_t grants = Basic | HudWrite | readGrants;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (privateObjectRequested() && (!testWorld || !extended || kind != "vehicle" || !slots.empty()
        || readGrants || (requestedObjectMode && (panelGranted || menuGranted)) || !sly3::FModTestWorld(g_psw)
        || (services && (services->provide || !services->targets.empty())))) return false;
    if (kind == "ability") grants = Basic | AbilityControl | readGrants;
    else if (kind == "vehicle") grants = Basic | VehicleControl | readGrants;
    if (menuGranted) {
        if (!extended || kind != "vehicle") return false;
        grants |= UiMenu;
    }
    if (panelGranted) {
        if (!extended || (kind != "ability" && kind != "vehicle")) return false;
        grants |= HudPanel;
        slot->panel.emplace();
    }
    if ((grants & (UiDraw | UiInput)) && (kind != "hud" || !(grants & UiDraw))) return false;
    slot->canvas = (grants & UiDraw) != 0;
    slot->interactive = (grants & UiInput) != 0;
    slot->kind = kind;
    Guest::Services verified;
    if (services) {
        const auto package = std::find_if(library::enabled.begin(), library::enabled.end(),
            [&](const auto& pkg) { return pkg.id == services->modId; });
        if (package == library::enabled.end()) return false;
        auto& session = slot->commands;
        session.host = &host;
        session.base = grants;
        session.rights = package->commandRights;
        session.storage = package->userStorage;
        session.settings = package->settings;
        if (package->worldRead && package->entityRead && !package->levelParts.empty())
            session.actors.bind(*package, record);
        if (!session.assets.bind(package->assetFiles)) return false;
        // An interactive HUD can opt into the arena tab with its own approved
        // stage model. Keep the existing WASM export list and grant checks.
        if (slot->interactive && slot->canvas && (grants & CameraWrite) &&
            std::any_of(package->assetFiles.begin(), package->assetFiles.end(),
                [](const auto& file) { return file.first == "sly-arena-v1.glb"; })) {
            slot->arenaTitle = package->manifestName.empty() ? package->id : package->manifestName;
        }
        if (kind == "vehicle" && !requestedObjectMode) session.vehicle = key;
        verified = *services;
        verified.commandOwner = &session;
        verified.command = commands::Session::run;
        services = &verified;
    }
#else
    (void)kind; (void)key; (void)testWorld; (void)content; (void)extended; (void)panelGranted; (void)menuGranted;
#endif
    if (host.beginFrame() != Status::Ok) return false;
    slot->active = slot->guest.load(std::move(module), grants, grants, services);
#ifdef SLY_RUNTIME_BEHAVIOR
    unsigned registration{};
    if (slot->active && slot->commands.topics && !slot->guest.listens()) {
        std::fprintf(stderr, "sly-runtime: event subscription requires a sly_mod_event export\n");
        slot->active = false;
    }
    if (slot->active && extended) {
        registration = slot->guest.registration(testWorld, requestedObjectMode);
        if (!registration) {
            std::fprintf(stderr, "sly-runtime: registration declined or invalid for %s\n", key.c_str());
            slot->active = false;
        }
    }
#endif
    host.endFrame();
    if (!slot->active) {
        std::fprintf(stderr, "sly-runtime: guest rejected: %s\n", slot->guest.error().c_str());
        return false;
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    // Module init may itself call (and trap) a provider. Nothing from this
    // module is exposed to gameplay until both sides are still alive.
    if (services) for (const auto& target : services->targets)
        if (!target.second->alive()) return false;
    slot->key = key;
    if (slot->guest.layout() && !requestedGroundPreview) slot->pose.emplace();
    if (kind == "ability") {
        auto* player = testWorld ? sly3::PloSly3(g_psw) : nullptr;
        auto* actor = player ? PactorFromLo(player) : nullptr;
        if (content.empty() || (testWorld && !actor)) return false;
        const int id = sly3::RegisterGuestGadget(content, key, slot->guest.layout());
        if (id < 0) return false;
        slot->gadgetId = id;
        slot->commands.gadget = id;
        RefreshGuestGadgets();
        // Old preview packages had no registration callback.
        if (!extended) registration = testWorld ? behavior::EquipL1 : behavior::AddToMenu;
        if (testWorld && registration >= behavior::EquipL1 && GuestGadgetAllowed(id)) {
            const int index = int(registration - behavior::EquipL1);
            SetActorAbilitySlot(actor, index, id);
            if (IdActorAbilitySlot(actor, index) != id) {
                DetachGuestGadget(id);
                sly3::RemoveGuestGadget(id);
                return false;
            }
            constexpr const char* buttons[] = {"L1", "L2", "R2"};
            std::printf("sly-runtime: Ability equipped on %s in Test World\n", buttons[index]);
        }
    } else if (requestedObjectMode) {
        if (content.empty()) return false;
        slot->object = TestObject::load(content, key, slot->guest.layout(), g_psw->serial, slot->guest.deckEnabled());
        if (!slot->object) return false;
    } else if (kind == "vehicle") {
        if (content.empty() || !sly3::RegisterGuestVehicle(content, key, extended, slot->guest.layout())) return false;
        std::string error;
        if (!sly3::StartGuestVehicle(g_psw, key, testWorld, error)) {
            sly3::StopGuestVehicle(g_psw, key);
            sly3::RemoveGuestVehicle(key);
            std::fprintf(stderr, "sly-runtime: vehicle start rejected: %s\n", error.c_str());
            return false;
        }
    }
    if (kind != "hud")
        slot->scope.emplace(kind == "ability" ? behavior::Ability : behavior::Vehicle, key, dispatch, slot.get(), extended, menuGranted);
#endif
    // World registration is now ready. Deliver in dependency order before
    // the first simulation. An event can also fail a service provider.
    if (slot->guest.listens()) {
        const bool entered = host.beginFrame() == Status::Ok;
        bool accepted = entered && slot->guest.notify(Guest::WorldEvent::Loaded);
        if (entered) host.endFrame();
        if (services) for (const auto& target : services->targets)
            if (!target.second->alive()) accepted = false;
        if (!accepted) {
            std::fprintf(stderr, "sly-runtime: rejected world_loaded %s: %s\n", kind.c_str(),
                         slot->guest.alive() ? "event context or provider unavailable" : slot->guest.error().c_str());
#ifdef SLY_RUNTIME_BEHAVIOR
            slot->active = false;
            slot->detach();
#endif
            return false;
        }
        std::printf("sly-runtime: world_loaded %s\n", kind.c_str());
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    if (kind != "hud") {
        std::printf("sly-runtime: %s guest initialized, world %d, key %s\n", kind.c_str(), record, key.c_str());
    } else
#endif
    {
        std::printf("sly-runtime: guest initialized, world %d, HUD %zu bytes\n", record, host.message().size());
    }
    std::fflush(stdout);
    slots.push_back(std::move(slot));
    return true;
}
#endif

bool GameHost::worldReady(int record, bool testWorld)
{
    // A non-null SW is allocated even for a failed read or a fileless transition.
    const bool ready = record >= 0 && host.loadWorld(record) == Status::Ok;
#ifdef SLY_RUNTIME_WASM
    const auto path = envPath("SLY3_RUNTIME_TEST_MODULE");
#ifdef SLY_RUNTIME_BEHAVIOR
    if (privateObjectRequested()) {
        const auto& enabled = library::enabled;
        const bool isolated = library::requestedOverlay.empty()
            ? enabled.size() == 1 && enabled.front().id == library::testProject
                && enabled.front().dependencies.empty() && enabled.front().levelParts.empty()
            : enabled.empty();
        if (!isolated || !ready || !testWorld || record != 4 || path || !sly3::FModTestWorld(g_psw)) {
            std::fprintf(stderr, "sly-runtime: object requires an isolated, single-project Test World\n");
            return false;
        }
    }
    if (ready) host.sampleCamera(cameraView(CameraFromCm(g_cm)));
    if (const auto dir = envPath("SLY3_RUNTIME_TEST_BEHAVIOR"); testWorld && dir && !dir->empty()) {
        std::vector<uint8_t> module;
        std::string error, kind, key;
        bool extended=false, panelGranted=false, menuGranted=false;
        if (!ready || (path && !path->empty()) || !ReadBehaviorPackage(*dir, module, error, kind, key, &extended, &panelGranted, &menuGranted)) {
            std::fprintf(stderr, "sly-runtime: rejected behavior package or conflicting launch: %s\n", error.c_str());
            return false;
        }
        if (library::stagedContent.empty() || library::stagedId != key.substr(0, key.find(':'))) {
            std::fprintf(stderr, "sly-runtime: overlay does not match the module or game edition\n");
            return false;
        }
        return start(std::move(module),kind,key,0u,record,testWorld,nullptr,library::stagedContent,extended,panelGranted,menuGranted);
    }
    if (!library::testRoot.empty() && (!ready || !testWorld || library::enabled.empty())) {
        std::fprintf(stderr,"sly-runtime: no approved packages for this Test World edition\n");
        return false;
    }
    if (ready && !library::enabled.empty()) {
        sampleControlledEntity(host);
        if (std::any_of(library::enabled.begin(), library::enabled.end(), [](const auto& pkg) { return pkg.gadgetRead; }))
            host.bindGadgets(ReadStockGadget);
        if (!library::testProject.empty() && std::none_of(library::enabled.begin(),library::enabled.end(),
            [](const auto& pkg){return pkg.id==library::testProject;})) {
            std::fprintf(stderr,"sly-runtime: required project missing or blocked by dependencies\n");
            return false;
        }
        for (const auto& pkg : library::enabled) {
            std::vector<Slot*> providers;
            Guest::Services services;
            services.provide=pkg.provides;
            services.modId=pkg.id;
            for (const auto& dep : pkg.dependencies) {
                const auto match=std::find_if(slots.begin(),slots.end(),[&](const auto& slot) {
                    return slot->active && slot->id==dep.id;
                });
                if (match!=slots.end() && (*match)->usable()) {
                    providers.push_back(match->get());
                    if (dep.calls) services.targets.emplace_back(dep.id,&(*match)->guest);
                }
            }
            if (providers.size()!=pkg.dependencies.size()) {
                std::fprintf(stderr,"sly-runtime: skipped %s: provider failed to start\n",pkg.id.c_str());
                continue;
            }
            const auto reads = (pkg.worldRead ? WorldRead : 0u) | (pkg.playerRead ? PlayerRead : 0u)
                              | (pkg.entityRead ? EntityRead : 0u) | (pkg.gadgetRead ? GadgetRead : 0u)
                              | (pkg.cameraRead ? CameraRead : 0u)
                              | (pkg.cameraWrite ? CameraWrite : 0u) | (pkg.uiDraw ? UiDraw : 0u)
                              | (pkg.uiInput ? UiInput : 0u);
            if (!start(pkg.module,pkg.kind,pkg.key,reads,record,testWorld,&services,pkg.content,pkg.extended,pkg.panel,pkg.menu)) {
                reap(); // A service called during init can have failed too.
                std::fprintf(stderr,"sly-runtime: unable to start %s\n",pkg.id.c_str());
                continue;
            }
            slots.back()->id=pkg.id;
            slots.back()->providers=std::move(providers);
            std::printf("sly-runtime: active %s %s\n",pkg.id.c_str(),pkg.version.c_str());
        }
        // A library can contain unrelated mods. A failed provider blocks its
        // dependants only. F5 must still run the requested project, and an
        // empty Test World launch must never masquerade as a successful test.
        if (testWorld && std::none_of(slots.begin(), slots.end(), [](const auto& slot) {
                return (library::testProject.empty() || slot->id == library::testProject) && slot->usable();
            })) {
            std::fprintf(stderr, "sly-runtime: no active mod for the requested Test World run\n");
            return false;
        }
        return true;
    }
#endif
    if (testWorld && path && !path->empty()) {
        if (!ready) {
            std::fprintf(stderr, "sly-runtime: test world not ready\n");
            return false;
        }
        std::vector<uint8_t> module;
        std::string error;
        bool worldRequested = false;
        if (!ReadTestPackage(*path, module, error, &worldRequested)) {
            std::fprintf(stderr, "sly-runtime: rejected package: %s\n", error.c_str());
            return false;
        }
        // Only this explicit test launch grants the two base capabilities. No
        // overlay discovery, legacy package or manifest can opt itself in.
        if (worldRequested && envPath("SLY3_RUNTIME_TEST_WORLD_READ") != "1") {
            std::fprintf(stderr, "sly-runtime: world.read requires an explicit grant for this test\n");
            return false;
        }
        return start(std::move(module),"hud",{},worldRequested ? WorldRead : 0u,record,testWorld);
    }
#else
    (void)ready;
    (void)testWorld;
#endif
    return true;
}

#ifdef SLY_RUNTIME_BEHAVIOR
void GameHost::track(dev::History& events, const dev::Snapshot& snapshot)
{
    history = &events;
    if (events.observe(snapshot))
        for (const auto& slot : slots)
            if (slot->active) events.started(slot->id);
}

void GameHost::applyCamera(CAMERA& c) const
{
    if (!c.fMat) return;
    if (const auto* object = currentTestObject(g_psw)) object->camera(c);
    auto view = cameraView(c);
    if (!host.applyCamera(view)) return;
    const auto vec = [](Position v) { return glm::vec3(v.x, v.y, v.z); };
    const auto forward = vec(view.forward), up = vec(view.up);
    c.fovY = view.fovY;
    c.pos = vec(view.position);
    c.mat = glm::mat3(forward, glm::cross(up, forward), up);
    c.yaw = glm::degrees(std::atan2(forward.y, forward.x));
    c.pitch = glm::degrees(std::asin(std::clamp(forward.z, -1.f, 1.f)));
}

dev::Snapshot GameHost::inspect(int frame, unsigned int serial, bool paused)
{
    dev::Snapshot result;
    result.frame = static_cast<unsigned long long>(frame);
    if (!serial || !g_psw || g_psw->serial != serial || host.phase() != Phase::WorldReady)
        return result;

    // Separate read principal with its own call budget. With no mods running,
    // take the same player sample and establish a short read-only frame.
    if (!inspector.owner && host.grantInspector(inspector) != Status::Ok) return result;
    if (!simulation) {
        sampleControlledEntity(host);
        if (host.beginFrame() != Status::Ok) return result;
    }
    World world;
    EntityState sample;
    uint64_t handle{};
    const bool ready = host.world(inspector, world) == Status::Ok;
    const bool playerReady = ready && host.getPlayer(inspector, handle) == Status::Ok &&
        host.getEntityState(inspector, handle, sample) == Status::Ok;
    if (!simulation) host.endFrame();
    if (!ready) return result;

    auto profile = std::make_shared<dev::Profile>();
    profile->total = budget.totals();
    profile->mods.reserve(slots.size());
    for (const auto& slot : slots)
        profile->mods.push_back({slot->id, slot->kind, slot->active, budget.cost(slot->index),
                                 slot->guest.memoryBytes(), slot->stopReason()});
    result.profile = std::move(profile);
    result.inWorld = true;
    result.worldSerial = serial;
    result.record = world.record;
    result.worldEpoch = inspector.epoch;
    result.paused = paused;
    auto camera = CameraFromCm(g_cm);
    applyCamera(camera);
    if (camera.fMat && finiteVector(camera.pos) && finiteVector(camera.mat[0]) && finiteVector(camera.mat[2])
            && camera.fovY > 0.f && camera.fovY < 180.f) {
        result.camera = {true, components(camera.pos), components(camera.mat[0]), components(camera.mat[2]),
                         camera.fovY, activeCameraMode()};
    }

    auto entities = std::make_shared<std::vector<dev::Entity>>();
    entities->reserve(std::min<size_t>(dev::MaxEntities, g_psw->aupd.size() + 1));
    LO* player = playerReady ? PloPoCurrent(g_psw) : nullptr;
    if (appendEntity(*entities, player, true)) {
        result.playerActivation = player->nAdd;
        result.playerPosition = {sample.position.x, sample.position.y, sample.position.z};
        if (sample.flags & EntityState::HasVelocity)
            result.playerVelocity = {sample.velocity.x, sample.velocity.y, sample.velocity.z};
    }

    // Cap both source scanning and output. The controlled entity is always first,
    // even if its source index is beyond the scan limit.
    constexpr unsigned maxObjects = 32768;
    unsigned scanned{};
    for (const auto& entry : g_psw->aploAll) {
        if (++scanned > maxObjects || entities->size() == dev::MaxEntities) {
            result.truncated = true;
            break;
        }
        if (entry.get() != player) appendEntity(*entities, entry.get(), false);
    }
    result.entities = std::move(entities);
    return result;
}
#endif

void GameHost::beginSimulation(int frame)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    host.sampleCamera(cameraView(CameraFromCm(g_cm)));
    if (!slots.empty()) sampleControlledEntity(host);
    if (!library::replay.empty() && !simulation) replayAt(frame);
#endif
#ifdef SLY_RUNTIME_WASM
    currentFrame = static_cast<uint64_t>(frame);
    simulation = !slots.empty() && host.beginFrame() == Status::Ok;
#ifdef SLY_RUNTIME_BEHAVIOR
    playerEvents = {simulation};
#endif
    for (auto& slot : slots) {
        slot->guest.takeTraffic(); // Exclude registration, startup and replay work.
#ifdef SLY_RUNTIME_BEHAVIOR
        slot->simulation = simulation;
#endif
    }
#else
    (void)frame;
#endif
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool GameHost::preloadSea()
{
#ifdef SLY_RUNTIME_WASM
    // Keep game state and WASM on the game thread while the movie plays.
    // No synthetic input, elapsed game time, provider callbacks or AI ticks.
    if (simulation || library::testProject.empty() || !library::replay.empty()) return true;
    // The launcher shares this library with ordinary mods. Only the requested
    // standalone voyage may run during loading. Match by ID because a failed
    // provider can leave the live slots in a different order from the library.
    const auto pkg = std::find_if(library::enabled.begin(), library::enabled.end(),
        [](const auto& p) { return p.id == library::testProject; });
    if (pkg == library::enabled.end() || !pkg->seaLaunch || pkg->loadingMovie.empty() ||
        !pkg->dependencies.empty()) return true;
    const auto target = std::find_if(slots.begin(), slots.end(),
        [&](const auto& s) { return s->id == pkg->id; });
    if (target == slots.end()) return true;
    auto& slot = **target;
    if (!slot.usable() || !slot.guest.listens() || slot.guest.debugPaused()) return true;
    unsigned steps=0;
    for (; steps<64; ++steps) {
        if (host.beginFrame()!=Status::Ok) break;
        const auto result=budget.run(slot.index,[&] {
            return slot.guest.signal(sly::atlas::Preload,steps,0);
        });
        const bool more=result==WorkBudget::Result::Ok && slot.commands.flushSeaSetup();
        host.endFrame();
        const auto used=slot.guest.takeTraffic();
        budget.traffic(slot.index,used.imports,used.services);
        budget.finish(0,false);
        if (result==WorkBudget::Result::Failed) {
            slot.active=false;
            std::fprintf(stderr,"sly-runtime: sea setup failed: %s\n",slot.guest.error().c_str());
            return false;
        }
        if (!more) break;
    }
    if (steps) {
        std::printf("atlas: preloaded %u package requests before simulation\n",steps);
        commands::atlasApi::preload(&slot.commands.levels);
    }
#endif
    return true;
}

bool GameHost::activePackage(std::string_view id, bool requireMap)
{
    if (!current || id.empty()) return false;
    for (const auto& owner : current->slots)
        if (owner->id == id)
            return owner->active && owner->guest.alive() &&
                   (!requireMap || commands::atlasApi::ownsMap(&owner->commands.levels));
    return false;
}

// An input lease lives for one simulation step. A mod earns it on a mapped
// Toggle press and renews it by submitting a new modal canvas. The next open
// cycles to the next enabled input owner in library order.
bool GameHost::uiEnabled()
{
    if (current && commands::storyApi::modal()) return true;
    if (!current) return false;
    for (const auto& owner : current->slots)
        if (owner->interactive && owner->active && owner->guest.alive()) return true;
    return false;
}

bool GameHost::uiModal()
{
    if (current && commands::storyApi::modal()) return true;
    if (!current || current->modal >= current->slots.size()) return false;
    auto& owner = current->slots[current->modal];
    return owner->active && owner->guest.alive();
}

std::vector<ArenaCard> GameHost::arenaGallery()
{
    std::vector<ArenaCard> out;
    if (current && !uiModal()) {
        for (const auto& slot : current->slots)
            if (!slot->arenaTitle.empty() && !slot->scope && slot->active &&
                slot->guest.alive() && !slot->guest.debugPaused())
                out.push_back({slot->id, slot->arenaTitle});
    }
    return out;
}

bool GameHost::openArena(std::string_view id, bool watch)
{
    if (!current || uiModal() || current->arenaRecipient != NoRecipient) return false;
    for (auto& slot : current->slots) {
        if (slot->id != id || slot->arenaTitle.empty() || slot->scope ||
            slot->guest.debugPaused() || !slot->usable()) continue;
        // The garage consumed this frame's raw input. Deliver the selection to
        // this owner only, never to the next HUD in the ordinary chord cycle.
        current->pendingUi = {1, ui::Toggle, ui::Toggle, 0};
        current->arenaRecipient = slot->index;
        current->watchArena = watch;
        sly3::CancelGuestDrive();
        return true;
    }
    return false;
}

void GameHost::acceptedGadget(uint32_t item)
{
    if (current && current->simulation) current->host.acceptedGadget(item);
}

void GameHost::sampleUi(const ui::Input& input)
{
    if (!current) return;
    if (commands::storyApi::modal()) {
        sly3::CancelGuestDrive();
        current->pendingUi = {};
        current->releaseUi();
        commands::storyApi::sample(input);
        return;
    }
    if (!input.available || (input.pressed & ui::Toggle) || uiModal()) sly3::CancelGuestDrive();
    if (!input.available)
    {
        current->pendingUi = {};
        current->releaseUi();
        return;
    }
    const auto pressed = current->pendingUi.pressed | input.pressed;
    current->pendingUi = {1,pressed,input.held,0};
}

void GameHost::releaseUi()
{
    if (arenaRecipient != NoRecipient) pendingUi = {};
    arenaRecipient = NoRecipient;
    if (modal < slots.size()) slots[modal]->guest.clearUi();
    modal = NoRecipient;
}

size_t GameHost::uiRecipient()
{
    if (!pendingUi.available || commands::storyApi::modal()) return NoRecipient;
    if (uiModal()) return modal;
    if (arenaRecipient != NoRecipient) {
        if (arenaRecipient >= slots.size()) return NoRecipient;
        auto& target = slots[arenaRecipient];
        return !target->arenaTitle.empty() && !target->guest.debugPaused() && target->usable()
            ? arenaRecipient : NoRecipient;
    }
    if (!(pendingUi.pressed & ui::Toggle)) return NoRecipient;
    for (size_t j=0; j<slots.size(); ++j)
    {
        const auto i = (nextUi + j) % slots.size();
        if (slots[i]->interactive && slots[i]->usable())
        {
            nextUi = (i+1) % slots.size();
            return i;
        }
    }
    return NoRecipient;
}

void GameHost::drawUi(void (*draw)(const ui::Canvas&))
{
    if (!current || !draw) return;
    // The draw path sees only validated host-owned data. Keep the active
    // menu above any passive HUDs without re-entering the interpreter.
    for (const auto& slot : current->slots)
        if (slot->active && slot->guest.alive()) slot->commands.gameplay.draw(draw);
    for (bool foreground : {false,true})
        for (const auto& slot : current->slots)
        {
            if (!slot->canvas || !slot->active || !slot->guest.alive()) continue;
            const auto* data = slot->guest.uiCanvas();
            if (data && data->count && bool(data->modal)==foreground &&
                (!foreground || slot->index==current->modal)) draw(*data);
        }
    if (const auto* c = commands::storyApi::canvas()) draw(*c);
}

std::vector<VehicleCard> GameHost::vehicles()
{
    std::vector<VehicleCard> result;
    if (current) for (const auto& owner : current->slots) {
        if (!owner->scope || owner->kind != "vehicle" || owner->object || !owner->active || !owner->guest.alive()) continue;
        auto& card = result.emplace_back();
        card.key = owner->key;
        if (const auto* data = owner->guest.garage()) card.profile = *data;
    }
    return result;
}

const behavior::MotionResult* GameHost::motion(behavior::Kind kind, std::string_view key)
{
    if (current) for (const auto& owner : current->slots)
        if (owner->scope && owner->key == key && owner->guest.motion()
            && owner->guest.motion()->header.kind == kind) return owner->guest.motion();
    return nullptr;
}

const behavior::MotionResult* currentMotion(behavior::Kind kind, std::string_view key)
{
    return GameHost::motion(kind, key);
}

const behavior::StyleResult* GameHost::style(std::string_view key)
{
    if (current) for (const auto& owner : current->slots)
        if (owner->scope && owner->gadgetId >= 0 && owner->key == key) return owner->guest.style();
    return nullptr;
}

const behavior::StyleResult* currentStyle(std::string_view key) { return GameHost::style(key); }

const behavior::PanelResult* GameHost::panel(behavior::Kind kind, std::string_view key)
{
    if (current) for (const auto& owner : current->slots)
        if (owner->scope && owner->panel && owner->key == key
            && kind == (owner->gadgetId >= 0 ? behavior::Ability : behavior::Vehicle))
            return &*owner->panel;
    return nullptr;
}

const behavior::PanelResult* currentPanel(behavior::Kind kind, std::string_view key)
{
    return GameHost::panel(kind, key);
}

const behavior::PoseResult* GameHost::pose(behavior::Kind kind, std::string_view key)
{
    if (current) for (const auto& owner : current->slots)
        if (owner->scope && owner->pose && owner->key == key && owner->active && owner->guest.alive()
            && owner->pose->count && owner->pose->header.kind == kind)
            return &*owner->pose;
    return nullptr;
}

const behavior::PoseResult* currentPose(behavior::Kind kind, std::string_view key)
{
    return GameHost::pose(kind, key);
}

TestObject* currentTestObject(SW* world)
{
    if (!requestedObjectMode || !current || current->slots.size() != 1 || !sly3::FModTestWorld(world)) return nullptr;
    const auto& owner = current->slots.front();
    return owner->active && owner->scope && owner->guest.alive() && owner->object
        && owner->object->serial == world->serial ? owner->object.get() : nullptr;
}

void GameHost::Slot::preparePose(float seconds)
{
    if (object && (!object->layout || !object->ready || object->paused)) return;
    if (!pose) return;
    pose->count = 0;
    if (!simulation || !usable() || !scope || !g_psw) return;
    // A render pass can run multiple times. Only simulation calls into WAMR.
    // Start from the regular model pose and publish one validated owner snapshot.
    behavior::PoseResult next{};
    const auto request = [&](auto& input) {
        input.header.phase = behavior::ModelPose;
        if (dispatch(this, seconds, &input, sizeof input, &next, sizeof next)) *pose = next;
    };
    if (object) {
        behavior::VehicleFrame input{};
        input.header.kind = behavior::Vehicle;
        input.flags = behavior::Driving;
        request(input);
    } else if (gadgetId >= 0) {
        behavior::AbilityFrame input{};
        if (equippedPanelInput(gadgetId, input)) request(input);
    } else {
        const auto* car = sly3::PloModVehicleSpawned(g_psw);
        const auto* source = car ? sly3::SpawnSourceForVehicle(g_psw, car) : nullptr;
        if (!source || !source->addon || source->id != key) return;
        behavior::VehicleFrame input{};
        if (!driverPanelInput(g_psw, key, input)) {
            input = {};
            input.header.kind = behavior::Vehicle;
            input.flags = sly3::FModVehicleDriverActive(g_psw, car) ? behavior::Driving : behavior::Parked;
        }
        request(input);
    }
}

void GameHost::Slot::preparePanel()
{
    if (!panel) return;
    panel->count = 0;
    if (!simulation || !usable() || !scope) return;
    // At most one private snapshot per simulation tick. Publish only after
    // dispatch validated the entire response and all providers are alive.
    behavior::PanelResult next{};
    const auto request = [&](const auto& input) {
        if (dispatch(this, 0.f, &input, sizeof input, &next, sizeof next)) *panel = next;
    };
    if (gadgetId >= 0) {
        behavior::AbilityFrame input{};
        if (equippedPanelInput(gadgetId, input)) request(input);
    } else {
        behavior::VehicleFrame input{};
        if (driverPanelInput(g_psw, key, input)) request(input);
    }
}

std::shared_ptr<commands::assetApi::Store> GameHost::stageReloadAssets(const commands::assetApi::Files& files)
{
    return commands::assetApi::Store::stageReload(files);
}

dev::ReloadStatus GameHost::reload(std::vector<uint8_t> code, int frame,
                                   std::shared_ptr<commands::assetApi::Store> assets)
{
    const auto target = std::find_if(slots.begin(), slots.end(), [](const auto& s) {
        return s->id == library::testProject && s->usable();
    });
    if (target == slots.end()) return dev::ReloadStatus::Rejected;
    auto& guest = (*target)->guest;
    bool restart{};
    const bool ok = guest.replaceCode(std::move(code), &restart);
    if (ok) {
        auto& slot = **target;
        // A pending drive instruction belongs to the old module, even when
        // the replacement handles the same vehicle on the next step.
        if (slot.kind == "vehicle") sly3::CancelGuestDrive(slot.key);
        slot.commands.resetInstance();
        // Candidate initialization cannot invoke commands. Install the new
        // store only after commit and retirement, before the next update.
        if (assets) slot.commands.assets.swap(*assets);
        if (slot.gadgetId >= 0) sly3::ResetGuestRegistration(slot.gadgetId);
        if (slot.panel) slot.panel->count = 0;
        if (slot.pose) slot.pose->count = 0;
        if (modal == slot.index || arenaRecipient == slot.index) releaseUi();
    }
    std::printf("sly-runtime: reload %s %s at %d, HUD %zu bytes%s%s\n",
                library::testProject.c_str(), ok ? "applied" : "rejected", frame, host.message().size(),
                guest.error().empty() ? "" : " - ", guest.error().c_str());
    std::fflush(stdout);
    return ok ? dev::ReloadStatus::Applied : restart ? dev::ReloadStatus::RestartRequired : dev::ReloadStatus::Rejected;
}

void GameHost::replayAt(int frame)
{
    // Commands expire with the current world. Limit to one swap per outer frame.
    for (auto& step : library::replay) {
        if (step.module.empty() || frame < step.frame) continue;
        auto code = std::exchange(step.module, {});
        if (host.beginFrame() != Status::Ok) {
            std::fprintf(stderr, "sly-runtime: reload unavailable at %d\n",frame);
            return;
        }
        reload(std::move(code), frame);
        host.endFrame();
        return;
    }
}

// Detach outside physics iteration, after initialization or the last callback.
void GameHost::reap()
{
    for (auto it = slots.rbegin(); it != slots.rend(); ++it) {
        auto& slot = **it;
        if (slot.usable()) continue;
        if (history && !slot.failureReported) {
            history->stopped(slot.id, false);
            slot.failureReported = true;
        }
        slot.detach();
    }
}

void GameHost::Slot::detach()
{
    commands.resetInstance();
    commands.host = nullptr;
    commands.assets.clear();
    if (!scope) return;
    if (object) {
        object.reset();
    } else if (gadgetId >= 0) {
        DetachGuestGadget(gadgetId);
        sly3::RemoveGuestGadget(gadgetId);
        gadgetId = -1;
    } else if (kind == "vehicle") {
        sly3::StopGuestVehicle(g_psw, key);
        sly3::RemoveGuestVehicle(key);
    }
    scope.reset();
    if (!active) std::printf("sly-runtime: revoked %s %s\n", kind.c_str(), key.c_str());
}

// Diagnostics sent to the inspector are fixed categories, never error
// strings supplied by a guest, file names, or native addresses.
const char* GameHost::Slot::stopReason() const
{
    if (active) return "";
    if (dependencyStopped) return "dependencyStopped";
    const auto& why = guest.error();
    if (why.find("host call limit") != why.npos) return "hostCallLimit";
    if (why.find("instruction limit") != why.npos) return "instructionLimit";
    if (why == "out-of-range behavior response" || why == "behavior returned without a response")
        return "invalidResponse";
    return "trap";
}

bool GameHost::Slot::usable()
{
    if (!active) return false;
    if (!guest.alive()) {
        active=false;
        std::fprintf(stderr,"sly-runtime: quarantined %s: %s\n",id.c_str(),guest.error().c_str());
        return false;
    }
    for (auto* provider : providers) {
        if (provider->usable()) continue;
        active=false;
        dependencyStopped=true;
        guest.abandon();
        std::fprintf(stderr,"sly-runtime: quarantined %s: dependency %s stopped\n",id.c_str(),provider->id.c_str());
        return false;
    }
    return true;
}

bool GameHost::dispatch(void* context, float dt, const void* input, unsigned bytes, void* output, unsigned outputBytes)
{
    auto& owner = *static_cast<Slot*>(context);
    // A placed model still needs its own placement policy after simulation.
    // Permit only that zero-time callback while its own spawn ticket is being
    // committed. The pending command remains occupied throughout the call.
    if (!owner.simulation) {
        behavior::VehicleFrame request{};
        if (!owner.commands.committingPlacement() || dt!=0.f || !input || bytes!=sizeof request) return false;
        std::memcpy(&request,input,sizeof request);
        if (request.header.kind!=behavior::Vehicle || request.header.phase!=behavior::Placement) return false;
    }
    if (!owner.usable()) return false;
    const auto result = owner.budget.run(owner.index, [&] {
        return Guest::dispatch(&owner.guest, dt, input, bytes, output, outputBytes);
    });
    if (result == WorkBudget::Result::Skipped) {
        DispatchStatus::skipped();
        return false;
    }
    if (result == WorkBudget::Result::Failed) {
        owner.active = false;
        owner.guest.abandon();
        std::fprintf(stderr, "sly-runtime: quarantined behavior: %s\n", owner.guest.error().c_str());
        return false;
    }
    if (!owner.usable()) return false;
    // Count elapsed simulation steps separately from zero-time activation checks.
    if (dt > 0.f) ++owner.completed;
    return true;
}
#endif

void GameHost::update(float seconds)
{
#ifdef SLY_RUNTIME_WASM
#ifdef SLY_RUNTIME_BEHAVIOR
    // Close before callbacks. Menus, transitions and skipped simulation have
    // zero guest time and must never carry an edge into the next live frame.
    const auto events = playerEvents.finish(simulation && seconds > 0.f);
    if (!slots.empty()) sampleControlledEntity(host, events);
    if (simulation && seconds > 0.f) {
        for (auto& slot : slots) slot->preparePanel();
        for (auto& slot : slots) {
            if (auto* object = slot->object.get()) {
                if (!object->ready || object->paused || currentTestObject(g_psw) != object) continue;
                const float dt = std::min(seconds, .1f);
                behavior::DeckResult out{};
                const auto bytes = slot->guest.deckEnabled() ? sizeof out : sizeof out.motion;
                const bool accepted = dispatch(slot.get(), dt, &object->frame, sizeof object->frame, &out, bytes);
                object->frame.pressed = 0;
                if (!accepted) continue;
                object->advance(out, dt, currentFrame);
                slot->preparePose(dt);
            } else slot->preparePose(seconds);
        }
    }
    for (auto& slot : slots) slot->simulation = false;
    const auto recipient = simulation && seconds > 0.f ? uiRecipient() : NoRecipient;
    const auto previous = modal;
    modal = NoRecipient;
    auto input = std::exchange(pendingUi, ui::Input{});
    if (previous == NoRecipient) {
        input.pressed &= ui::Toggle;
        input.held &= ui::Toggle;
    }
    if (std::exchange(arenaRecipient, NoRecipient) != NoRecipient) {
        input = {};
        if (recipient != NoRecipient && previous == NoRecipient) {
            input = {1, ui::Toggle | (watchArena ? ui::Next : ui::Confirm), ui::Toggle, 0};
            if (std::getenv("SLY3_UI_TRACE"))
                std::printf("guest arena: open %s mode=%s\n", slots[recipient]->id.c_str(), watchArena ? "watch" : "play");
        }
    }
#endif
    for (auto& slot : slots) {
#ifdef SLY_RUNTIME_BEHAVIOR
        if (!slot->usable() || slot->scope) continue;
        if (slot->interactive)
            slot->guest.setUiInput(slot->index == recipient ? input : ui::Input{});
#endif
        if (!simulation || !slot->active || seconds <= 0.f) continue;
#ifdef SLY_RUNTIME_BEHAVIOR
        if (slot->guest.debugPaused()) continue;
#endif
        const auto result = budget.run(slot->index, [&] { return slot->guest.update(seconds); });
#ifdef SLY_RUNTIME_BEHAVIOR
        if (slot->index == recipient) {
            const auto* data = slot->guest.uiCanvas();
            if (result == WorkBudget::Result::Ok && data && data->modal) {
                if (input.pressed & ui::Back) slot->guest.clearUi();
                else modal = slot->index;
            }
        }
#endif
        if (result == WorkBudget::Result::Failed) {
            std::fprintf(stderr, "sly-runtime: quarantined guest: %s\n", slot->guest.error().c_str());
            slot->active = false;
        }
    }
    if (simulation) {
#ifdef SLY_RUNTIME_BEHAVIOR
        if (seconds > 0.f) {
            for (auto& slot : slots) {
                if (!slot->commands.topics || !slot->guest.listens() || !slot->usable() || slot->guest.debugPaused()) continue;
                for (uint32_t topic=3;topic<=5;++topic) {
                    if (!(slot->commands.topics & (1u<<topic))) continue;
                    const auto result=budget.run(slot->index,[&] {
                        uint32_t value=uint32_t(currentFrame), detail=uint32_t(std::min(seconds,1.f)*1000000.f);
                        return !slot->commands.event(topic,value,detail) || slot->guest.signal(topic,value,detail);
                    });
                    if (result==WorkBudget::Result::Failed) {
                        slot->active=false;
                        std::fprintf(stderr,"sly-runtime: quarantined guest event: %s\n",slot->guest.error().c_str());
                        break;
                    }
                }
            }
            // Commit after all callbacks. A trapped mod cannot leave work
            // behind or mutate an inventory midway through a native traversal.
            const bool allowDrive=previous==NoRecipient && modal==NoRecipient && !(input.pressed & ui::Toggle) && !commands::storyApi::modal();
            // The first successful motion wins. Later mods receive a conflict
            // instead of silently overriding the result observed by the first.
            bool moved=false;
            commands::gameplayApi::beginFrame(allowDrive);
            for (auto& slot : slots) if (slot->usable()) {
                auto& cmd=slot->commands;
                const float dt=slot->guest.debugPaused() ? 0.f : seconds;
                try {
                    cmd.story.tick(cmd,dt);
                    if (dt<=0.f) continue;
                    cmd.flush(allowDrive,moved);
                    cmd.levels.tick(cmd,dt);
                    cmd.animation.tick(cmd,dt);
                    cmd.scene.tick(cmd,dt);
                    cmd.materials.tick(cmd,dt);
                    cmd.environment.tick(cmd,dt);
                    cmd.gameplay.tick(cmd,dt);
                } catch (...) {
                    slot->active=false;
                    std::fprintf(stderr,"sly-runtime: guest simulation failed in slot %zu\n",size_t(slot->index));
                }
            }
        } else {
            for (auto& slot : slots) {
                slot->commands.cancelDrive();
                if (slot->usable()) slot->commands.story.tick(slot->commands,0.f);
            }
        }
#endif
        // Keep HUD, ability, vehicle, panel and provider imports in a single
        // host generation. No slot receives a fresh budget halfway through.
        host.endFrame();
        simulation = false;
        for (auto& slot : slots) {
            const auto used = slot->guest.takeTraffic();
            budget.traffic(slot->index, used.imports, used.services);
        }
    }
    budget.finish(currentFrame, seconds > 0.f);
#ifdef SLY_RUNTIME_BEHAVIOR
    reap();
#endif
#else
    (void)seconds;
#endif
}

void GameHost::unload()
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (current == this) playerEvents = {};
    pendingUi = {};
    releaseUi();
    nextUi = 0;
    inspector = {};
    library::replay.clear();
#endif
#ifdef SLY_RUNTIME_WASM
    if (simulation) host.endFrame();
    simulation = false;
    budget = {};
    // Stop consumers before their providers, including at a world transition.
    for (auto it=slots.rbegin(); it!=slots.rend(); ++it) {
        auto& slot=*it;
#ifdef SLY_RUNTIME_BEHAVIOR
        slot->usable();
#endif
        if (slot->active && slot->guest.listens()) {
            const bool entered = host.beginFrame() == Status::Ok;
            const bool ok = entered && slot->guest.notify(Guest::WorldEvent::Unloading);
            if (entered) host.endFrame();
            if (!ok) {
                std::fprintf(stderr, "sly-runtime: quarantined world_unloading: %s\n", slot->guest.error().c_str());
                slot->active = false;
                slot->guest.abandon();
            } else std::printf("sly-runtime: world_unloading\n");
        }
#ifdef SLY_RUNTIME_BEHAVIOR
        if (slot->scope) std::printf("sly-runtime: %s: %u behavior frame responses\n", slot->kind.c_str(), slot->completed);
        slot->detach();
#endif
        bool stopped = false;
        if (slot->active && host.beginFrame() == Status::Ok) {
            stopped = slot->guest.shutdown();
            if (!stopped)
                std::fprintf(stderr, "sly-runtime: guest shutdown failed: %s\n", slot->guest.error().c_str());
            else std::printf("sly-runtime: guest stopped, HUD %zu bytes\n", host.message().size());
#ifdef SLY_RUNTIME_BEHAVIOR
            if (!slot->id.empty()) std::printf("sly-runtime: released %s\n",slot->id.c_str());
#endif
            host.endFrame();
        }
#ifdef SLY_RUNTIME_BEHAVIOR
        if (history && !slot->failureReported) history->stopped(slot->id, stopped);
#endif
    }
    slots.clear();
#ifdef SLY_RUNTIME_BEHAVIOR
    if (history) history->unload();
    history = nullptr;
#endif
#endif
    if (host.phase() == Phase::WorldReady) host.unloadWorld();
}
} // namespace slyforge
