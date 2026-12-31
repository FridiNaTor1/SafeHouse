#include "host.h"
#include "player_events.h"
#include "held_ability.h"
#include "work_budget.h"
#include <cstdio>
#include <limits>
#include <string>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "%d failed: %s\n", __LINE__, #test); return 1; } } while (0)
using namespace slyforge;

struct TestClock {
    static inline std::chrono::nanoseconds ns{};
    static auto now() { return ns; }
};

int main()
{
    // Deterministic clock exercises actual scheduling without timing-sensitive sleeps.
    WorkBudget meter;
    using Result = WorkBudget::Result;
    int entered{};
    auto run = [&](size_t slot, unsigned ns, bool ok = true) {
        return meter.run<TestClock>(slot, [&] {
            ++entered;
            TestClock::ns += std::chrono::nanoseconds(ns);
            return ok;
        });
    };
    meter.finish(1, false);
    CHECK(meter.totals().ticks == 0);
    CHECK(run(0, 1100000) == Result::Ok && run(0, 900000) == Result::Ok);
    CHECK(run(1, 200) == Result::Skipped && run(2, 200) == Result::Skipped && entered == 2);
    meter.finish(2, true);
    CHECK(meter.totals().ticks == 1 && meter.totals().overruns == 1 && meter.totals().peakNs == 2000000);
    CHECK(meter.cost(0).peakNs == 2000000 && meter.cost(1).skipped == 1);
    // Three owners that each consume the budget must all get a turn.
    for (unsigned tick = 1; tick <= 24; ++tick) {
        for (unsigned slot = 0; slot < 3; ++slot)
            CHECK(run(slot, 2000001) == (tick%3 == slot ? Result::Ok : Result::Skipped));
        meter.finish(tick + 2, true);
    }
    CHECK(entered == 26 && meter.cost(2).callbacks == 8);
    // The reserved participant might disappear. It cannot block another tick.
    CHECK(run(0, 200) == Result::Skipped);
    meter.finish(27, true);
    CHECK(run(0, 200, false) == Result::Failed);
    for (unsigned n = 1; n < WorkBudget::MaxDispatches; ++n) CHECK(run(0, 1) == Result::Ok);
    CHECK(run(0, 1) == Result::Skipped && run(1, 1) == Result::Ok);
    meter.traffic(0, 18, 8);
    meter.finish(28, true);
    CHECK(meter.cost(0).serviceCalls == 8 && meter.cost(0).hostCalls == 18);
    CHECK(meter.totals().elapsedNs == 2000000 + 24*2000001 + 216);
    CHECK(meter.totals().overruns == 25 && meter.totals().ticks == 27);
    CHECK(meter.totals().peakNs == 2000001 && meter.totals().frame == 28);
    std::puts("aggregate dispatch limit, shedding, rotation and recovery passed");
    // Let a reservoir callback use the budget before the held eligibility
    // check. A missed check must neither fire the gadget nor lose its press.
    HeldAbility ability;
    auto eligible = [&] {
        const auto result = run(0, 100);
        if (result == Result::Skipped) DispatchStatus::skipped();
        return result == Result::Ok;
    };
    CHECK(run(0, WorkBudget::TargetNs) == Result::Ok);
    CHECK(ability.keep(true, eligible) && ability.deferred());
    meter.finish(29, true);
    CHECK(ability.keep(true, eligible) && !ability.deferred());
    meter.finish(30, true);
    CHECK(run(0, WorkBudget::TargetNs) == Result::Ok);
    CHECK(ability.keep(true, eligible) && ability.deferred());
    meter.finish(31, true);
    CHECK(run(0, WorkBudget::TargetNs) == Result::Ok);
    CHECK(!ability.keep(true, eligible) && !ability.deferred());
    meter.finish(32, true);
    CHECK(!ability.keep(true, [] { return false; })); // Guest veto or failure.
    CHECK(run(0, WorkBudget::TargetNs) == Result::Ok);
    CHECK(ability.keep(true, eligible));
    const auto missed = meter.cost(0).skipped;
    CHECK(!ability.keep(false, eligible) && !ability.deferred());
    CHECK(meter.cost(0).skipped == missed); // Release never waits for a callback.
    std::puts("held ability scheduling, retry, release and veto passed");
    // A mod with the old sentinel index must get a real priority turn.
    WorkBudget many;
    for (unsigned frame = 0; frame < 65; ++frame) {
        for (size_t i = 0; i < 65; ++i) {
            const auto outcome = many.run<TestClock>(i, [] {
                TestClock::ns += std::chrono::nanoseconds(WorkBudget::TargetNs);
                return true;
            });
            CHECK(outcome == (frame == i ? Result::Ok : Result::Skipped));
        }
        many.finish(frame, true);
    }
    for (size_t i = 0; i < 65; ++i)
        CHECK(many.cost(i).callbacks == 1 && many.cost(i).skipped == 64);
    Host host;
    Context first{}, second{}, denied{};
    constexpr auto all = Basic | HudWrite | WorldRead;
    CHECK(host.grant(all, all, first) == Status::NotReady);
    CHECK(host.start() == Status::Ok && host.start() == Status::Busy);
    CHECK(host.grant(all, all, first) == Status::NotReady);
    CHECK(host.grant(Basic, all, first) == Status::Ok);
    CHECK(host.loadWorld(-1) == Status::Invalid);
    CHECK(host.loadWorld(4) == Status::Ok);
    uint32_t version = 0;
    CHECK(host.version(first, version) == Status::Stale);
    CHECK(host.grant(all, Basic, denied) == Status::Denied && denied.owner == 0);
    CHECK(host.grant(8, 8, denied) == Status::Unsupported);
    CHECK(host.grant(all, all, first) == Status::Ok);
    CHECK(host.grant(WorldRead | HudWrite, all, second) == Status::Ok);
    CHECK(host.version(first, version) == Status::NotReady);
    CHECK(host.beginFrame() == Status::Ok && host.beginFrame() == Status::Busy);
    CHECK(host.unloadWorld() == Status::Busy && host.stop() == Status::Busy);
    CHECK(host.version(second, version) == Status::Denied && version == 0);
    CHECK(host.version(first, version) == Status::Ok && version == 1);
    World w;
    CHECK(host.world(first, w) == Status::Ok && w.record == 4 && w.handle != 0);
    CHECK(host.checkWorld(first, w.handle) == Status::Ok);
    CHECK(host.checkWorld(first, first.owner) == Status::Stale);
    CHECK(host.checkWorld(second, w.handle) == Status::Stale);
    CHECK(host.setMessage(first, "one & two") == Status::Ok);
    CHECK(host.setMessage(second, "") == Status::Conflict);
    CHECK(host.setMessage(first, std::string(49, 'a')) == Status::Limit);
    CHECK(host.setMessage(first, std::string_view("\0", 1)) == Status::Invalid);
    CHECK(host.setMessage(first, "\x80") == Status::Invalid && host.message() == "one & two");
    CHECK(host.setMessage(first, std::string(48, 'b')) == Status::Ok && host.message().size() == 48);
    CHECK(host.setMessage(first, "") == Status::Ok && host.message().empty());
    CHECK(host.setMessage(second, "hello") == Status::Ok);
    CHECK(host.revoke(first) == Status::Ok && host.message() == "hello");
    CHECK(host.version(first, version) == Status::Stale);
    CHECK(host.revoke(second) == Status::Ok && host.message().empty());
    Context active{}, draft{}, other{};
    CHECK(host.grant(all, all, active) == Status::Ok && host.grant(all, all, other) == Status::Ok);
    CHECK(host.world(active, w) == Status::Ok);
    CHECK(host.setMessage(active, "live") == Status::Ok);
    CHECK(host.stageReplacement(active, draft) == Status::Ok);
    CHECK(host.stageReplacement(active, denied) == Status::Busy);
    CHECK(host.stageReplacement(draft, denied) == Status::Denied);
    CHECK(host.checkWorld(draft, w.handle) == Status::Stale);
    CHECK(host.setMessage(draft, "trial") == Status::Ok && host.message() == "live");
    CHECK(host.commitReplacement(other, draft) == Status::Denied);
    CHECK(host.revoke(draft) == Status::Ok && host.message() == "live");
    CHECK(host.stageReplacement(active, draft) == Status::Ok);
    CHECK(host.setMessage(draft, "new") == Status::Ok && host.message() == "live");
    CHECK(host.commitReplacement(active, draft) == Status::Ok && host.message() == "new");
    CHECK(host.commitReplacement(active, draft) == Status::Denied);
    CHECK(host.setMessage(active, "retired") == Status::Denied);
    CHECK(host.world(active, w) == Status::Denied);
    CHECK(host.revoke(active) == Status::Ok && host.message() == "new");
    CHECK(host.revoke(draft) == Status::Ok && host.message().empty());
    CHECK(host.stageReplacement(other, draft) == Status::Ok);
    CHECK(host.revoke(other) == Status::Ok && host.commitReplacement(other, draft) == Status::Stale);
    CHECK(host.revoke(draft) == Status::Ok);
    CHECK(host.endFrame() == Status::Ok);
    CHECK(host.grant(all, all, second) == Status::Ok);
    CHECK(host.beginFrame() == Status::Ok);
    Status foreign{};
    std::thread worker([&] { foreign = host.version(second, version); });
    worker.join();
    CHECK(foreign == Status::Busy);
    for (size_t i = 0; i < Host::MaxCalls; ++i) CHECK(host.version(second, version) == Status::Ok);
    CHECK(host.version(second, version) == Status::Limit);
    CHECK(host.endFrame() == Status::Ok && host.beginFrame() == Status::Ok);
    CHECK(host.setMessage(second, "gone on unload") == Status::Ok);
    CHECK(host.endFrame() == Status::Ok && host.unloadWorld() == Status::Ok && host.message().empty());
    CHECK(host.loadWorld(4) == Status::Ok);
    CHECK(host.version(second, version) == Status::Stale);
    Context next;
    for (size_t i = 0; i < 257; ++i) CHECK(host.grant(all, all, next) == Status::Ok);
    CHECK(host.grant(Basic, Basic, denied) == Status::Ok && host.revoke(denied) == Status::Ok);
    CHECK(host.beginFrame() == Status::Ok && host.checkWorld(next, w.handle) == Status::Stale);
    CHECK(host.endFrame() == Status::Ok && host.stop() == Status::Ok);
    CHECK(host.phase() == Phase::Stopped);
#ifdef SLY_RUNTIME_BEHAVIOR
    {
        Host h;
        Context denied{}, watcher{}, stranger{};
        constexpr uint32_t rights = Basic | HudWrite | GadgetRead;
        CHECK(h.start() == Status::Ok && h.loadWorld(7) == Status::Ok);
        CHECK(h.grant(rights, Basic | HudWrite | PlayerRead, denied) == Status::Denied);
        CHECK(h.grant(rights | AbilityControl, ~0u, denied) == Status::Denied);
        CHECK(h.grant(rights, rights, watcher) == Status::Ok);
        CHECK(h.grant(Basic | HudWrite | PlayerRead, ~0u, stranger) == Status::Ok);
        auto read = [](uint32_t item, StockGadget& result) {
            if (item != 33 && item != 27) return false;
            result = {1, item == 33 ? 2u : 0u, item == 33 ? 2u : 0u, 0};
            return true;
        };
        h.bindGadgets(read);
        h.acceptedGadget(33); // outside the simulation window
        StockGadget state{55, 55, 55, 55};
        CHECK(h.beginFrame() == Status::Ok);
        CHECK(h.getGadget(watcher, 33, state) == Status::NotReady && state.owned == 55);
        CHECK(h.samplePlayer(1, {}) == Status::Ok);
        CHECK(h.getGadget(stranger, 33, state) == Status::Denied && state.owned == 55);
        CHECK(h.getGadget(watcher, 5, state) == Status::Invalid && state.owned == 55);
        CHECK(h.getGadget(watcher, ~0u, state) == Status::Invalid && state.owned == 55);
        CHECK(h.getGadget(watcher, 33, state) == Status::Ok && state.owned && !state.acceptedSerial);
        h.acceptedGadget(33);
        h.acceptedGadget(33);
        CHECK(h.getGadget(watcher, 33, state) == Status::Ok && state.assignedMask == 2 &&
              state.heldMask == 2 && state.acceptedSerial == 2);
        CHECK(h.getGadget(watcher, 27, state) == Status::Ok && state.owned &&
              !state.assignedMask && !state.heldMask && !state.acceptedSerial);
        CHECK(h.endFrame() == Status::Ok && h.unloadWorld() == Status::Ok && h.loadWorld(7) == Status::Ok);
        CHECK(h.samplePlayer(1, {}) == Status::Ok && h.grant(rights, rights, stranger) == Status::Ok);
        CHECK(h.beginFrame() == Status::Ok);
        CHECK(h.getGadget(watcher, 33, state) != Status::Ok);
        CHECK(h.getGadget(stranger, 33, state) == Status::NotReady && h.endFrame() == Status::Ok);
        h.bindGadgets(read);
        CHECK(h.beginFrame() == Status::Ok);
        for (unsigned i = 0; i < Host::MaxCalls; ++i)
            CHECK(h.getGadget(stranger, 33, state) == Status::Ok && !state.acceptedSerial);
        CHECK(h.getGadget(stranger, 33, state) == Status::Limit);
        CHECK(h.endFrame() == Status::Ok && h.stop() == Status::Ok);
    }
#endif
    // Cross both of the previous fixed limits and exercise rehashing while
    // every live owner has an independent replacement, handles and quotas.
    {
        Host full;
        Context inspector{}, extra{};
        std::array<Context, 257> mods{}, candidates{};
        constexpr auto rights = Basic | HudWrite | WorldRead | PlayerRead | EntityRead;
        CHECK(full.start() == Status::Ok && full.grantInspector(inspector) == Status::NotReady);
        CHECK(full.loadWorld(7) == Status::Ok);
        for (auto& owner : mods) CHECK(full.grant(rights, rights, owner) == Status::Ok);
        CHECK(full.grant(Basic, Basic, extra) == Status::Ok && full.revoke(extra) == Status::Ok);
        CHECK(full.grantInspector(inspector) == Status::Ok && inspector.owner);
        CHECK(full.grantInspector(extra) == Status::Busy && !extra.owner);
        CHECK(full.samplePlayer(33, {4,5,6}) == Status::Ok && full.beginFrame() == Status::Ok);
        CHECK(!full.canInvoke(inspector) && full.canInvoke(mods.back()));
        CHECK(full.stageReplacement(inspector, extra) == Status::Denied && !extra.owner);
        CHECK(full.setMessage(inspector, "no") == Status::Denied && full.message().empty());
        uint64_t observer{}, player{}, lease{};
        World visible{};
        Position pos{};
        CHECK(full.acquireCamera(inspector, lease) == Status::Denied && !lease);
        CHECK(full.world(inspector, visible) == Status::Ok && visible.record == 7);
        CHECK(full.getPlayer(inspector, observer) == Status::Ok && observer);
        CHECK(full.getPosition(inspector, observer, pos) == Status::Ok && pos.z == 6);
        CHECK(full.getPlayer(mods.back(), player) == Status::Ok && player != observer);
        CHECK(full.getPosition(inspector, player, pos) == Status::Stale);
        CHECK(full.getPosition(mods.back(), observer, pos) == Status::Stale);
        CHECK(full.checkWorld(mods.back(), visible.handle) == Status::Stale);
        CHECK(full.endFrame() == Status::Ok && full.beginFrame() == Status::Ok);
        for (unsigned i = 0; i < Host::MaxCalls; ++i)
            CHECK(full.world(inspector, visible) == Status::Ok);
        CHECK(full.world(inspector, visible) == Status::Limit);
        CHECK(full.setMessage(mods.back(), "original") == Status::Ok);

        for (size_t i = 0; i < mods.size(); ++i)
            CHECK(full.stageReplacement(mods[i], candidates[i]) == Status::Ok);
        CHECK(full.grant(Basic, Basic, extra) == Status::Ok && full.revoke(extra) == Status::Ok);
        CHECK(full.stageReplacement(mods.back(), extra) == Status::Busy);
        CHECK(full.stageReplacement(candidates.back(), extra) == Status::Denied);
        CHECK(full.commitReplacement(inspector, candidates.back()) == Status::Denied);
        CHECK(full.setMessage(candidates.back(), "trial") == Status::Ok && full.message() == "original");
        CHECK(full.revoke(candidates.back()) == Status::Ok && full.message() == "original");
        CHECK(full.stageReplacement(mods.back(), candidates.back()) == Status::Ok);
        CHECK(full.setMessage(candidates.back(), "new") == Status::Ok);
        CHECK(full.commitReplacement(mods.back(), candidates.back()) == Status::Ok && full.message() == "new");
        CHECK(full.stageReplacement(mods.back(), extra) == Status::Denied);
        CHECK(full.setMessage(mods.back(), "retired") == Status::Denied);
        CHECK(full.grant(Basic, Basic, extra) == Status::Ok && full.revoke(extra) == Status::Ok);
        CHECK(full.stageReplacement(candidates.back(), extra) == Status::Busy);
        CHECK(full.revoke(mods.back()) == Status::Ok && full.message() == "new");
        CHECK(full.grant(Basic, Basic, extra) == Status::Ok && full.revoke(extra) == Status::Ok);
        // Publishing a candidate does not refill its quota.
        for (unsigned i = 1; i < Host::MaxCalls; ++i)
            CHECK(full.version(candidates.back(), version) == Status::Ok);
        CHECK(full.version(candidates.back(), version) == Status::Limit);
        CHECK(full.version(mods[0], version) == Status::Ok);
        CHECK(full.endFrame() == Status::Ok && full.beginFrame() == Status::Ok);
        CHECK(full.world(inspector, visible) == Status::Ok);
        CHECK(full.stageReplacement(candidates.back(), extra) == Status::Ok);
        CHECK(full.commitReplacement(candidates.back(), extra) == Status::Ok);
        CHECK(full.revoke(candidates.back()) == Status::Ok && full.message().empty());
        CHECK(full.endFrame() == Status::Ok && full.unloadWorld() == Status::Ok);
        CHECK(full.loadWorld(7) == Status::Ok && full.beginFrame() == Status::Ok);
        CHECK(full.world(inspector, visible) == Status::Stale);
        CHECK(full.version(extra, version) == Status::Stale);
        CHECK(full.version(candidates[0], version) == Status::Stale);
        CHECK(full.grantInspector(inspector) == Status::Ok);
        for (auto& owner : mods) CHECK(full.grant(rights, rights, owner) == Status::Ok);
        CHECK(full.grant(Basic, Basic, extra) == Status::Ok && full.revoke(extra) == Status::Ok);
        CHECK(full.stageReplacement(mods[0], extra) == Status::Ok);
        CHECK(full.revoke(inspector) == Status::Ok && full.grantInspector(inspector) == Status::Ok);
        CHECK(full.checkWorld(inspector, visible.handle) == Status::Stale);
        CHECK(full.endFrame() == Status::Ok && full.stop() == Status::Ok);
        std::puts("257 grants, dedicated inspector, staging, rollback and independent budgets passed");
    }
    Host another;
    CHECK(another.start() == Status::Ok && another.loadWorld(4) == Status::Ok);
    CHECK(another.version(first, version) == Status::Stale);
    constexpr auto reads = PlayerRead | EntityRead;
    CHECK(another.grant(reads, reads, first) == Status::Ok);
    CHECK(another.grant(reads, reads, second) == Status::Ok);
    CHECK(another.grant(EntityRead, reads, denied) == Status::Ok);
    Context playerOnly{};
    CHECK(another.grant(PlayerRead, reads, playerOnly) == Status::Ok);
    CHECK(another.beginFrame() == Status::Ok);
    uint64_t a = 0, b = 0, sentinel = 100;
    Position p{1,2,3};
    CHECK(another.getPlayer(first, sentinel) == Status::NotReady && sentinel == 100);
    CHECK(another.samplePlayer(20, {4,5,6}) == Status::Ok);
    CHECK(another.getPlayer(denied, sentinel) == Status::Denied && sentinel == 100);
    CHECK(another.getPlayer(first, a) == Status::Ok && a);
    CHECK(another.getPlayer(second, b) == Status::Ok && b && a != b);
    CHECK(another.getPosition(second, a, p) == Status::Stale && p.z == 3);
    EntityState entity{};
    entity.oid = 99;
    uint64_t restricted{};
    CHECK(another.getPlayer(playerOnly, restricted) == Status::Ok);
    CHECK(another.getEntityState(playerOnly, restricted, entity) == Status::Denied && entity.oid == 99);
    CHECK(another.getEntityState(second, a, entity) == Status::Stale && entity.oid == 99);
    CHECK(another.getEntityState(first, 0, entity) == Status::Stale && entity.oid == 99);
    CHECK(another.getEntityState(first, a, entity) == Status::Ok);
    CHECK(entity.flags == 1 && !entity.oid && !entity.cid && entity.position.z == 6);
    {
        using E = PlayerEvents;
        static_assert(sizeof(EntityState) == 36 && E::Available == 8u && E::Pulses == 0xff0u);
        E window{true};
        window.observe(0, E::Death);
        CHECK(window.flags(20) == E::Available && !window.flags(0));
        window.observe(20, E::Jump | E::Land);
        window.observe(20, E::WaterEnter | E::Hit | 0x80000000u);
        window.observe(20, E::Hit);
        const auto snapshot = window.finish(true);
        const auto pulses = E::Jump | E::Land | E::WaterEnter | E::Hit;
        CHECK(snapshot.flags(20) == (E::Available | pulses) && snapshot.flags(21) == E::Available);
        CHECK(!window.flags(20));
        window.observe(20, E::Burn);
        CHECK(!window.finish(true).flags(20));
        window = {true};
        window.observe(20, E::Burn);
        CHECK(!window.finish(false).flags(20) && !window.flags(20));
        window = {true};
        window.observe(21, E::Hit);
        window.observe(20, E::Death | E::Drown);
        CHECK(window.flags(21) == E::Available && window.flags(20) == (E::Available | E::Death | E::Drown));
        CHECK(another.samplePlayerState(20, {24,52,pulses,{4,5,6},{}}) == Status::Ok);
        CHECK(another.getEntityState(first, a, entity) == Status::Ok && entity.flags == 1);
        CHECK(another.samplePlayerState(20, {24,52,snapshot.flags(20) | 0x80000000u,{4,5,6},{}}) == Status::Ok);
        const auto observed = 1u | E::Available | pulses;
        CHECK(another.getEntityState(first, a, entity) == Status::Ok && entity.flags == observed);
        CHECK(another.getEntityState(second, b, entity) == Status::Ok && entity.flags == observed);
        entity.flags = 0;
        CHECK(another.getEntityState(playerOnly, restricted, entity) == Status::Denied && !entity.flags);
        CHECK(another.getEntityState(second, a, entity) == Status::Stale && !entity.flags);
        CHECK(another.endFrame() == Status::Ok && another.beginFrame() == Status::Ok);
        CHECK(another.getEntityState(first, a, entity) == Status::Ok && entity.flags == 1);
        std::puts("player event coalescing, controls, pause, independent reads, grants and expiry passed");
    }
    CHECK(another.samplePlayerState(20, {24,52,EntityState::HasVelocity,{6,7,8},{-1.25f,0,9}}) == Status::Ok);
    CHECK(another.getEntityState(first, a, entity) == Status::Ok);
    CHECK(entity.flags == 5 && entity.oid == 24 && entity.cid == 52);
    CHECK(another.checkActivation(first, a, 20) == Status::Ok);
    CHECK(another.checkActivation(first, a, 21) == Status::Stale);
    CHECK(another.checkActivation(first, 0, 20) == Status::Stale);
    CHECK(entity.velocity.x == -1.25f && entity.velocity.y == 0 && entity.velocity.z == 9);
    CHECK(another.getPosition(first, a, p) == Status::Ok && p.x == 6 && p.y == 7 && p.z == 8);
    CHECK(entity.position.x == p.x && entity.position.y == p.y && entity.position.z == p.z);
    CHECK(another.stageReplacement(first, next) == Status::Ok);
    CHECK(another.getPosition(next, a, p) == Status::Stale);
    CHECK(another.getEntityState(next, a, entity) == Status::Stale);
    CHECK(another.getPlayer(next, sentinel) == Status::Ok && sentinel != a);
    CHECK(another.commitReplacement(first, next) == Status::Ok);
    CHECK(another.getPosition(first, a, p) == Status::Denied);
    CHECK(another.getEntityState(first, a, entity) == Status::Denied);
    EntityState vehicle{38546,85,EntityState::DrivenVehicle | EntityState::HasVelocity,{8,9,10},{1,2,3}};
    CHECK(another.samplePlayerState(21, vehicle) == Status::Ok);
    CHECK(another.getPosition(next, sentinel, p) == Status::Stale && p.z == 8);
    CHECK(another.getEntityState(next, sentinel, entity) == Status::Stale && entity.oid == 24);
    CHECK(another.getPlayer(next, a) == Status::Ok && a != sentinel);
    Status foreignSample{};
    std::thread otherThread([&] {
        foreign = another.getEntityState(next, a, entity);
        foreignSample = another.samplePlayerState(999, {});
    });
    otherThread.join();
    CHECK(foreign == Status::Busy && foreignSample == Status::NotReady && entity.oid == 24);
    CHECK(another.getEntityState(next, a, entity) == Status::Ok);
    CHECK(entity.flags == 7 && entity.oid == 38546 && entity.cid == 85 && entity.velocity.y == 2);
    vehicle.velocity.z = std::numeric_limits<float>::quiet_NaN();
    CHECK(another.samplePlayerState(21, vehicle) == Status::Ok);
    CHECK(another.getEntityState(next, a, entity) == Status::Ok && entity.flags == 3 && entity.position.z == 10);
    CHECK(!entity.velocity.x && !entity.velocity.y && !entity.velocity.z);
    CHECK(another.samplePlayer(21, {8,9,10}) == Status::Ok);
    CHECK(another.getEntityState(next, a, entity) == Status::Ok && entity.flags == 1 && !entity.oid && !entity.cid);
    CHECK(another.endFrame() == Status::Ok && another.getEntityState(next, a, entity) == Status::NotReady);
    CHECK(another.beginFrame() == Status::Ok);
    for (uint32_t i = 0; i < Host::MaxCalls; ++i)
        CHECK(another.getEntityState(next, a, entity) == Status::Ok);
    CHECK(another.getPosition(next, a, p) == Status::Limit);
    CHECK(another.endFrame() == Status::Ok && another.beginFrame() == Status::Ok);
    CHECK(another.samplePlayer(21, {0,std::numeric_limits<float>::infinity(),0}) == Status::Invalid);
    CHECK(another.getPosition(next, a, p) == Status::Stale);
    CHECK(another.getEntityState(next, a, entity) == Status::Stale && entity.position.z == 10);
    CHECK(another.getPlayer(next, a) == Status::NotReady);
    CHECK(another.samplePlayer(22, {}) == Status::Ok);
    CHECK(another.getPlayer(next, a) == Status::Ok);
    CHECK(another.endFrame() == Status::Ok && another.unloadWorld() == Status::Ok);
    CHECK(another.samplePlayerState(22, vehicle) == Status::NotReady);
    CHECK(another.getEntityState(next, a, entity) == Status::Stale);
    CHECK(another.loadWorld(4) == Status::Ok && another.grant(reads, reads, next) == Status::Ok);
    CHECK(another.beginFrame() == Status::Ok && another.getPlayer(next, a) == Status::NotReady);
    CHECK(another.getEntityState(next, a, entity) == Status::Stale);
    CHECK(another.endFrame() == Status::Ok);
    std::puts("player state, velocity validation, activation, isolation and shared read budget passed");
    Host cameras;
    constexpr uint32_t rw = CameraRead | CameraWrite;
    Context one, two, watch, replacement;
    CameraView view{{0,0,20},{1,0,0},{0,0,1},50};
    CHECK(cameras.start() == Status::Ok && cameras.loadWorld(4) == Status::Ok);
    CHECK(cameras.grant(rw, CameraRead, one) == Status::Denied);
    CHECK(cameras.grant(rw, rw, one) == Status::Ok);
    CHECK(cameras.grant(CameraWrite, rw, two) == Status::Ok);
    CHECK(cameras.grant(CameraRead, rw, watch) == Status::Ok);
    CHECK(cameras.getCamera(one, view) == Status::NotReady && cameras.beginFrame() == Status::Ok);
    uint64_t lease = 7, spare = 9;
    CHECK(cameras.acquireCamera(one, lease) == Status::NotReady && lease == 7);
    cameras.sampleCamera(view);
    CHECK(cameras.acquireCamera(watch, lease) == Status::Denied);
    CHECK(cameras.acquireCameraMode(watch,true,lease) == Status::Denied && lease == 7);
    CHECK(cameras.acquireCameraMode(one,true,lease) == Status::Ok);
    CameraView moved{{12,0,20},{1,0,0},{0,0,1},75};
    cameras.sampleCamera(moved);
    CameraView held=moved;
    CHECK(cameras.applyCamera(held) && held.position.x == 0 && held.fovY == 50);
    CHECK(cameras.acquireCameraMode(two,false,spare) == Status::Conflict);
    CHECK(cameras.acquireCameraMode(one,false,spare) == Status::Ok && spare == lease);
    CHECK(!cameras.applyCamera(held));
    CHECK(cameras.releaseCamera(one,lease) == Status::Ok);
    cameras.sampleCamera(view);
    CHECK(cameras.getCamera(two, view) == Status::Denied);
    CHECK(!cameras.previewFov(111) && cameras.previewFov(65));
    CHECK(cameras.acquireCamera(one, lease) == Status::Conflict);
    CHECK(cameras.getCamera(watch, view) == Status::Ok && view.fovY == 65);
    CHECK(cameras.previewFov(0) && cameras.acquireCamera(one, lease) == Status::Ok);
    CHECK(cameras.acquireCamera(one, spare) == Status::Ok && spare == lease);
    CHECK(!cameras.previewFov(65) && cameras.acquireCamera(two, spare) == Status::Conflict);
    CHECK(cameras.setCameraFov(two, lease, 35) == Status::Stale);
    CHECK(cameras.setCameraFov(one, lease, 20) == Status::Ok);
    CHECK(cameras.setCameraFov(one, lease, std::numeric_limits<float>::quiet_NaN()) == Status::Invalid);
    view.up = view.forward;
    CHECK(cameras.setCamera(one, lease, view) == Status::Invalid);
    CHECK(cameras.getCamera(watch, view) == Status::Ok && view.fovY == 20);
    view.up = {1,0,1};
    view.position.x = 130;
    CHECK(cameras.setCamera(one, lease, view) == Status::Ok);
    CHECK(cameras.getCamera(watch, view) == Status::Ok && view.up.x == 0 && view.position.x == 130);
    CHECK(cameras.stageReplacement(one, replacement) == Status::Ok);
    CHECK(cameras.acquireCamera(replacement, spare) == Status::Ok && spare != lease);
    CHECK(cameras.setCameraFov(replacement, spare, 110) == Status::Ok);
    CHECK(cameras.getCamera(watch, view) == Status::Ok && view.fovY == 20);
    CHECK(cameras.revoke(replacement) == Status::Ok);
    CHECK(cameras.getCamera(watch, view) == Status::Ok && view.fovY == 20);
    CHECK(cameras.stageReplacement(one, replacement) == Status::Ok);
    CHECK(cameras.acquireCamera(replacement, spare) == Status::Ok && spare != lease);
    CHECK(cameras.setCameraFov(replacement, spare, 110) == Status::Ok);
    CHECK(cameras.commitReplacement(one, replacement) == Status::Ok);
    CHECK(cameras.getCamera(watch, view) == Status::Ok && view.fovY == 110 && view.position.x == 0);
    CHECK(cameras.releaseCamera(one, lease) == Status::Denied);
    CHECK(cameras.releaseCamera(replacement, spare) == Status::Ok);
    CHECK(cameras.releaseCamera(replacement, spare) == Status::Stale);
    CHECK(cameras.getCamera(watch, view) == Status::Ok && view.fovY == 50);
    CHECK(cameras.acquireCamera(two, lease) == Status::Ok && cameras.revoke(two) == Status::Ok);
    CHECK(cameras.previewFov(92) && cameras.endFrame() == Status::Ok && cameras.unloadWorld() == Status::Ok);
    CHECK(cameras.loadWorld(4) == Status::Ok && cameras.beginFrame() == Status::Ok);
    CHECK(!cameras.applyCamera(view) && cameras.getCamera(watch, view) == Status::Stale);
    cameras.sampleCamera(view);
    CHECK(cameras.grant(rw, rw, one) == Status::Ok && cameras.acquireCamera(one, spare) == Status::Ok);
    CHECK(cameras.setCameraFov(one, lease, 90) == Status::Stale);
    CHECK(cameras.endFrame() == Status::Ok);
    std::puts("host lifecycle, epochs, owner checks, permissions, thread, budget and reversible HUD passed");
}
