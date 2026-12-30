#include "guest.h"
#include "../guest_preflight.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "behavior_bridge.h"
#include "dev_debug.h"
#endif

#include <bit>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstddef>
#include <utility>
#include <optional>
#include <wasm_export.h>

#if WASM_ENABLE_INSTRUCTION_METERING != 1 || WASM_ENABLE_AOT || WASM_ENABLE_JIT || WASM_ENABLE_FAST_JIT
#error SlyForge requires a metered interpreter-only runtime
#endif

#if defined(SLY3_GUEST_IOS)
#include <TargetConditionals.h>
#if !TARGET_OS_IOS || TARGET_OS_SIMULATOR || TARGET_OS_MACCATALYST || !defined(__aarch64__) \
    || !defined(BH_PLATFORM_DARWIN) || !defined(BUILD_TARGET_AARCH64)
#error The iOS guest host requires a physical arm64 iPhone or iPad target
#endif
#if WASM_ENABLE_INTERP != 1 || WASM_ENABLE_FAST_INTERP || WASM_ENABLE_SHARED_MEMORY || WASM_DISABLE_HW_BOUND_CHECK != 1
#error The iOS guest host requires the classic interpreter with explicit memory bounds checks
#endif
#endif

namespace slyforge {
namespace {
constexpr int InitBudget = 1000000;
constexpr uint32_t StackBytes = 128 * 1024;

struct Binding {
    Host& host;
    Context who{};
    uint64_t frame{};
    uint32_t calls{}, permissions{};
    bool exceeded{}, servicing{}, unloading{};
    unsigned serviceCalls{};
    uint64_t logWindow{};
    unsigned logCount{};
    bool staging{};
    Guest::Services services{};
#ifdef SLY_RUNTIME_BEHAVIOR
    // Guest memory may change immediately after an import. Only the validated
    // host copy is visible to the renderer, and only while this owner is live.
    std::optional<ui::Canvas> canvas;
    ui::Input uiInput{};
    uint64_t uiSampleFrame{}, uiReadFrame{}, uiSubmitFrame{};
    bool updating{};
    bool debugUpdate{};
    uint32_t control{}, registration{};
    bool testWorld{};
    unsigned objectMode{};
    bool deck{};
    std::optional<behavior::StyleResult> style;
    std::optional<behavior::PartLayout> layout;
    std::optional<behavior::MotionResult> motion;
    std::optional<behavior::GarageResult> garage;
    std::array<uint8_t, sizeof(behavior::VehicleFrame)> input{};
    std::array<uint8_t, sizeof(behavior::PoseResult)> output{};
    uint32_t inputBytes{}, outputBytes{};
    bool read{}, submitted{};
#endif
};

Binding* acquire(wasm_module_inst_t module, bool service = false)
{
    auto* b = static_cast<Binding*>(wasm_runtime_get_custom_data(module));
    if (!b) return nullptr;
    // Meter attempts even if a service or shutdown body has no authority.
    // The host's own permission counter does not see frame I/O or bad input.
    if (service) ++b->serviceCalls;
    if (++b->calls > Host::MaxCalls) {
        b->exceeded = true;
        wasm_runtime_set_exception(module, "host call limit exceeded");
        return nullptr;
    }
    return b->servicing || b->unloading ? nullptr : b;
}

int32_t getVersion(wasm_exec_env_t env, uint32_t offset)
{
    auto module = wasm_runtime_get_module_inst(env);
    auto* b = acquire(module);
    if (!b) return int32_t(Status::Denied);
    if (!wasm_runtime_validate_app_addr(module, offset, 4)) return int32_t(Status::Invalid);
    void* out = wasm_runtime_addr_app_to_native(module, offset);
    if (!out) return int32_t(Status::Invalid);
    uint32_t version{};
    const auto status = b->host.version(b->who, version);
    static_assert(std::endian::native == std::endian::little);
    if (status == Status::Ok) std::memcpy(out, &version, sizeof(version));
    return int32_t(status);
}

int32_t getWorld(wasm_exec_env_t env, uint32_t offset)
{
    const auto module = wasm_runtime_get_module_inst(env);
    auto* b = acquire(module);
    if (!b) return int32_t(Status::Denied);
    if (!wasm_runtime_validate_app_addr(module, offset, 8)) return int32_t(Status::Invalid);
    void* out = wasm_runtime_addr_app_to_native(module, offset);
    if (!out) return int32_t(Status::Invalid);
    World world;
    const auto status = b->host.world(b->who, world);
    if (status == Status::Ok) std::memcpy(out, &world.handle, sizeof(world.handle));
    return int32_t(status);
}

template<class Result, class Query>
int32_t copyResult(wasm_exec_env_t env, uint32_t offset, Query query)
{
    const auto module = wasm_runtime_get_module_inst(env);
    auto* b = acquire(module);
    if (!b) return int32_t(Status::Denied);
    if (!wasm_runtime_validate_app_addr(module, offset, sizeof(Result))) return int32_t(Status::Invalid);
    void* out = wasm_runtime_addr_app_to_native(module, offset);
    if (!out) return int32_t(Status::Invalid);
    Result result{};
    const auto status = query(b->host, b->who, result);
    if (status == Status::Ok) std::memcpy(out, &result, sizeof(result));
    return int32_t(status);
}

int32_t getPlayer(wasm_exec_env_t env, uint32_t offset)
{
    return copyResult<uint64_t>(env, offset, [](Host& host, Context who, uint64_t& result) {
        return host.getPlayer(who, result);
    });
}

#ifdef SLY_RUNTIME_BEHAVIOR
int32_t getGadget(wasm_exec_env_t env, uint32_t item, uint32_t offset)
{
    static_assert(sizeof(StockGadget) == 16);
    return copyResult<StockGadget>(env, offset, [item, offset](Host& host, Context who, StockGadget& result) {
        // Count bad calls as well, including null output pointers.
        return offset ? host.getGadget(who, item, result) : Status::Invalid;
    });
}
#endif

int32_t getPosition(wasm_exec_env_t env, uint64_t handle, uint32_t offset)
{
    static_assert(sizeof(Position) == 12);
    return copyResult<Position>(env, offset, [handle](Host& host, Context who, Position& result) {
        return host.getPosition(who, handle, result);
    });
}

int32_t getEntityState(wasm_exec_env_t env, uint64_t handle, uint32_t offset)
{
    static_assert(sizeof(EntityState) == 36 && offsetof(EntityState, velocity) == 24);
    return copyResult<EntityState>(env, offset, [handle](Host& host, Context who, EntityState& result) {
        return host.getEntityState(who, handle, result);
    });
}

// One line per call. Take the id from the approved package, never guest memory.
// The window belongs to the instance, including all its behavior phases.
int32_t logMessage(wasm_exec_env_t env, uint32_t level, uint32_t offset, uint32_t length)
{
    auto mod = wasm_runtime_get_module_inst(env);
    auto* b = acquire(mod);
    if (!b || !(b->permissions & Basic) || !b->host.canInvoke(b->who)) return int32_t(Status::Denied);
    if (level > 2 || !offset || !length || length > 160 || !wasm_runtime_validate_app_addr(mod, offset, length))
        return int32_t(Status::Invalid);
    const auto* text = static_cast<const char*>(wasm_runtime_addr_app_to_native(mod, offset));
    if (!text) return int32_t(Status::Invalid);
    for (uint32_t i = 0; i < length; ++i)
        if (text[i] < ' ' || text[i] > '~') return int32_t(Status::Invalid);
    if (b->frame - b->logWindow >= 60 || !b->logWindow) {
        b->logWindow = b->frame;
        b->logCount = 0;
    }
    if (b->logCount >= 4) return int32_t(Status::Limit);
    ++b->logCount;
    static constexpr const char* levels[]{"info", "warning", "error"};
    const auto& id = b->services.modId;
    std::fprintf(stderr, "sly-mod [%s] %s: %.*s\n", id.empty() ? "preview" : id.c_str(),
                 levels[level], int(length), text);
    return int32_t(Status::Ok);
}

static_assert(sizeof(CameraView) == 40);
int32_t cameraState(wasm_exec_env_t env, uint32_t offset)
{
    return copyResult<CameraView>(env, offset, [](Host& h, Context c, CameraView& view) {
        return h.getCamera(c, view);
    });
}

int32_t cameraAcquire(wasm_exec_env_t env, uint32_t offset)
{
    return copyResult<uint64_t>(env, offset, [](Host& h, Context c, uint64_t& lease) {
        return h.acquireCamera(c, lease);
    });
}

int32_t cameraSetView(wasm_exec_env_t env, uint64_t lease, uint32_t offset)
{
    const auto module = wasm_runtime_get_module_inst(env);
    auto* b = acquire(module);
    if (!b) return int32_t(Status::Denied);
    CameraView view;
    if (!wasm_runtime_validate_app_addr(module, offset, sizeof(view))) return int32_t(Status::Invalid);
    const auto* src = wasm_runtime_addr_app_to_native(module, offset);
    if (!src) return int32_t(Status::Invalid);
    std::memcpy(&view, src, sizeof(view));
    return int32_t(b->host.setCamera(b->who, lease, view));
}

int32_t cameraSetFov(wasm_exec_env_t env, uint64_t lease, float degrees)
{
    auto* b = acquire(wasm_runtime_get_module_inst(env));
    return int32_t(b ? b->host.setCameraFov(b->who, lease, degrees) : Status::Denied);
}

int32_t cameraRelease(wasm_exec_env_t env, uint64_t lease)
{
    auto* b = acquire(wasm_runtime_get_module_inst(env));
    return int32_t(b ? b->host.releaseCamera(b->who, lease) : Status::Denied);
}

int32_t setMessage(wasm_exec_env_t env, uint32_t offset, uint32_t size)
{
    auto module = wasm_runtime_get_module_inst(env);
    auto* b = acquire(module);
    if (!b) return int32_t(Status::Denied);
    if (size > Host::MaxMessage) return int32_t(Status::Limit);
    if (!size) return int32_t(b->host.setMessage(b->who, {}));
    if (!wasm_runtime_validate_app_addr(module, offset, size)) return int32_t(Status::Invalid);
    auto* text = static_cast<const char*>(wasm_runtime_addr_app_to_native(module, offset));
    if (!text) return int32_t(Status::Invalid);
    return int32_t(b->host.setMessage(b->who, {text, size}));
}

#ifdef SLY_RUNTIME_BEHAVIOR
int32_t readFrame(wasm_exec_env_t env, uint32_t offset, uint32_t size)
{
    const auto mod = wasm_runtime_get_module_inst(env);
    auto* b = acquire(mod);
    if (!b || !b->control || !b->inputBytes || b->read) return int32_t(Status::Denied);
    if (size != b->inputBytes || !wasm_runtime_validate_app_addr(mod, offset, size)) return int32_t(Status::Invalid);
    auto* target = wasm_runtime_addr_app_to_native(mod, offset);
    if (!target) return int32_t(Status::Invalid);
    std::memcpy(target, b->input.data(), size);
    b->read = true;
    return int32_t(Status::Ok);
}

int32_t submitFrame(wasm_exec_env_t env, uint32_t offset, uint32_t size)
{
    const auto mod = wasm_runtime_get_module_inst(env);
    auto* b = acquire(mod);
    if (!b || !b->control || !b->read || b->submitted || !b->outputBytes) return int32_t(Status::Denied);
    if (size != b->outputBytes || !wasm_runtime_validate_app_addr(mod, offset, size)) return int32_t(Status::Invalid);
    const auto* source = wasm_runtime_addr_app_to_native(mod, offset);
    if (!source || std::memcmp(source, b->input.data(), sizeof(behavior::Header))) return int32_t(Status::Invalid);
    std::memcpy(b->output.data(), source, size);
    b->submitted = true;
    return int32_t(Status::Ok);
}

int32_t readUiInput(wasm_exec_env_t env, uint32_t offset, uint32_t size)
{
    const auto mod = wasm_runtime_get_module_inst(env);
    auto* b = acquire(mod);
    if (!b || !b->updating) return int32_t(Status::Denied);
    if (auto s = b->host.authorizeUi(b->who, UiInput); s != Status::Ok) return int32_t(s);
    if (b->uiReadFrame == b->frame) return int32_t(Status::Limit);
    if (size != sizeof(ui::Input) || !wasm_runtime_validate_app_addr(mod, offset, size))
        return int32_t(Status::Invalid);
    auto* out = wasm_runtime_addr_app_to_native(mod, offset);
    if (!out) return int32_t(Status::Invalid);
    const auto sample = b->uiSampleFrame == b->frame ? b->uiInput : ui::Input{};
    std::memcpy(out, &sample, sizeof(sample));
    b->uiReadFrame = b->frame;
    return int32_t(Status::Ok);
}

int32_t submitUi(wasm_exec_env_t env, uint32_t offset, uint32_t size)
{
    const auto mod = wasm_runtime_get_module_inst(env);
    auto* b = acquire(mod);
    if (!b || !b->updating) return int32_t(Status::Denied);
    if (auto s = b->host.authorizeUi(b->who, UiDraw); s != Status::Ok) return int32_t(s);
    if (b->uiSubmitFrame == b->frame) return int32_t(Status::Limit);
    if (size != sizeof(ui::Canvas) || !wasm_runtime_validate_app_addr(mod, offset, size))
        return int32_t(Status::Invalid);
    const auto* src = wasm_runtime_addr_app_to_native(mod, offset);
    if (!src) return int32_t(Status::Invalid);
    ui::Canvas candidate;
    std::memcpy(&candidate, src, sizeof(candidate));
    if (!ui::valid(candidate)) return int32_t(Status::Invalid);
    if (candidate.modal && (!(b->permissions & UiInput) || b->uiSampleFrame != b->frame ||
                            b->uiInput.available != 1)) return int32_t(Status::Denied);
    if (candidate.count) b->canvas = candidate;
    else b->canvas.reset();
    b->uiSubmitFrame = b->frame;
    return int32_t(Status::Ok);
}
#endif

int32_t callService(wasm_exec_env_t env, uint32_t offset, uint32_t length, uint32_t method,
                    uint32_t value, uint32_t outOffset)
{
    auto mod = wasm_runtime_get_module_inst(env);
    auto* b = acquire(mod, true);
    if (!b || !b->host.canInvoke(b->who)) return int32_t(Status::Denied);
    if (b->serviceCalls > Guest::MaxServiceCalls) return int32_t(Status::Limit);
    if (!length || length > 64 || !wasm_runtime_validate_app_addr(mod, offset, length) ||
        !wasm_runtime_validate_app_addr(mod, outOffset, 4)) return int32_t(Status::Invalid);
    const auto* name = static_cast<const char*>(wasm_runtime_addr_app_to_native(mod, offset));
    auto* out = wasm_runtime_addr_app_to_native(mod, outOffset);
    if (!name || !out) return int32_t(Status::Invalid);
    for (const auto& [id, provider] : b->services.targets) {
        if (id != std::string_view(name,length)) continue;
        uint32_t result{};
        const auto status=provider->invoke(method,value,result);
        if (status==Status::Ok) std::memcpy(out,&result,sizeof(result));
        return int32_t(status);
    }
    return int32_t(Status::Denied);
}

int32_t runCommand(wasm_exec_env_t env, uint32_t opcode, uint32_t input, uint32_t inputSize,
                   uint32_t output, uint32_t outputSize)
{
    auto mod = wasm_runtime_get_module_inst(env);
    auto* b = acquire(mod);
    if (!b || !b->host.canInvoke(b->who) || b->staging) return int32_t(Status::Denied);
    if (!b->services.command) return int32_t(Status::Unsupported);
    constexpr uint32_t cap = 1024;
    auto valid = [mod](uint32_t p, uint32_t n) {
        return !n || (p && n <= cap && wasm_runtime_validate_app_addr(mod, p, n));
    };
    if (!valid(input, inputSize) || !valid(output, outputSize)) return int32_t(Status::Invalid);
    auto* src = inputSize ? wasm_runtime_addr_app_to_native(mod, input) : nullptr;
    auto* dst = outputSize ? wasm_runtime_addr_app_to_native(mod, output) : nullptr;
    if ((inputSize && !src) || (outputSize && !dst)) return int32_t(Status::Invalid);
    alignas(8) unsigned char in[cap]{}, out[cap]{};
    if (inputSize) std::memcpy(in, src, inputSize);
    int32_t code;
    try {
#ifdef SLY_RUNTIME_BEHAVIOR
        if (opcode == sly::debug::Probe) {
            if (!b->debugUpdate || !dev::activeDebug) return int32_t(Status::Denied);
            code = int32_t(dev::activeDebug->checkpoint(in, inputSize, out, outputSize, b->calls));
        } else
#endif
            code = b->services.command(b->services.commandOwner, b->who, opcode, in, inputSize, out, outputSize);
    } catch (...) { return int32_t(Status::Internal); }
    if (code == int32_t(Status::Ok) && outputSize) std::memcpy(dst, out, outputSize);
    return code;
}

struct Library {
    const std::thread::id thread = std::this_thread::get_id();
    // WAMR keeps and sorts this array in place.
#ifdef SLY_RUNTIME_BEHAVIOR
    static constexpr unsigned Count = 19;
#else
    static constexpr unsigned Count = 14;
#endif
    NativeSymbol symbols[Count]{
        {"sly_mod_command", reinterpret_cast<void*>(runCommand), "(iiiii)i", nullptr},
#ifdef SLY_RUNTIME_BEHAVIOR
        {"sly_mod_read_frame", reinterpret_cast<void*>(readFrame), "(ii)i", nullptr},
        {"sly_mod_submit_frame", reinterpret_cast<void*>(submitFrame), "(ii)i", nullptr},
        {"sly_gadget_get_state", reinterpret_cast<void*>(getGadget), "(ii)i", nullptr},
        {"sly_ui_input", reinterpret_cast<void*>(readUiInput), "(ii)i", nullptr},
        {"sly_ui_submit", reinterpret_cast<void*>(submitUi), "(ii)i", nullptr},
#endif
        {"sly_camera_get_state", reinterpret_cast<void*>(cameraState), "(i)i", nullptr},
        {"sly_camera_acquire", reinterpret_cast<void*>(cameraAcquire), "(i)i", nullptr},
        {"sly_camera_set_view", reinterpret_cast<void*>(cameraSetView), "(Ii)i", nullptr},
        {"sly_camera_set_fov", reinterpret_cast<void*>(cameraSetFov), "(If)i", nullptr},
        {"sly_camera_release", reinterpret_cast<void*>(cameraRelease), "(I)i", nullptr},
        {"sly_mod_call", reinterpret_cast<void*>(callService), "(iiiii)i", nullptr},
        {"sly_runtime_get_api_version", reinterpret_cast<void*>(getVersion), "(i)i", nullptr},
        {"sly_world_get_current", reinterpret_cast<void*>(getWorld), "(i)i", nullptr},
        {"sly_player_get_entity", reinterpret_cast<void*>(getPlayer), "(i)i", nullptr},
        {"sly_runtime_log", reinterpret_cast<void*>(logMessage), "(iii)i", nullptr},
        {"sly_entity_get_state", reinterpret_cast<void*>(getEntityState), "(Ii)i", nullptr},
        {"sly_entity_get_position", reinterpret_cast<void*>(getPosition), "(Ii)i", nullptr},
        {"sly_hud_set_message", reinterpret_cast<void*>(setMessage), "(ii)i", nullptr}
    };
    bool initialized = wasm_runtime_init();
    bool ready = initialized && wasm_runtime_register_natives("sly", symbols, std::size(symbols));
    ~Library() { if (initialized) wasm_runtime_destroy(); }
};
} // namespace

struct Guest::Instance {
    Binding binding;
    std::vector<uint8_t> bytes; // WAMR owns views into this mutable buffer until unload
    wasm_module_t module{};
    wasm_module_inst_t mod{};
    wasm_exec_env_t env{};
    wasm_function_inst_t init{}, update{}, shutdown{}, service{}, event{};
    bool running{}, notified{};

    explicit Instance(Host& host) : binding{host} {}
    ~Instance()
    {
        if (binding.who.owner) binding.host.revoke(binding.who);
        if (env) wasm_runtime_destroy_exec_env(env);
        if (mod) wasm_runtime_deinstantiate(mod);
        if (module) wasm_runtime_unload(module);
    }

    bool call(wasm_function_inst_t fn, uint32_t argc, uint32_t* words, int budget, std::string& error, Traffic* traffic = nullptr)
    {
        if (running) { error = "recursive guest entry"; return false; }
        if (!binding.host.canInvoke(binding.who)) { error = "inactive guest context"; return false; }
        running = true;
        if (binding.frame != binding.host.frameSerial()) {
            binding.frame = binding.host.frameSerial();
            binding.calls = binding.serviceCalls = 0;
        }
        const unsigned calls = binding.calls, requests = binding.serviceCalls;
        binding.exceeded = false;
        wasm_runtime_set_instruction_count_limit(env, budget);
        const bool ok = wasm_runtime_call_wasm(env, fn, argc, words);
        running = false;
        if (traffic) {
            traffic->imports += binding.calls - calls;
            traffic->services += binding.serviceCalls - requests;
        }
        const char* cause = wasm_runtime_get_exception(mod);
        if (!ok || cause || binding.exceeded) {
            error = cause ? cause : (binding.exceeded ? "host call limit exceeded" : "WAMR call failed");
            return false;
        }
        return true;
    }
};

Guest::Guest(Host& value) : host(value) {}
Guest::~Guest() = default;

uint64_t Guest::memoryBytes() const
{
    if (!instance) return 0;
    auto memory = wasm_runtime_get_default_memory(instance->mod);
    return memory ? uint64_t(wasm_memory_get_cur_page_count(memory)) * wasm_memory_get_bytes_per_page(memory) : 0;
}

void Guest::abandon() { instance.reset(); }

bool Guest::load(std::vector<uint8_t> module, uint32_t requested, uint32_t approved, const Services* services)
{
    return instantiate(std::move(module), requested, approved, services, nullptr);
}

bool Guest::instantiate(std::vector<uint8_t> module, uint32_t requested, uint32_t approved,
                        const Services* services, const Context* replacing)
{
    diagnostic.clear();
    if (instance) { diagnostic = "guest already active"; return false; }
    if (host.phase() != Phase::WorldReady) { diagnostic = "no active world"; return false; }
    const auto control = requested & (AbilityControl | VehicleControl);
    if (((requested & UiMenu) && control != VehicleControl)
        || ((requested & HudPanel) && !control) || (control && ((control != AbilityControl && control != VehicleControl)
        || (requested & ~(HudPanel | UiMenu | CameraRead | CameraWrite)) != (Basic | control)))) {
        diagnostic = "invalid behavior grant";
        return false;
    }
    if (!ValidateGuest(module.data(), module.size(), diagnostic, control != 0, services && services->provide, services && !services->targets.empty(),
                       requested & CameraRead, requested & CameraWrite, requested & UiDraw, requested & UiInput, requested & GadgetRead)) return false;
    auto staged = std::make_unique<Instance>(host);
#ifdef SLY_RUNTIME_BEHAVIOR
    staged->binding.control = control;
#endif
    staged->binding.permissions = requested;
    staged->binding.staging = replacing != nullptr;
    const auto grant = replacing ? host.stageReplacement(*replacing, staged->binding.who)
                                 : host.grant(requested, approved, staged->binding.who);
    if (grant != Status::Ok) {
        diagnostic = "guest grant rejected";
        return false;
    }
    static Library library;
    if (!library.ready || library.thread != std::this_thread::get_id()) {
        diagnostic = "WAMR unavailable on this thread";
        return false;
    }
    staged->bytes = std::move(module);
    char reason[256]{};
    staged->module = wasm_runtime_load(staged->bytes.data(), uint32_t(staged->bytes.size()), reason, sizeof(reason));
    if (!staged->module) { diagnostic = reason; return false; }
    // Zero extra host-managed heap. All guest data stays within the declared memory cap.
    staged->mod = wasm_runtime_instantiate(staged->module, StackBytes, 0, reason, sizeof(reason));
    if (!staged->mod) { diagnostic = reason; return false; }
    wasm_runtime_set_custom_data(staged->mod, &staged->binding);
    staged->env = wasm_runtime_create_exec_env(staged->mod, StackBytes);
    if (services) {
        staged->binding.services=*services;
        if (services->provide) {
            staged->service=wasm_runtime_lookup_function(staged->mod,"sly_mod_service");
            if (!staged->service) { diagnostic="missing service export"; return false; }
        }
    }
    staged->init = wasm_runtime_lookup_function(staged->mod, "sly_mod_init");
    staged->update = wasm_runtime_lookup_function(staged->mod, "sly_mod_update");
    staged->event = wasm_runtime_lookup_function(staged->mod, "sly_mod_event");
    staged->shutdown = wasm_runtime_lookup_function(staged->mod, "sly_mod_shutdown");
    if (!staged->env || !staged->init || !staged->update || !staged->shutdown) {
        diagnostic = "execution environment or lifecycle unavailable";
        return false;
    }
    uint32_t result{};
    if (!staged->call(staged->init, 0, &result, InitBudget, diagnostic)) return false;
    if (result) { diagnostic = "sly_mod_init returned " + std::to_string(int32_t(result)); return false; }
    instance = std::move(staged);
    return true;
}

Status Guest::invoke(uint32_t method, uint32_t input, uint32_t& result)
{
    if (!instance || instance->binding.unloading || !instance->service) return Status::Denied;
    if (instance->running || !host.canInvoke(instance->binding.who)) return Status::NotReady;
    uint32_t args[]{method,input};
    instance->binding.servicing=true;
    if (!instance->call(instance->service,2,args,10000,diagnostic,&traffic)) {
        instance.reset();
        return Status::Internal;
    }
    instance->binding.servicing=false;
    result=args[0];
    return Status::Ok;
}

bool Guest::replaceCode(std::vector<uint8_t> module, bool* restartRequired)
{
    if (restartRequired) *restartRequired = false;
    diagnostic.clear();
    if (!instance || instance->running || instance->binding.unloading || !host.canInvoke(instance->binding.who)) {
        diagnostic = "reload requires a live guest at a world safe point";
        return false;
    }
    const auto& binding = instance->binding;
    // Service calls can mutate another guest during candidate initialization.
    // Keep both directions out of a code-only transaction until graph reload exists.
    if (binding.services.provide || !binding.services.targets.empty()) {
        if (restartRequired) *restartRequired = true;
        diagnostic = "restart required for service bindings";
        return false;
    }
    Guest candidate(host);
    if (!candidate.instantiate(std::move(module), binding.permissions, binding.permissions, &binding.services, &binding.who)) {
        diagnostic = candidate.error();
        return false;
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    if (binding.registration && (candidate.registration(binding.testWorld, binding.objectMode) != binding.registration
        || deckEnabled() != candidate.deckEnabled()
        || bool(layout()) != bool(candidate.layout())
        || (layout() && (layout()->count != candidate.layout()->count ||
            std::memcmp(layout()->nodes, candidate.layout()->nodes, layout()->count * sizeof(unsigned)))))) {
        if (restartRequired) *restartRequired = true;
        diagnostic = "restart required for changed or invalid registration";
        return false;
    }
#endif
    if (candidate.listens() && !candidate.notify(WorldEvent::Loaded)) {
        diagnostic = candidate.error();
        return false;
    }
    if (host.commitReplacement(binding.who, candidate.instance->binding.who) != Status::Ok) {
        diagnostic = "reload could not transfer ownership";
        return false;
    }
    instance.swap(candidate.instance);
    instance->binding.staging = false;
    // Retirement cannot undo a committed swap. Block old callbacks from
    // touching the new HUD, even if the old guest has no event export.
    if (candidate.listens() && !candidate.notify(WorldEvent::Unloading)) {
        diagnostic = "reloaded, retired event failed: " + candidate.error();
    } else {
        candidate.instance->binding.unloading = true;
        if (!candidate.shutdown()) diagnostic = "reloaded, retired shutdown failed: " + candidate.error();
    }
    return true;
}

bool Guest::listens() const { return instance && instance->event; }

bool Guest::signal(uint32_t topic, uint32_t value, uint32_t detail)
{
    if (topic < 3 || !listens() || instance->running || instance->binding.unloading || !instance->notified)
        return false;
    uint32_t args[]{topic, value, detail};
    if (instance->call(instance->event, 3, args, UpdateBudget, diagnostic, &traffic)) return true;
    abandon();
    return false;
}

bool Guest::notify(WorldEvent type)
{
    if (!listens() || instance->running || instance->binding.unloading) return false;
    const bool closing = type == WorldEvent::Unloading;
    if ((!closing && type != WorldEvent::Loaded) || instance->notified != closing) return false;
    // These are lifetime signals only. Never expose a record, address or
    // implicit world handle, even when the module has world.read.
    uint32_t args[]{static_cast<uint32_t>(type), 0, 0};
    instance->binding.unloading = closing;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (closing) clearUi();
#endif
    if (!instance->call(instance->event, 3, args, UpdateBudget, diagnostic)) {
        abandon();
        return false;
    }
    instance->notified = true;
    return true;
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool Guest::debugPaused() const
{
    return dev::activeDebug && instance && dev::activeDebug->paused() &&
        dev::activeDebug->accepts(instance->binding.services.modId, instance->binding.who);
}
#endif

bool Guest::update(float dt)
{
    if (!instance || instance->binding.unloading) return false;
    if (!std::isfinite(dt) || dt < 0) {
#ifdef SLY_RUNTIME_BEHAVIOR
        clearUi();
#endif
        return false;
    }
    uint32_t word = std::bit_cast<uint32_t>(dt);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (debugPaused()) return true;
    instance->binding.updating = !instance->binding.control;
    auto& b = instance->binding;
    b.debugUpdate = dev::activeDebug && b.updating && !instance->event && !instance->service &&
        b.services.targets.empty() && dev::activeDebug->accepts(b.services.modId, b.who);
#endif
    const bool ok = instance->call(instance->update, 1, &word, UpdateBudget, diagnostic, &traffic);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (b.debugUpdate) dev::activeDebug->returned(ok, b.calls);
    b.debugUpdate = false;
    instance->binding.updating = false;
#endif
    if (ok) return true;
    instance.reset();
    return false;
}

#ifdef SLY_RUNTIME_BEHAVIOR
void Guest::setUiInput(const ui::Input& input)
{
    if (!instance) return;
    auto& b = instance->binding;
    if (b.unloading || !(b.permissions & UiInput) || !host.canInvoke(b.who)) return;
    constexpr unsigned actions = ui::Up | ui::Down | ui::Left | ui::Right | ui::Confirm |
        ui::Back | ui::Previous | ui::Next | ui::Toggle;
    b.uiSampleFrame = host.frameSerial();
    b.uiInput = input.available == 1 && !input.reserved && !((input.pressed | input.held) & ~actions)
        ? input : ui::Input{};
    if (!b.uiInput.available && b.canvas && b.canvas->modal) b.canvas.reset();
}

const ui::Canvas* Guest::uiCanvas() const
{
    if (!instance) return nullptr;
    const auto& b = instance->binding;
    if (!b.canvas || b.unloading || !host.ownsUi(b.who)) return nullptr;
    if (b.canvas->modal && b.uiSubmitFrame != host.frameSerial()) return nullptr;
    return &*b.canvas;
}

void Guest::clearUi()
{
    if (!instance) return;
    auto& b = instance->binding;
    b.canvas.reset();
    b.uiInput = {};
    b.uiSampleFrame = 0;
}

const behavior::StyleResult* Guest::style() const
{
    return instance && instance->binding.style ? &*instance->binding.style : nullptr;
}

const behavior::PartLayout* Guest::layout() const
{
    return instance && instance->binding.layout ? &*instance->binding.layout : nullptr;
}

const behavior::MotionResult* Guest::motion() const
{
    return instance && instance->binding.motion ? &*instance->binding.motion : nullptr;
}

const behavior::GarageResult* Guest::garage() const
{
    return instance && instance->binding.garage ? &*instance->binding.garage : nullptr;
}

bool Guest::deckEnabled() const
{
    return instance && instance->binding.deck;
}

unsigned Guest::registration(bool testWorld, unsigned objectMode)
{
    if (!instance || instance->binding.registration) return 0;
    using namespace behavior;
    if (objectMode && (!testWorld || (objectMode != ObjectAir && objectMode != ObjectWater)
        || instance->binding.control != VehicleControl
        || instance->binding.permissions != (Basic | VehicleControl))) return 0;
    unsigned action{};
    const auto requestLayout = [&](auto frame) {
        frame.header.phase = ModelLayout;
        PartLayout parts{};
        if (!dispatch(this, 0.f, &frame, sizeof frame, &parts, sizeof parts)) return false;
        instance->binding.layout = parts;
        return true;
    };
    const auto requestMotion = [&](auto frame) {
        frame.header.phase = MotionProfile;
        MotionResult motion{};
        if (!dispatch(this, 0.f, &frame, sizeof frame, &motion, sizeof motion)) return false;
        instance->binding.motion = motion;
        return true;
    };
    if (instance->binding.control == AbilityControl) {
        AbilityFrame frame{};
        frame.header = {Ability, Register};
        frame.testWorld = testWorld;
        frame.context = SupportsStyle | SupportsMotion | SupportsParts;
        AbilityResult result{};
        if (!dispatch(this, 0.f, &frame, sizeof frame, &result, sizeof result)) return 0;
        action = result.actions & ~(DefineStyle | DefineMotion | DefineParts);
        if ((result.actions & DefineParts) && !requestLayout(frame)) return 0;
        if ((result.actions & DefineMotion) && !requestMotion(frame)) return 0;
        if (result.actions & DefineStyle) {
            frame.header.phase = Appearance;
            StyleResult style{};
            if (!dispatch(this, 0.f, &frame, sizeof frame, &style, sizeof style)) return 0;
            instance->binding.style = style;
        }
    } else if (instance->binding.control == VehicleControl) {
        VehicleFrame frame{};
        frame.header = {Vehicle, Register};
        frame.testWorld = testWorld;
        frame.health = (objectMode ? SupportsObject : SupportsMotion) | SupportsParts;
        if (objectMode == ObjectWater) frame.health |= SupportsDeck;
        if (instance->binding.permissions & UiMenu) frame.health |= SupportsGarage;
        VehicleResult result{};
        if (!dispatch(this, 0.f, &frame, sizeof frame, &result, sizeof result)) return 0;
        action = unsigned(result.action) & ~(DefineMotion | DefineGarage | DefineParts | DefineObject | DefineDeck);
        instance->binding.deck = objectMode == ObjectWater && (result.action & DefineDeck);
        if ((result.action & DefineParts) && !requestLayout(frame)) return 0;
        if ((result.action & DefineMotion) && !requestMotion(frame)) return 0;
        if (result.action & DefineGarage) {
            frame.header.phase = GarageProfile;
            GarageResult card{};
            if (!dispatch(this, 0.f, &frame, sizeof frame, &card, sizeof card)) return 0;
            instance->binding.garage = card;
        }
    }
    instance->binding.testWorld = testWorld;
    instance->binding.objectMode = objectMode;
    instance->binding.registration = action;
    return action;
}

bool Guest::dispatch(void* context, float dt, const void* input, unsigned bytes, void* output, unsigned outputBytes)
{
    auto* guest = static_cast<Guest*>(context);
    if (!guest || !guest->instance || !input || !output || bytes < sizeof(behavior::Header)) return false;
    auto& b = guest->instance->binding;
    behavior::Header header{};
    std::memcpy(&header, input, sizeof(header));
    const bool ability = b.control == AbilityControl && header.kind == behavior::Ability;
    const bool vehicle = b.control == VehicleControl && header.kind == behavior::Vehicle;
    const bool object = header.phase == behavior::ObjectControl;
    static_assert(sizeof(behavior::ObjectFrame) <= sizeof b.input && sizeof(behavior::DeckResult) <= sizeof b.output);
    if (object && (!vehicle || !b.objectMode || !b.testWorld || !b.registration || !(dt > 0.f))) return false;
    if (b.objectMode && !object && header.phase != behavior::ModelPose) return false;
    static_assert(sizeof(behavior::StyleResult) <= sizeof b.output && sizeof(behavior::MenuResult) <= sizeof b.output);
    static_assert(sizeof(behavior::GarageResult) <= sizeof b.output);
    static_assert(sizeof(behavior::PanelResult) <= sizeof b.output && sizeof(behavior::PartLayout) <= sizeof b.output);
    const bool layout = header.phase == behavior::ModelLayout;
    if (layout && (b.registration || b.layout || dt != 0.f)) return false;
    const bool pose = header.phase == behavior::ModelPose;
    if (pose && (!b.registration || !b.layout || !(dt > 0.f))) return false;
    const bool garage = header.phase == behavior::GarageProfile;
    if (garage && (!vehicle || !(b.permissions & UiMenu) || b.registration || b.garage || dt != 0.f)) return false;
    const bool motion = header.phase == behavior::MotionProfile;
    if (motion && (b.registration || b.motion || dt != 0.f)) return false;
    const bool style = header.phase == behavior::Appearance;
    if (style && (!ability || b.registration || dt != 0.f)) return false;
    const bool menu = header.phase == behavior::MenuLayout;
    if (menu && (!vehicle || !(b.permissions & UiMenu) || dt != 0.f)) return false;
    const bool panel = header.phase == behavior::Presentation;
    if (panel && (!(b.permissions & HudPanel) || dt != 0.f)) return false;
    if ((!ability && !vehicle) || b.inputBytes || !std::isfinite(dt) || dt < 0.f
        || bytes != (object ? sizeof(behavior::ObjectFrame) : ability ? sizeof(behavior::AbilityFrame) : sizeof(behavior::VehicleFrame))
        || outputBytes != (object ? (b.deck ? sizeof(behavior::DeckResult) : sizeof(behavior::ObjectResult)) : layout ? sizeof(behavior::PartLayout) : pose ? sizeof(behavior::PoseResult)
                              : garage ? sizeof(behavior::GarageResult)
                              : motion ? sizeof(behavior::MotionResult) : style ? sizeof(behavior::StyleResult) : menu ? sizeof(behavior::MenuResult) : panel ? sizeof(behavior::PanelResult) : ability ? sizeof(behavior::AbilityResult) : sizeof(behavior::VehicleResult))) return false;
    if (object) {
        behavior::ObjectFrame frame;
        std::memcpy(&frame, input, sizeof frame);
        if (frame.mode != b.objectMode) return false;
    }
    std::memcpy(b.input.data(), input, bytes);
    b.inputBytes = bytes;
    b.outputBytes = outputBytes;
    b.read = b.submitted = false;
    if (!guest->update(dt)) return false; // trap destroys the binding
    b.inputBytes = b.outputBytes = 0;
    if (!b.submitted) {
        guest->diagnostic = "behavior returned without a response";
        guest->instance.reset();
        return false;
    }
    const auto validate = [&]<class Frame, class Reply>() {
        Frame frame;
        Reply reply;
        std::memcpy(&frame, input, sizeof frame);
        std::memcpy(&reply, b.output.data(), sizeof reply);
        return behavior::valid(frame, reply);
    };
    if (pose) {
        behavior::PoseResult reply;
        std::memcpy(&reply, b.output.data(), sizeof reply);
        if (!behavior::validPose(header, *b.layout, reply)) {
            guest->diagnostic = "out-of-range behavior response";
            guest->abandon();
            return false;
        }
    } else if (!(object && b.deck ? validate.operator()<behavior::ObjectFrame, behavior::DeckResult>()
             : object ? validate.operator()<behavior::ObjectFrame, behavior::ObjectResult>()
             : layout ? validate.operator()<behavior::Header, behavior::PartLayout>()
             : garage ? validate.operator()<behavior::VehicleFrame, behavior::GarageResult>()
             : motion ? validate.operator()<behavior::Header, behavior::MotionResult>()
             : style ? validate.operator()<behavior::AbilityFrame, behavior::StyleResult>()
             : menu ? validate.operator()<behavior::VehicleFrame, behavior::MenuResult>()
             : panel ? validate.operator()<behavior::Header, behavior::PanelResult>()
             : ability ? validate.operator()<behavior::AbilityFrame, behavior::AbilityResult>()
              : validate.operator()<behavior::VehicleFrame, behavior::VehicleResult>())) {
        guest->diagnostic = "out-of-range behavior response";
        guest->abandon();
        return false;
    }
    std::memcpy(output, b.output.data(), outputBytes);
    return true;
}
#endif

bool Guest::shutdown()
{
    if (!instance) return false;
    uint32_t word{};
    instance->binding.unloading = true;
    const bool ok = instance->call(instance->shutdown, 0, &word, UpdateBudget, diagnostic);
    instance.reset();
    return ok;
}
} // namespace slyforge
