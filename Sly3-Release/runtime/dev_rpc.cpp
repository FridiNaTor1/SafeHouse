#include "dev_rpc.h"
#include "shader_api.h"
#include "guest.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <set>
#include <thread>
#include <vector>

namespace slyforge::dev {
namespace {
using Json = nlohmann::json;

struct InvalidFrame {};

// The library checks Unicode and the JSON grammar. Refuse raw NUL explicitly
// because some readers treat it as EOF, and check decoded keys before insertion.
Json parse(std::string_view input) {
    if (input.empty() || input.size() > MaxFrame || input.find('\0') != input.npos ||
        input.starts_with("\xef\xbb\xbf")) throw InvalidFrame{};
    std::vector<std::set<std::string>> keys;
    unsigned events = 0;
    return Json::parse(input, [&](int depth, Json::parse_event_t event, Json& value) {
        using Event = Json::parse_event_t;
        if (++events > 256) throw InvalidFrame{};
        if (event == Event::object_start || event == Event::array_start) {
            if (depth >= 8) throw InvalidFrame{};
            if (event == Event::object_start) keys.emplace_back();
        }
        if (event == Event::object_end) keys.pop_back();
        if (event == Event::key && !keys.back().insert(value.get_ref<const std::string&>()).second)
            throw InvalidFrame{};
        return true;
    });
}

bool matchesToken(std::string_view supplied, std::string_view expected) {
    if (expected.empty() || supplied.size() != expected.size()) return false;
    unsigned difference = 0;
    for (size_t i = 0; i < expected.size(); ++i)
        difference |= static_cast<unsigned char>(supplied[i] ^ expected[i]);
    return difference == 0;
}

std::string error(const Json& id, int code, const char* message) {
    return Json{{"jsonrpc", "2.0"}, {"id", id},
                {"error", {{"code", code}, {"message", message}}}}.dump();
}

std::string handle(uint64_t value) {
    std::string text(16, '0');
    for (int i=15; i>=0; --i, value>>=4) text[i] = "0123456789abcdef"[value & 15];
    return text;
}

uint64_t decode(const Json& field) {
    if (!field.is_string()) return 0;
    const auto& text = field.get_ref<const std::string&>();
    if (text.size() != 16 || text.find_first_not_of("0123456789abcdef") != text.npos) return 0;
    uint64_t result{};
    return std::from_chars(text.data(), text.data()+16, result, 16).ec == std::errc{} ? result : 0;
}

std::string success(const Json& id, Json result) {
    return Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}.dump();
}

bool editableCamera(const Snapshot& state) {
    return state.inWorld && state.editable && !state.paused && state.camera.valid;
}

constexpr std::array debugMethods{"debug.attach", "debug.setBreakpoint", "debug.pause", "debug.step",
                                  "debug.inspect", "debug.resume", "debug.detach"};

Json location(const sly::debug::Location& site) {
    return {{"source", site.source}, {"line", site.line}, {"function", site.function}, {"depth", site.depth}};
}

std::string debugRequest(const Json& id, const std::string& method, const Json& args, Session& client,
                         const Snapshot& state, std::chrono::milliseconds timeout) {
    using Action = DebugControl::Action;
    using Reason = DebugControl::Reason;
    const auto bad = [&] { return error(id, -32602, "Invalid params"); };
    const auto stale = [&] { return error(id, -32004, "Stale debug session"); };
    DebugControl::Command command;
    if (method == "debug.attach") {
        if (args.size() != 1 || !args.contains("instance") || !args.at("instance").is_string()) return bad();
        if (args.at("instance") != client.debugger->project) return error(id, -32007, "Instance not granted");
        if (client.debugId) return error(id, -32008, "Already attached");
        command.action = Action::Attach;
    } else {
        if (!args.contains("session") || !decode(args.at("session"))) return bad();
        if (decode(args.at("session")) != client.debugId) return stale();
        command.session = client.debugId;
        if (method == "debug.setBreakpoint") {
            if (args.size() != 3 || !args.contains("source") || !args.at("source").is_string() ||
                !args.contains("line") || !args.at("line").is_number_unsigned() ||
                args.at("line") == 0 || args.at("line") > 10000000) return bad();
            const auto& file = args.at("source").get_ref<const std::string&>();
            if (file.empty() || file.size() > 63 || file[0] == '.' ||
                file.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") != file.npos)
                return bad();
            command.action = Action::Breakpoint;
            command.source = file;
            command.line = args.at("line").get<unsigned>();
        } else if (method == "debug.inspect") {
            if (args.size() != 2 || !args.contains("frame") ||
                !args.at("frame").is_number_unsigned() || args.at("frame") != 0) return bad();
            command.action = Action::Inspect;
        } else if (method == "debug.step") {
            if (args.size() != 2 || !args.contains("mode")) return bad();
            if (args.at("mode") == "into") command.action = Action::Into;
            else if (args.at("mode") == "over") command.action = Action::Over;
            else if (args.at("mode") == "out") command.action = Action::Out;
            else return bad();
        } else {
            if (args.size() != 1) return bad();
            if (method == "debug.pause") command.action = Action::Pause;
            else if (method == "debug.resume") command.action = Action::Resume;
            else if (method == "debug.detach") command.action = Action::Detach;
            else return error(id, -32601, "Method not found");
        }
    }
    const auto action = command.action;
    uint64_t key{};
    if (action == Action::Attach || action == Action::Pause || action == Action::Breakpoint) {
        if (!client.next || client.next == UINT64_MAX) return error(id, -32006, "Debug handle limit reached");
        key = client.next++;
        if (action == Action::Attach) command.session = key;
    }
    const auto reply = client.debugger->submit(state, std::move(command), timeout);
    if (reply.error) {
        if (reply.error == -32004 || reply.error == -32009) client.debugId = 0;
        if (reply.error == -32004) return stale();
        if (reply.error == -32009) return error(id, -32009, "Debug timeout, session revoked");
        if (reply.error == -32011) return error(id, -32011, "Source checkpoint not observed");
        return error(id, -32008, "Checkpoint or debug action unavailable");
    }
    if (action == Action::Attach) {
        client.debugId = key;
        auto sites = Json::array();
        for (unsigned i = 0; i < reply.count; ++i) sites.push_back(location(reply.sites[i]));
        return success(id, {{"session", handle(key)}, {"sites", std::move(sites)}});
    }
    if (action == Action::Breakpoint)
        return success(id, {{"breakpoint", handle(key)}, {"location", location(reply.sample.location)}});
    if (action == Action::Detach) {
        client.debugId = 0;
        return success(id, {{"status", "detached"}});
    }
    if (action == Action::Resume) return success(id, {{"status", "running"}});
    Json result{{"location", location(reply.sample.location)}, {"simulationFrame", reply.frame},
                {"reason", reply.reason == Reason::Breakpoint ? "breakpoint" :
                           reply.reason == Reason::Step ? "step" : "pause"}};
    if (action == Action::Pause) result["ticket"] = handle(key);
    if (action == Action::Inspect) {
        auto variables = Json::array();
        for (unsigned i = 0; i < reply.sample.count; ++i) {
            const auto& item = reply.sample.watches[i];
            Json value;
            switch (item.type) {
            case sly::debug::I32: value = std::bit_cast<int32_t>(item.bits); break;
            case sly::debug::U32: value = item.bits; break;
            case sly::debug::F32: value = std::bit_cast<float>(item.bits); break;
            case sly::debug::Flag: value = bool(item.bits); break;
            }
            constexpr const char* names[] = {"", "int", "unsigned", "float", "bool"};
            variables.push_back({{"name", item.name}, {"type", names[item.type]}, {"value", std::move(value)}});
        }
        result["variables"] = std::move(variables);
    }
    return success(id, std::move(result));
}

std::string capture(const Json& id, const FrameHistory& history, const Snapshot& snapshot, unsigned frames) {
    auto samples = history.read(snapshot, frames);
    if (samples.empty()) return error(id, -32005, "Not enough consecutive simulation samples");
    auto rows = Json::array();
    for (unsigned i = 1; i <= frames; ++i) {
        const auto& a = *samples[i - 1];
        const auto& b = *samples[i];
        Json cpu = nullptr;
        if (a.threadCpuNs && b.threadCpuNs && *b.threadCpuNs >= *a.threadCpuNs)
            cpu = *b.threadCpuNs - *a.threadCpuNs;
        rows.push_back({{"tick", b.total.ticks}, {"frame", b.total.frame}, {"wallNs", b.wallNs - a.wallNs},
            {"threadCpuNs", cpu}, {"guestNs", b.total.elapsedNs - a.total.elapsedNs},
            {"callbacks", b.callbacks - a.callbacks}, {"hostCalls", b.calls - a.calls},
            {"serviceCalls", b.services - a.services}, {"skipped", b.skipped - a.skipped},
            {"overruns", b.total.overruns - a.total.overruns}});
    }
    return success(id, {{"worldSerial", snapshot.worldSerial}, {"frames", std::move(rows)},
                        {"gpuNs", nullptr}, {"budgetNs", WorkBudget::TargetNs}});
}
}

void Session::revoke() {
    if (edits) edits->revoke();
    if (debugger) debugger->revoke();
    if (shaders) shaders->revoke();
    debugId = 0;
}

Session::~Session() { revoke(); }

int CameraQueue::submit(const Snapshot& state, float fov, std::chrono::milliseconds timeout) {
    // Done may belong to a timed-out request. Never overwrite a running slot.
    const auto previous = phase.load();
    if (previous != Phase::Idle && previous != Phase::Done) return -32008;
    if (connected && !connected()) {
        revoke();
        return -32009;
    }
    const auto deadline = Clock::now() + timeout;
    command = {owner.load(), state.worldEpoch, state.worldSerial, fov, deadline};
    phase.store(Phase::Pending);
    while (phase.load() != Phase::Done) {
        if (Clock::now() >= deadline || (connected && !connected())) {
            auto pending = Phase::Pending;
            phase.compare_exchange_strong(pending, Phase::Idle);
            revoke(); // A running callback may complete. Discard its lease next frame.
            return -32009;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (result == -32009) revoke();
    return result;
}

void CameraQueue::pump(const Snapshot& state, const std::function<bool(float)>& apply) {
    auto pending = Phase::Pending;
    const bool ready = phase.compare_exchange_strong(pending, Phase::Running);
    const auto current = owner.load();
    const auto validWorld = [&](const Command& item) {
        return state.inWorld && item.epoch == state.worldEpoch && item.serial == state.worldSerial;
    };
    if (lease.owner && (lease.owner != current || !validWorld(lease) || !editableCamera(state))) {
        apply(0.f); // Housekeeping also runs while paused and during transitions.
        lease = {};
    }
    if (!ready) return;
    if (command.owner != current || Clock::now() >= command.deadline) result = -32009;
    else if (!validWorld(command)) result = -32004;
    else if (!editableCamera(state) || (!command.fov && lease.owner != current) ||
             !apply(command.fov)) result = -32008;
    else {
        lease = command.fov ? command : Command{};
        result = 0;
    }
    phase.store(Phase::Done);
}

ReloadQueue::Reply ReloadQueue::submit(const Snapshot& state, const std::string& id,
        const std::string& digest, const std::string& stage, std::chrono::milliseconds timeout) {
    // One sequential producer. A timed-out Running command retains the slot.
    const auto previous = phase.load();
    if (previous != Phase::Idle && previous != Phase::Done) return {{}, 0, -32008};
    deadline = Clock::now() + timeout;
    Candidate candidate;
    try { candidate = load(id, digest, stage); }
    catch (...) { candidate = {}; }
    // Even refusals are sequenced by the simulation thread. A queued refusal
    // carries no code, cannot trigger apply, and observes the same epoch.
    refused = candidate.failure;
    if (Clock::now() >= deadline || (connected && !connected())) return {{}, 0, -32009};
    epoch = state.worldEpoch;
    serial = state.worldSerial;
    code = std::move(candidate.code);
    phase.store(Phase::Pending);
    while (phase.load() != Phase::Done) {
        if (Clock::now() >= deadline || (connected && !connected())) {
            auto pending = Phase::Pending;
            if (phase.compare_exchange_strong(pending, Phase::Idle)) code.clear();
            return {{}, 0, -32009};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return reply;
}

void ReloadQueue::pump(const Snapshot& state, const Apply& apply, History* history, const std::string& project) {
    auto pending = Phase::Pending;
    if (!phase.compare_exchange_strong(pending, Phase::Running)) return;
    reply = {ReloadStatus::Rejected, state.frame};
    if (Clock::now() >= deadline) reply.error = -32009;
    else if (!state.inWorld || epoch != state.worldEpoch || serial != state.worldSerial) reply.error = -32004;
    else if (!state.editable || state.paused) reply.error = -32008;
    else {
        reply.status = code.empty() ? refused : apply(std::move(code));
        if (history) history->reloaded(project, reply.status);
    }
    code.clear();
    phase.store(Phase::Done);
}

std::string respond(std::string_view request, std::string_view token,
                    Session& session, const Snapshot& state, std::chrono::milliseconds timeout) {
    auto& authenticated = session.authenticated;
    Json packet;
    try {
        packet = parse(request);
    } catch (const InvalidFrame&) {
        return error(nullptr, -32700, "Parse error");
    } catch (const Json::exception&) {
        // Do not forward the parser's diagnostic. It can contain the token.
        return error(nullptr, -32700, "Parse error");
    }
    const auto idIt = packet.find("id");
    const auto methodIt = packet.find("method");
    const auto params = packet.find("params");
    const bool hasParams = params != packet.end();
    if (idIt == packet.end() || !idIt->is_number_unsigned() || *idIt > 2147483647u ||
        methodIt == packet.end() || !methodIt->is_string() ||
        !packet.contains("jsonrpc") || packet.at("jsonrpc") != "2.0" ||
        packet.size() != (hasParams ? 4u : 3u))
        return error(nullptr, -32600, "Invalid Request");

    const auto& id = *idIt;
    const auto& method = methodIt->get_ref<const std::string&>();
    if (method == "session.hello") {
        session.revoke();
        session.release();
        authenticated = session.monitor = session.profiling = false;
        session.debugging = session.capturing = session.shaderEditing = false;
        session.subscription = 0;
        const bool events = hasParams && params->contains("events");
        const bool profiling = hasParams && params->contains("profile");
        const bool debugging = hasParams && params->contains("debug");
        const bool capturing = hasParams && params->contains("capture");
        const bool shader = hasParams && params->contains("shader");
        if (!hasParams || params->size() != (events || profiling || debugging || capturing || shader ? 2u : 1u) ||
            !params->contains("token") || (debugging && params->at("debug") != true) ||
            (capturing && params->at("capture") != true) || (shader && params->at("shader") != true) ||
            (profiling && params->at("profile") != true) ||
            !params->at("token").is_string() || (events && (params->at("events") != true ||
            !session.history || !session.stream)))
            return error(id, -32602, "Invalid params");
        if (!matchesToken(params->at("token").get_ref<const std::string&>(), token))
            return error(id, -32001, "Authentication required");
        if ((debugging && !session.debugger) || (shader && !session.shaders) || (capturing && !session.frames))
            return error(id, -32007, "Developer feature unavailable");
        authenticated = true;
        session.monitor = events;
        session.profiling = profiling;
        session.debugging = debugging;
        session.capturing = capturing;
        session.shaderEditing = shader;
        return success(id, {{"authenticated", true}});
    }
    if (!authenticated) return error(id, -32001, "Authentication required");
    if (session.world && (!state.inWorld || session.pinned.worldEpoch != state.worldEpoch ||
                          session.pinned.worldSerial != state.worldSerial)) session.release();
    const auto bad = [&] { return error(id, -32602, "Invalid params"); };
    const auto stale = [&] { return error(id, -32004, "Stale snapshot handle"); };
    if (std::find(debugMethods.begin(), debugMethods.end(), method) != debugMethods.end()) {
        if (!session.debugging || !session.debugger) return error(id, -32007, "Debugging not granted");
        if (!hasParams || !params->is_object()) return bad();
        return debugRequest(id, method, *params, session, state, timeout);
    }
    if (method == "profile.capture") {
        if (!session.capturing || !session.frames) return error(id, -32007, "Capture not negotiated");
        if (!hasParams || params->size() != 1 || !params->contains("frames") ||
            !params->at("frames").is_number_unsigned() || params->at("frames") == 0 ||
            params->at("frames") > FrameHistory::Capacity) return bad();
        return capture(id, *session.frames, state, params->at("frames").get<unsigned>());
    }
    if (method == "shader.validate" || method == "shader.installPass" || method == "shader.releasePass") {
        if (!session.shaderEditing || !session.shaders) return error(id, -32007, "Shader editing not granted");
        if (!hasParams || !params->is_object()) return bad();
        return session.shaders->respond(id, method, *params, session.next, session.world, session.pinned, state, timeout);
    }
    if (method == "events.subscribe") {
        if (!session.monitor) return error(id, -32007, "Event monitoring not negotiated");
        if (!hasParams || params->size() != 1 || !params->contains("topic") || params->at("topic") != "lifecycle")
            return bad();
        if (session.subscription || !session.next || session.next == UINT64_MAX)
            return error(id, -32006, "Subscription limit reached");
        session.subscription = session.next++;
        return success(id, {{"subscription",handle(session.subscription)}, {"stream",handle(session.stream)}});
    }
    if (method == "events.poll" || method == "events.unsubscribe") {
        if (!session.monitor) return error(id, -32007, "Event monitoring not negotiated");
        const bool poll = method == "events.poll";
        if (!hasParams || params->size() != (poll ? 3u : 1u) || !params->contains("subscription")) return bad();
        const auto key = decode(params->at("subscription"));
        if (!key) return bad();
        if (key != session.subscription) return error(id, -32004, "Stale subscription");
        if (!poll) {
            session.subscription = 0;
            return success(id, {{"unsubscribed",true}});
        }
        if (!params->contains("cursor") || !params->at("cursor").is_number_unsigned() ||
            !params->contains("count") || !params->at("count").is_number_unsigned() ||
            params->at("count") > History::PageSize) return bad();
        const auto page = session.history->read(params->at("cursor").get<uint64_t>(), params->at("count").get<unsigned>());
        if (!page) return bad();
        auto events = Json::array();
        for (unsigned i = 0; i < page->size; ++i) {
            const auto& item = *page->items[i];
            events.push_back({{"sequence",item.sequence}, {"frame",item.frame}, {"worldSerial",item.serial},
                              {"record",item.record}, {"kind",item.kind}, {"modId",item.modId}});
        }
        return success(id, {{"events",std::move(events)}, {"next",page->next},
                            {"dropped",page->dropped}, {"more",page->more}});
    }
    if (method == "world.getCurrent") {
        if (hasParams && (!params->is_object() || !params->empty())) return bad();
        session.release();
        if (!state.inWorld || !state.worldEpoch || !state.worldSerial || state.record < 0 || !state.entities)
            return error(id, -32005, "World unavailable");
        const auto n = state.entities->size();
        if (!session.next || n > MaxEntities || session.next >= UINT64_MAX - n)
            return error(id, -32006, "Snapshot limit reached");
        session.world = session.next;
        session.next += 1 + n;
        session.pinned = state;
        return success(id, {{"world",handle(session.world)}, {"frame",state.frame},
                            {"worldSerial",state.worldSerial}, {"record",state.record}, {"paused",state.paused},
                            {"count",n}, {"truncated",state.truncated}});
    }
    const auto& snap = session.pinned;
    if (method == "package.reload") {
        if (!session.reloads) return error(id, -32007, "Reload not granted");
        if (!hasParams || params->size() != 4 || !params->contains("world")) return bad();
        const auto world = decode(params->at("world"));
        if (!world) return bad();
        if (world != session.world) return stale();
        for (auto key : {"modId", "digest", "stage"})
            if (!params->contains(key) || !params->at(key).is_string()) return bad();
        const auto& mod = params->at("modId").get_ref<const std::string&>();
        const auto& digest = params->at("digest").get_ref<const std::string&>();
        const auto& stage = params->at("stage").get_ref<const std::string&>();
        if (mod.empty() || mod.size() > 64 || mod.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.-") != mod.npos ||
            digest.size() != 64 || digest.find_first_not_of("0123456789ABCDEF") != digest.npos ||
            stage.size() != 32 || stage.find_first_not_of("0123456789abcdef") != stage.npos) return bad();
        if (!snap.editable || !state.editable || snap.paused || state.paused)
            return error(id, -32008, "Reload unavailable");
        const auto reply = session.reloads->submit(state, mod, digest, stage, timeout);
        if (reply.error == -32004) return stale();
        if (reply.error == -32009) return error(id, -32009, "Reload timeout, completion unknown");
        if (reply.error) return error(id, -32008, "Reload unavailable");
        const bool ok = reply.status == ReloadStatus::Applied;
        const bool restart = reply.status == ReloadStatus::RestartRequired;
        session.release(); // Require a fresh world handle even if the build was rejected.
        return success(id, {{"applied",ok}, {"frame",reply.frame}, {"digest",digest},
                            {"status",ok ? "applied" : restart ? "restartRequired" : "rejected"}});
    }
    if (method == "camera.preview" || method == "camera.reset") {
        if (!session.edits) return error(id, -32007, "Camera editing not granted");
        const bool preview = method == "camera.preview";
        if (!hasParams || params->size() != (preview ? 2u : 1u) || !params->contains("world")) return bad();
        const auto world = decode(params->at("world"));
        if (!world) return bad();
        if (world != session.world) return stale();
        float fov{};
        if (preview) {
            if (!params->contains("fovY") || !params->at("fovY").is_number()) return bad();
            const double degrees = params->at("fovY").get<double>();
            if (!(degrees >= 20.0 && degrees <= 110.0)) return bad();
            fov = static_cast<float>(degrees);
        }
        const auto busy = [&] { return error(id, -32008, "Camera unavailable or busy"); };
        if (!editableCamera(snap) || !editableCamera(state)) return busy();
        switch (session.edits->submit(snap, fov, timeout)) {
            case 0: return success(id, {{"active",preview}, {"fovY",preview ? Json(fov) : Json(nullptr)}});
            case -32004: return stale();
            case -32009: return error(id, -32009, "Camera timeout, completion unknown");
            default: return busy();
        }
    }
    if (method == "entity.getTransform") {
        if (!hasParams || params->size() != 1 || !params->contains("entity")) return bad();
        const auto entity = decode(params->at("entity"));
        if (!entity) return bad();
        if (!session.world || entity <= session.world || entity - session.world > snap.entities->size())
            return stale();
        const auto& item = (*snap.entities)[entity - session.world - 1];
        return success(id, {{"matrix",item.matrix}});
    }
    const bool profiling = method == "runtime.getProfile";
    if (profiling && !session.profiling) return error(id, -32007, "Profiling not negotiated");
    if (profiling || method == "world.listEntities" || method == "player.getState" || method == "camera.getState") {
        const bool page = method == "world.listEntities";
        const bool continuation = profiling && hasParams && params->contains("cursor");
        if (!hasParams || params->size() != ((page || continuation) ? 3u : 1u) || !params->contains("world")) return bad();
        const auto world = decode(params->at("world"));
        if (!world) return bad();
        if (world != session.world) return stale();
        if (profiling) {
            if (!snap.profile) return error(id, -32005, "Profile unavailable");
            const auto& t = snap.profile->total;
            // The six initial SDK requests include the snapshot pin. Read
            // every continuation from that pin and keep small replies intact.
            const size_t total = snap.profile->mods.size();
            if (total > (MaxSessionRequests - 6) * ProfilePage)
                return error(id, -32010, "Profile exceeds the inspection session budget");
            size_t first = 0;
            if (continuation) {
                if (!params->at("cursor").is_number_unsigned() || !params->contains("count") ||
                    !params->at("count").is_number_unsigned() || params->at("count") != ProfilePage) return bad();
                const auto cursor = params->at("cursor").get<uint64_t>();
                if (!cursor || cursor >= total || cursor % ProfilePage) return bad();
                first = static_cast<size_t>(cursor);
            }
            const auto end = std::min(total, first + ProfilePage);
            auto mods = Json::array();
            for (size_t i = first; i < end; ++i) {
                const auto& m = snap.profile->mods[i];
                const auto& w = m.work;
                mods.push_back({{"modId",m.modId}, {"kind",m.kind}, {"active",m.active},
                    {"callbacks",w.callbacks}, {"hostCalls",w.hostCalls}, {"serviceCalls",w.serviceCalls},
                    {"skipped",w.skipped}, {"elapsedNs",w.elapsedNs}, {"peakNs",w.peakNs},
                    {"memoryBytes",m.memoryBytes}, {"reason",m.reason}});
            }
            Json result = {{"frame",t.frame}, {"ticks",t.ticks}, {"elapsedNs",t.elapsedNs},
                {"peakNs",t.peakNs}, {"overruns",t.overruns}, {"budgetNs",WorkBudget::TargetNs},
                {"hostCallLimit",Host::MaxCalls}, {"serviceCallLimit",Guest::MaxServiceCalls},
                {"updateInstructionLimit",Guest::UpdateBudget}, {"mods",std::move(mods)}};
            if (total > ProfilePage) {
                result["next"] = end;
                result["total"] = total;
            }
            auto reply = success(id, std::move(result));
            if (reply.size() > MaxFrame) return error(id, -32010, "Profile page exceeds the frame budget");
            return reply;
        }
        const auto& items = *snap.entities;
        if (page) {
            if (!params->contains("cursor") || !params->contains("count") ||
                !params->at("cursor").is_number_unsigned() || !params->at("count").is_number_unsigned()) return bad();
            const auto start = params->at("cursor").get<uint64_t>();
            const auto count = params->at("count").get<uint64_t>();
            if (!count || count > 256 || start > items.size()) return bad();
            const auto end = std::min<size_t>(items.size(), start+count);
            Json entities = Json::array();
            for (size_t i=start; i<end; ++i) {
                const auto& item = items[i];
                const auto& m = item.matrix;
                entities.push_back({{"entity",handle(world+i+1)}, {"oid",item.oid}, {"cid",item.cid},
                                    {"controlled",item.controlled}, {"position",{m[12],m[13],m[14]}}});
            }
            return success(id, {{"entities",std::move(entities)}, {"next",end < items.size() ? Json(end) : Json(nullptr)}});
        }
        if (method == "player.getState") {
            for (size_t i=0; i<items.size(); ++i)
                if (items[i].controlled && snap.playerActivation && items[i].activation == snap.playerActivation)
                    return success(id, {{"entity",handle(world+i+1)}, {"position",snap.playerPosition},
                                        {"velocity",snap.playerVelocity}});
            return success(id, {{"entity",nullptr},{"position",nullptr},{"velocity",nullptr}});
        }
        const auto& c = snap.camera;
        if (!c.valid) return success(id, {{"available",false}});
        return success(id, {{"available",true}, {"position",c.position}, {"forward",c.forward},
                            {"up",c.up}, {"fovY",c.fovY}, {"mode",c.mode}});
    }
    if (hasParams && (!params->is_object() || !params->empty()))
        return error(id, -32602, "Invalid params");

    if (method == "runtime.ping") return success(id, {{"pong", true}});
    if (method == "runtime.getVersion")
        return success(id, {{"protocol", session.reloads ? 4 : session.edits ? 3 : 2}, {"runtime", "SafeHouse"}, {"channel", "development"}});
    if (method == "runtime.getCapabilities") {
        Json methods = {"runtime.ping", "runtime.getVersion", "runtime.getCapabilities", "engine.getState",
                        "world.getCurrent", "world.listEntities", "entity.getTransform",
                        "player.getState", "camera.getState"};
        if (session.edits) {
            methods.push_back("camera.preview");
            methods.push_back("camera.reset");
        }
        if (session.reloads) methods.push_back("package.reload");
        if (session.debugging) for (auto methodName : debugMethods) methods.push_back(methodName);
        if (session.capturing) methods.push_back("profile.capture");
        if (session.shaderEditing) {
            methods.push_back("shader.validate");
            methods.push_back("shader.installPass");
            methods.push_back("shader.releasePass");
        }
        if (session.profiling) methods.push_back("runtime.getProfile");
        if (session.monitor) {
            methods.push_back("events.subscribe");
            methods.push_back("events.poll");
            methods.push_back("events.unsubscribe");
        }
        return success(id, {{"read", true}, {"write", session.edits != nullptr || session.reloads != nullptr ||
                                                      session.debugging || session.shaderEditing},
                            {"maxFrame", MaxFrame}, {"methods", std::move(methods)}});
    }
    if (method == "engine.getState")
        return success(id, {{"inWorld", state.inWorld}, {"frame", state.frame}, {"worldSerial", state.worldSerial}});
    return error(id, -32601, "Method not found");
}
}
