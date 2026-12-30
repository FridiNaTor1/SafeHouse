#pragma once

#include "dev_snapshot.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/detail/debug_sample.h"
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <thread>
#include <utility>

namespace slyforge::dev {
// Single pipe worker, single simulation consumer. Only copied source metadata
// crosses the boundary. The interpreter is never blocked in an import.
class DebugControl {
    using Clock = std::chrono::steady_clock;
    using Location = sly::debug::Location;
    using Sample = sly::debug::Sample;
public:
    static constexpr unsigned MaxSites = 64;
    enum class Action { Attach, Breakpoint, Pause, Into, Over, Out, Inspect, Resume, Detach };
    enum class Reason { None, Pause, Step, Breakpoint };
    struct Command {
        Action action{};
        uint64_t session{};
        std::string source;
        unsigned line{};
    };
    struct Reply {
        int error{};
        unsigned count{};
        std::array<Location, MaxSites> sites{};
        Sample sample{};
        uint64_t frame{};
        Reason reason{};
    };
    const std::string project;
    explicit DebugControl(std::string id, std::function<bool()> probe = {})
        : project(std::move(id)), connected(std::move(probe)) {}
    void revoke() { ++generation; }

    Reply submit(const Snapshot& snapshot, Command request, std::chrono::milliseconds timeout) {
        const auto previous = phase.load();
        if (previous != Phase::Idle && previous != Phase::Done) return {-32008};
        const auto until = Clock::now() + timeout;
        command = std::move(request);
        deadline = until;
        requestEpoch = snapshot.worldEpoch;
        requestSerial = snapshot.worldSerial;
        requester = generation.load();
        phase.store(Phase::Pending);
        while (phase.load() != Phase::Done) {
            if (Clock::now() >= until || (connected && !connected())) {
                auto pending = Phase::Pending;
                phase.compare_exchange_strong(pending, Phase::Idle);
                revoke();
                return {-32009};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return reply;
    }

    // Runs at the beginning of a simulation tick, including invalidation on
    // unload. Pending steps finish only after the WASM invocation has yielded.
    void pump(const Snapshot& state) {
        const bool available = state.editable && state.inWorld && !state.paused &&
            state.worldEpoch && state.worldSerial && state.profile && state.profile->mods.size() == 1 &&
            state.profile->mods[0].active && state.profile->mods[0].kind == "hud" &&
            state.profile->mods[0].modId == project;
        if (!available || epoch != state.worldEpoch || serial != state.worldSerial || failed) {
            detach();
            count = 0;
            epoch = available ? state.worldEpoch : 0;
            serial = available ? state.worldSerial : 0;
            failed = false;
        }
        frame = state.frame;
        auto pending = Phase::Pending;
        const bool fresh = phase.compare_exchange_strong(pending, Phase::Running);
        // A new hello and its first command may have arrived in this tick.
        // Read the generation after acquiring the command from the worker.
        const auto owner = generation.load();
        if (session && client != owner) detach();
        if (!fresh && pending != Phase::Running) return;
        if (requester != owner || Clock::now() >= deadline) {
            detach();
            return complete(-32009);
        }
        if (!available || requestEpoch != epoch || requestSerial != serial) return complete(-32004);
        if (fresh && command.action == Action::Attach) {
            if (session || !count) return complete(-32008);
            session = command.session;
            client = requester;
            reply = {};
            reply.count = count;
            std::copy_n(sites.begin(), count, reply.sites.begin());
            return complete(0);
        }
        if (!session || session != command.session) return complete(-32004);
        if (fresh) {
            reply = {};
            switch (command.action) {
            case Action::Breakpoint:
                for (unsigned i = 0; i < count; ++i) {
                    if (command.source == sites[i].source && command.line == sites[i].line) {
                        breakpoint = i;
                        reply.sample.location = sites[i];
                        return complete(0);
                    }
                }
                return complete(-32011);
            case Action::Resume:
                if (!paused()) return complete(-32008);
                reason = Reason::None;
                return complete(0);
            case Action::Detach:
                detach();
                return complete(0);
            case Action::Pause:
                if (!paused()) seeking = Action::Pause;
                break;
            case Action::Into:
            case Action::Over:
            case Action::Out:
                if (!paused() || (command.action == Action::Out && !stop.location.depth))
                    return complete(-32008);
                seeking = command.action;
                stepDepth = stop.location.depth;
                reason = Reason::None;
                break;
            case Action::Inspect:
                if (!paused() && breakpoint == MaxSites) return complete(-32008);
                break; // An armed breakpoint may need another simulation tick.
            default: return complete(-32008);
            }
        }
        if (paused()) {
            reply.sample = stop;
            reply.frame = stopFrame;
            reply.reason = reason;
            complete(0);
        }
    }

    bool accepts(const std::string& id, const Context& who) const {
        return epoch && epoch == who.epoch && id == project && !failed;
    }
    bool paused() const { return reason != Reason::None && client == generation.load(); }

    // Metered command import. Observe actual compiled locations before allowing
    // clients to bind them. Unknown source names never become host file paths.
    Status checkpoint(const void* bytes, unsigned size, void* out, unsigned outSize, unsigned calls) {
        if (size != sizeof(Sample) || outSize != sizeof(unsigned)) return Status::Invalid;
        Sample sample;
        std::memcpy(&sample, bytes, sizeof sample);
        const auto& location = sample.location;
        if (!valid(sample) || yielding != Reason::None) return Status::Invalid;
        unsigned i = 0;
        while (i < count && (location.line != sites[i].line || std::strcmp(location.source, sites[i].source))) ++i;
        if (i == count) {
            if (count == MaxSites) return Status::Limit;
            sites[count++] = location;
        } else if (std::strcmp(location.function, sites[i].function)) return Status::Conflict;
        if (session && client == generation.load()) {
            if (seeking == Action::Pause) yielding = Reason::Pause;
            else if (i == breakpoint) yielding = Reason::Breakpoint;
            else if (seeking == Action::Into || (seeking == Action::Over && location.depth <= stepDepth) ||
                     (seeking == Action::Out && location.depth < stepDepth)) yielding = Reason::Step;
        }
        const unsigned suspend = yielding != Reason::None;
        if (suspend) {
            stop = sample;
            stopFrame = frame;
            yieldCalls = calls;
        }
        std::memcpy(out, &suspend, sizeof suspend);
        return Status::Ok;
    }

    void returned(bool ok, unsigned calls) {
        if (yielding == Reason::None) return;
        // A cooperative yield must return immediately without more host work.
        if (!ok || calls != yieldCalls) failed = true;
        else reason = yielding;
        seeking = Action::Resume;
        yielding = Reason::None;
    }

private:
    std::function<bool()> connected;
    enum class Phase { Idle, Pending, Running, Done };
    std::atomic<Phase> phase{Phase::Idle};
    std::atomic<uint64_t> generation{1};
    Command command{};
    Reply reply{};
    Clock::time_point deadline{};
    uint64_t requester{}, requestEpoch{};
    unsigned requestSerial{};

    // Simulation thread only.
    uint64_t epoch{}, frame{}, session{}, client{}, stopFrame{};
    unsigned serial{}, count{}, breakpoint{MaxSites}, stepDepth{}, yieldCalls{};
    bool failed{};
    std::array<Location, MaxSites> sites{};
    Sample stop{};
    Reason reason{}, yielding{};
    Action seeking{Action::Resume};

    void complete(int error) {
        reply.error = error;
        phase.store(Phase::Done);
    }
    void detach() {
        session = client = 0;
        reason = yielding = Reason::None;
        seeking = Action::Resume;
        breakpoint = MaxSites;
        stop = {};
    }

    template<size_t N> static bool validSymbol(const char (&symbol)[N], bool source = false) {
        const auto end = std::find(symbol, symbol + N, '\0');
        if (end == symbol || end == symbol + N || symbol[0] == '.' ||
            !std::all_of(end, symbol + N, [](char c) { return c == 0; })) return false;
        return std::all_of(symbol, end, [source](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '_' || (source && (c == '.' || c == '-'));
        });
    }
    static bool valid(const Sample& sample) {
        const auto& location = sample.location;
        if (!validSymbol(location.source, true) || !validSymbol(location.function) ||
            location.depth >= sly::debug::MaxDepth || !location.line || location.line > 10000000 ||
            sample.count > sly::debug::MaxWatches) return false;
        for (unsigned i = 0; i < sample.count; ++i) {
            const auto& var = sample.watches[i];
            if (!validSymbol(var.name) || var.type < sly::debug::I32 || var.type > sly::debug::Flag ||
                (var.type == sly::debug::Flag && var.bits > 1) ||
                (var.type == sly::debug::F32 && !std::isfinite(std::bit_cast<float>(var.bits)))) return false;
            for (unsigned j = 0; j < i; ++j)
                if (!std::strcmp(var.name, sample.watches[j].name)) return false;
        }
        return true;
    }
};

// The owning server and all guests run on the simulation thread. A normal
// game has no controller and cannot be attached to by a network debugger.
inline thread_local DebugControl* activeDebug{};
}
