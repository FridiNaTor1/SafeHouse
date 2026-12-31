#include "host.h"
#include "player_events.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace slyforge {
namespace {
bool finiteVector(Position v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// One process-wide namespace for sessions, principals and world handles.
// IDs are never recycled, including across destruction/recreation of a Host.
uint64_t nextId()
{
    static std::atomic<uint64_t> counter{};
    auto n = counter.load(std::memory_order_relaxed);
    while (n != UINT64_MAX)
        if (counter.compare_exchange_weak(n, n + 1, std::memory_order_relaxed)) return n + 1;
    return 0;
}
} // namespace

Status Host::start()
{
    if (!onThread() || state != Phase::Disabled) return Status::Busy;
    state = Phase::Initializing;
    session = nextId();
    state = session ? Phase::Ready : Phase::Stopped;
    return session ? Status::Ok : Status::Limit;
}

Status Host::loadWorld(int32_t value)
{
    if (!onThread() || state != Phase::Ready) return Status::NotReady;
    if (inFrame) return Status::Busy;
    if (value < 0) return Status::Invalid;
    if (epoch == UINT64_MAX) return Status::Limit;
    ++epoch;
    record = value;
    owners.clear();
    inspectorOwner = 0;
    state = Phase::WorldReady;
    return Status::Ok;
}

Status Host::unloadWorld()
{
    if (!onThread() || inFrame) return Status::Busy;
    if (state != Phase::WorldReady) return Status::NotReady;
    state = Phase::Unloading;
    controlled = 0;
    playerState = {};
    gadgetReader = nullptr;
    gadgetSerial = {};
    baseCamera = {};
    preview = 0;
    owners.clear();
    inspectorOwner = 0;
    hud = {};
    hudOwner = length = 0;
    record = -1;
    state = Phase::Ready;
    return Status::Ok;
}

Status Host::stop()
{
    if (!onThread() || inFrame) return Status::Busy;
    if (state == Phase::WorldReady) unloadWorld();
    state = Phase::Stopping;
    owners.clear();
    inspectorOwner = 0;
    session = 0;
    state = Phase::Stopped;
    return Status::Ok;
}

Status Host::grant(uint32_t requested, uint32_t approved, Context& result)
{
    result = {};
    if (!onThread() || (state != Phase::Ready && state != Phase::WorldReady)) return Status::NotReady;
    constexpr uint32_t supported = Basic | WorldRead | HudWrite | PlayerRead | EntityRead | CameraRead | CameraWrite
#ifdef SLY_RUNTIME_BEHAVIOR
        | AbilityControl | VehicleControl | HudPanel | UiMenu | UiDraw | UiInput | GadgetRead
#endif
        ;
    if (requested & ~supported) return Status::Unsupported;
    if (!requested || (requested & approved) != requested) return Status::Denied;
    if ((requested & GadgetRead) && ((requested & (Basic | HudWrite)) != (Basic | HudWrite)
        || (requested & (AbilityControl | VehicleControl | HudPanel | UiMenu)))) return Status::Denied;
    if (requested & (UiDraw | UiInput)) {
        constexpr uint32_t required = Basic | HudWrite | UiDraw;
        if ((requested & required) != required || (requested & (AbilityControl | VehicleControl | HudPanel | UiMenu)))
            return Status::Denied;
    }
    if (state != Phase::WorldReady && requested != Basic) return Status::NotReady;
    return issue(requested, result);
}

Status Host::grantInspector(Context& result)
{
    result = {};
    if (!onThread() || state != Phase::WorldReady) return Status::NotReady;
    if (inspectorOwner) return Status::Busy;
    const auto status = issue(WorldRead | PlayerRead | EntityRead, result);
    if (status == Status::Ok) inspectorOwner = result.owner;
    return status;
}

Status Host::issue(uint32_t permissions, Context& result, uint64_t replacing)
{
    const auto id = nextId();
    const auto world = permissions & WorldRead ? nextId() : 0;
    if (!id || ((permissions & WorldRead) && !world)) return Status::Limit;
    try {
        auto& slot = owners.try_emplace(id).first->second;
        slot.owner = id;
        slot.world = world;
        slot.permissions = permissions;
        slot.partner = slot.replacing = replacing;
    } catch (const std::bad_alloc&) {
        return Status::Limit;
    }
    result = {session, id, epoch};
    return Status::Ok;
}

Status Host::resolve(Context who, Principal*& result)
{
    if (!onThread()) return Status::Busy;
    if (state != Phase::WorldReady && state != Phase::Ready) return Status::NotReady;
    if (!who.owner || who.session != session || who.epoch != epoch) return Status::Stale;
    const auto it = owners.find(who.owner);
    if (it == owners.end()) return Status::Stale;
    result = &it->second;
    return Status::Ok;
}

bool Host::canInvoke(Context who)
{
    Principal* owner;
    return resolve(who, owner) == Status::Ok && who.owner != inspectorOwner &&
           state == Phase::WorldReady && inFrame;
}

Status Host::authorizeUi(Context who, Permission permission)
{
    if (permission != UiDraw && permission != UiInput) return Status::Denied;
    Principal* owner;
    if (auto s = authorize(who, permission, owner); s != Status::Ok) return s;
    return owner->replacing ? Status::Denied : Status::Ok;
}

bool Host::ownsUi(Context who)
{
    Principal* owner;
    return resolve(who, owner) == Status::Ok && state == Phase::WorldReady &&
        !owner->replacing && (owner->permissions & UiDraw);
}

Status Host::stageReplacement(Context current, Context& candidate)
{
    candidate = {};
    Principal* old;
    if (auto s = resolve(current, old); s != Status::Ok) return s;
    if (!inFrame || state != Phase::WorldReady) return Status::NotReady;
    if (current.owner == inspectorOwner || old->replacing || !old->permissions) return Status::Denied;
    if (old->partner) return Status::Busy;
    const auto status = issue(old->permissions, candidate, current.owner);
    if (status == Status::Ok) old->partner = candidate.owner;
    return status;
}

Status Host::commitReplacement(Context current, Context candidate)
{
    Principal *old, *next;
    if (auto s = resolve(current, old); s != Status::Ok) return s;
    if (auto s = resolve(candidate, next); s != Status::Ok) return s;
    if (!inFrame || state != Phase::WorldReady) return Status::NotReady;
    if (next->replacing != current.owner || old->permissions != next->permissions) return Status::Denied;
    if (next->pendingLength && hudOwner && hudOwner != current.owner) return Status::Conflict;
    const auto* active = cameraOwner();
    if (next->lease.id && (preview || (active && active != old))) return Status::Conflict;
    old->lease = {};
    // No callbacks or fallible work after this point. Only this replacement
    // can publish its staged message. An empty candidate drops the old HUD.
    if (hudOwner == current.owner || next->pendingLength) {
        hudOwner = next->pendingLength ? candidate.owner : 0;
        length = next->pendingLength;
        hud = next->pendingHud;
    }
    // Retired code may finish its metered shutdown with no host authority.
    old->permissions = 0;
    old->world = old->player = 0;
    next->replacing = 0;
    next->pendingLength = 0;
    // Keep the pair until shutdown revokes the retired identity. The new
    // grant retains its own handles and the quota already spent during init.
    return Status::Ok;
}

Status Host::revoke(Context who)
{
    Principal* owner;
    if (auto s = resolve(who, owner); s != Status::Ok) return s;
    if (who.owner == hudOwner) {
        hudOwner = length = 0;
        hud = {};
    }
    if (who.owner == inspectorOwner) inspectorOwner = 0;
    if (auto partner = owners.find(owner->partner); partner != owners.end())
        partner->second.partner = 0;
    owners.erase(who.owner);
    return Status::Ok;
}

Status Host::beginFrame()
{
    if (!onThread() || inFrame) return Status::Busy;
    if (state != Phase::WorldReady && state != Phase::Ready) return Status::NotReady;
    if (frameId == UINT64_MAX) return Status::Limit;
    ++frameId;
    inFrame = true;
    for (auto& [id, owner] : owners) owner.calls = 0;
    return Status::Ok;
}

Status Host::endFrame()
{
    if (!onThread() || !inFrame) return Status::Busy;
    playerState.flags &= ~(PlayerEvents::Available | PlayerEvents::Pulses);
    inFrame = false;
    return Status::Ok;
}

Status Host::authorize(Context who, Permission permission, Principal*& result)
{
    if (auto s = resolve(who, result); s != Status::Ok) return s;
    if (!inFrame) return Status::NotReady;
    if (result->calls >= MaxCalls) return Status::Limit;
    ++result->calls;
    return (result->permissions & permission) ? Status::Ok : Status::Denied;
}

Status Host::version(Context who, uint32_t& result)
{
    Principal* owner;
    if (auto s = authorize(who, Basic, owner); s != Status::Ok) return s;
    result = Version;
    return Status::Ok;
}

Status Host::world(Context who, World& result)
{
    Principal* owner;
    if (auto s = authorize(who, WorldRead, owner); s != Status::Ok) return s;
    result = {owner->world, record};
    return Status::Ok;
}

Status Host::checkWorld(Context who, uint64_t handle)
{
    World current;
    if (auto s = world(who, current); s != Status::Ok) return s;
    return handle == current.handle ? Status::Ok : Status::Stale;
}

Status Host::samplePlayer(uint64_t activation, Position position)
{
    return samplePlayerState(activation, {0, 0, 0, position, {}});
}

Status Host::samplePlayerState(uint64_t activation, EntityState sample)
{
    if (!onThread() || state != Phase::WorldReady) return Status::NotReady;
    const bool valid = finiteVector(sample.position);
    if (!valid) activation = 0;
    if (controlled != activation) {
        for (auto& [id, owner] : owners) owner.player = 0;
        controlled = activation;
    }
    // Missing velocity never invalidates a usable position or reuses the last vector.
    const uint32_t events = (sample.flags & PlayerEvents::Available)
        ? PlayerEvents::Available | (sample.flags & PlayerEvents::Pulses) : 0u;
    sample.flags = EntityState::Controlled | events |
        (sample.flags & (EntityState::DrivenVehicle | EntityState::HasVelocity));
    if (!(sample.flags & EntityState::HasVelocity) || !finiteVector(sample.velocity)) {
        sample.flags &= ~EntityState::HasVelocity;
        sample.velocity = {};
    }
    playerState = activation ? sample : EntityState{};
    return valid ? Status::Ok : Status::Invalid;
}

void Host::bindGadgets(GadgetReader read)
{
    if (onThread() && state == Phase::WorldReady && !inFrame) gadgetReader = read;
}

void Host::acceptedGadget(uint32_t item)
{
    if (onThread() && inFrame && gadgetReader && item < GadgetCount) ++gadgetSerial[item];
}

Status Host::getGadget(Context who, uint32_t item, StockGadget& result)
{
    Principal* owner{};
    if (auto s = authorize(who, GadgetRead, owner); s != Status::Ok) return s;
    if (item >= GadgetCount) return Status::Invalid;
    if (!controlled || !gadgetReader) return Status::NotReady;
    StockGadget sample{};
    if (!gadgetReader(item, sample)) return Status::Invalid;
    sample.acceptedSerial = gadgetSerial[item];
    result = sample;
    return Status::Ok;
}

Status Host::getPlayer(Context who, uint64_t& result)
{
    Principal* owner{};
    if (auto s = authorize(who, PlayerRead, owner); s != Status::Ok) return s;
    if (!controlled) return Status::NotReady;
    if (!owner->player) owner->player = nextId();
    if (!owner->player) return Status::Limit;
    result = owner->player;
    return Status::Ok;
}

Status Host::checkEntity(Context who, uint64_t handle)
{
    Principal* owner{};
    if (auto s = authorize(who, EntityRead, owner); s != Status::Ok) return s;
    return handle && handle == owner->player && controlled ? Status::Ok : Status::Stale;
}

Status Host::checkActivation(Context who, uint64_t handle, uint64_t liveSerial)
{
    if (auto s = checkEntity(who, handle); s != Status::Ok) return s;
    return liveSerial == controlled ? Status::Ok : Status::Stale;
}

Status Host::getPosition(Context who, uint64_t handle, Position& result)
{
    if (auto s = checkEntity(who, handle); s != Status::Ok) return s;
    result = playerState.position;
    return Status::Ok;
}

Status Host::getEntityState(Context who, uint64_t handle, EntityState& result)
{
    if (auto s = checkEntity(who, handle); s != Status::Ok) return s;
    result = playerState;
    return Status::Ok;
}

namespace {
bool validFov(float degrees) { return degrees >= 20.f && degrees <= 110.f; }

bool cameraBasis(CameraView& v)
{
    const auto normalize = [](Position& a) {
        const float sq = a.x*a.x + a.y*a.y + a.z*a.z;
        if (!std::isfinite(sq) || sq < 1e-8f) return false;
        const float scale = 1.f / std::sqrt(sq);
        a = {a.x*scale, a.y*scale, a.z*scale};
        return true;
    };
    auto& d = v.forward;
    auto& u = v.up;
    if (!normalize(d) || !normalize(u)) return false;
    const float dot = d.x*u.x + d.y*u.y + d.z*u.z;
    u = {u.x-d.x*dot, u.y-d.y*dot, u.z-d.z*dot};
    return std::abs(dot) < .9999f && normalize(u);
}
}

const Host::Principal* Host::cameraOwner() const
{
    for (const auto& [id, owner] : owners)
        if (!owner.replacing && owner.lease.id) return &owner;
    return nullptr;
}

void Host::sampleCamera(CameraView v)
{
    if (!onThread() || state != Phase::WorldReady) return;
    const auto p = v.position;
    baseCamera = std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
        v.fovY > 0 && v.fovY < 180 && cameraBasis(v) ? v : CameraView{};
}

bool Host::applyCamera(CameraView& v) const
{
    if (!onThread() || state != Phase::WorldReady || !baseCamera.fovY) return false;
    if (preview) { v.fovY = preview; return true; }
    const auto* owner = cameraOwner();
    if (!owner || !owner->lease.view.fovY) return false;
    if (owner->lease.fixed) v = owner->lease.view;
    else v.fovY = owner->lease.view.fovY;
    return true;
}

bool Host::previewFov(float degrees)
{
    if (!onThread()) return false;
    if (degrees == 0) { preview = 0; return true; }
    if (!validFov(degrees) || !baseCamera.fovY || cameraOwner()) return false;
    preview = degrees;
    return true;
}

Status Host::getCamera(Context who, CameraView& result)
{
    Principal* owner;
    if (auto s = authorize(who, CameraRead, owner); s != Status::Ok) return s;
    if (!baseCamera.fovY) return Status::NotReady;
    result = baseCamera;
    applyCamera(result);
    return Status::Ok;
}

Status Host::acquireCamera(Context who, uint64_t& lease)
{
    Principal* owner;
    if (auto s = authorize(who, CameraWrite, owner); s != Status::Ok) return s;
    if (!baseCamera.fovY) return Status::NotReady;
    const auto* active = cameraOwner();
    if (owner->lease.timeline || preview || (active && active != owner && active->owner != owner->replacing)) return Status::Conflict;
    if (!owner->lease.id) owner->lease.id = nextId();
    if (!owner->lease.id) return Status::Limit;
    lease = owner->lease.id;
    return Status::Ok;
}

Status Host::acquireTimelineCamera(Context who, uint64_t& lease)
{
    Principal* owner;
    if (auto s = authorize(who, CameraWrite, owner); s != Status::Ok) return s;
    if (preview || cameraOwner() || owner->lease.id) return Status::Conflict;
    if (!baseCamera.fovY) return Status::NotReady;
    const auto id = nextId();
    if (!id) return Status::Limit;
    owner->lease = {id, baseCamera, true, true};
    lease = id;
    return Status::Ok;
}

void Host::releaseTimelineCamera(Context who, uint64_t lease)
{
    Principal* owner;
    if (resolve(who, owner) == Status::Ok && owner->lease.timeline && owner->lease.id == lease)
        owner->lease = {};
}

Status Host::acquireCameraMode(Context who, bool freeView, uint64_t& lease)
{
    if (auto s = acquireCamera(who, lease); s != Status::Ok) return s;
    Principal* owner;
    if (auto s = resolve(who, owner); s != Status::Ok) return s;
    // Choosing follow again releases any held pose and FOV. A free camera
    // starts from the actual game view, without moving the player.
    owner->lease = {lease, freeView ? baseCamera : CameraView{}, freeView};
    return Status::Ok;
}

Status Host::checkLease(Context who, uint64_t lease, Principal*& owner)
{
    if (auto s = authorize(who, CameraWrite, owner); s != Status::Ok) return s;
    return lease && owner->lease.id == lease ? Status::Ok : Status::Stale;
}

Status Host::setCamera(Context who, uint64_t lease, CameraView v)
{
    Principal* owner;
    if (auto s = checkLease(who, lease, owner); s != Status::Ok) return s;
    const auto p = v.position;
    if (!(std::abs(p.x) <= 1e6f && std::abs(p.y) <= 1e6f && std::abs(p.z) <= 1e6f)
            || !validFov(v.fovY) || !cameraBasis(v)) return Status::Invalid;
    owner->lease = {lease, v, true, owner->lease.timeline};
    return Status::Ok;
}

Status Host::setCameraFov(Context who, uint64_t lease, float degrees)
{
    Principal* owner;
    if (auto s = checkLease(who, lease, owner); s != Status::Ok) return s;
    if (!validFov(degrees)) return Status::Invalid;
    owner->lease.view.fovY = degrees;
    return Status::Ok;
}

Status Host::releaseCamera(Context who, uint64_t lease)
{
    Principal* owner;
    if (auto s = checkLease(who, lease, owner); s != Status::Ok) return s;
    owner->lease = {};
    return Status::Ok;
}

Status Host::setMessage(Context who, std::string_view text)
{
    Principal* owner;
    if (auto s = authorize(who, HudWrite, owner); s != Status::Ok) return s;
    if (text.size() > MaxMessage) return Status::Limit;
    if (std::any_of(text.begin(), text.end(), [](unsigned char ch) { return ch < 32 || ch > 126; }))
        return Status::Invalid;
    if (owner->replacing) {
        if (hudOwner && hudOwner != owner->replacing) return Status::Conflict;
        owner->pendingLength = text.size();
        std::copy(text.begin(), text.end(), owner->pendingHud.begin());
        return Status::Ok;
    }
    if (hudOwner && hudOwner != who.owner) return Status::Conflict;
    hudOwner = text.empty() ? 0 : who.owner;
    length = text.size();
    std::copy(text.begin(), text.end(), hud.begin());
    return Status::Ok;
}

std::string_view Host::message() const
{
    return onThread() && state == Phase::WorldReady ? std::string_view(hud.data(), length) : std::string_view{};
}
} // namespace slyforge
