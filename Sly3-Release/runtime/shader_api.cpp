#include "shader_api.h"

#include <nlohmann/json.hpp>
#include <charconv>
#include <cmath>
#include <thread>

namespace slyforge::dev {
namespace {
using Json = nlohmann::json;
constexpr unsigned MaxNodes = 12;
std::atomic<ShaderBackend> renderer{ShaderBackend::Unavailable};
// The game thread owns both the draw adapter and the active queue. The worker
// only reads the backend enum and cancels its lease through the owner epoch.
bool (*preparePass)(){};
ShaderQueue* active{};

const char* name(ShaderBackend backend) {
    switch (backend) {
        case ShaderBackend::OpenGL: return "opengl";
        case ShaderBackend::Vulkan: return "vulkan";
        default: return "unavailable";
    }
}

bool fields(const Json& object, std::initializer_list<const char*> names) {
    if (!object.is_object() || object.size() != names.size()) return false;
    for (auto key : names) if (!object.contains(key)) return false;
    return true;
}

struct Diagnostic {
    int node;
    const char* message;
};

struct Value {
    // A color is an affine function of one immutable scene sample. A scalar
    // can only be a constant. This makes shader cost independent of DAG fanout.
    ShaderRows rows{};
    bool scalar{}, scene{};
    float number{};
};

class Compiler {
    const Json& nodes;
    std::array<Value, MaxNodes> values{};
    enum class Visit { New, Visiting, Done };
    std::array<Visit, MaxNodes> visits{};
    bool sceneSeen{};

    int index(const Json& link, int node) const {
        if (!link.is_number_unsigned() || link.get<uint64_t>() >= nodes.size())
            throw Diagnostic{node, "Expected a zero-based node index"};
        return link.get<int>();
    }

    static float number(const Json& field, int node) {
        if (!field.is_number()) throw Diagnostic{node, "Expected a number"};
        const auto n = field.get<double>();
        if (!std::isfinite(n) || n < -2 || n > 2)
            throw Diagnostic{node, "Constant outside -2 to 2"};
        return float(n);
    }

    const Value& visit(int i) {
        if (visits[i] == Visit::Visiting) throw Diagnostic{i, "Cycle"};
        Value& out = values[i];
        if (visits[i] == Visit::Done) return out;
        visits[i] = Visit::Visiting;
        const auto& node = nodes[i];
        if (!node.contains("op") || !node.at("op").is_string())
            throw Diagnostic{i, "Missing node operation"};
        const auto& op = node.at("op");
        auto require = [&](std::initializer_list<const char*> keys) {
            if (!fields(node, keys)) throw Diagnostic{i, "Unexpected node fields"};
        };
        auto input = [&](const char* key) -> const Value& { return visit(index(node.at(key), i)); };
        auto color = [&](const char* key) -> const Value& {
            const Value& value = input(key);
            if (value.scalar) throw Diagnostic{i, "Expected an RGB input"};
            return value;
        };
        auto factor = [&](float maximum) {
            const Value& value = input("factor");
            if (!value.scalar || value.number < 0 || value.number > maximum)
                throw Diagnostic{i, "Expected a scalar factor in range"};
            return value.number;
        };

        if (op == "scene") {
            require({"op"});
            if (sceneSeen) throw Diagnostic{i, "Only one scene input is allowed"};
            sceneSeen = out.scene = true;
            for (int c = 0; c < 3; ++c) out.rows[c][c] = 1.f;
        } else if (op == "scalar") {
            require({"op", "value"});
            out.scalar = true;
            out.number = number(node.at("value"), i);
        } else if (op == "rgb") {
            require({"op", "value"});
            const auto& rgb = node.at("value");
            if (!rgb.is_array() || rgb.size() != 3) throw Diagnostic{i, "Expected three RGB components"};
            for (int c = 0; c < 3; ++c) out.rows[c][3] = number(rgb[c], i);
        } else if (op == "invert") {
            require({"op", "a"});
            out = color("a");
            for (auto& row : out.rows) {
                for (auto& v : row) v = -v;
                row[3] += 1.f;
            }
        } else if (op == "saturation") {
            require({"op", "a", "factor"});
            const auto& a = color("a");
            out.scene = a.scene;
            const float t = factor(2.f);
            for (int j = 0; j < 4; ++j) {
                const float luma = a.rows[0][j]*0.2126f + a.rows[1][j]*0.7152f + a.rows[2][j]*0.0722f;
                for (int c = 0; c < 3; ++c) out.rows[c][j] = luma*(1.f-t) + a.rows[c][j]*t;
            }
        } else if (op == "multiply" || op == "add" || op == "mix") {
            if (op == "mix") require({"op", "a", "b", "factor"});
            else require({"op", "a", "b"});
            const auto& a = color("a");
            const auto& b = input("b");
            if (op == "multiply" && b.scene)
                throw Diagnostic{i, "Multiply needs a constant scalar or RGB second input"};
            if (op != "multiply" && b.scalar) throw Diagnostic{i, "Expected an RGB second input"};
            const float t = op == "mix" ? factor(1.f) : 0.f;
            out.scene = a.scene || b.scene;
            for (int c = 0; c < 3; ++c) {
                const float scale = b.scalar ? b.number : b.rows[c][3];
                for (int j = 0; j < 4; ++j) {
                    const float x = a.rows[c][j], y = b.rows[c][j];
                    out.rows[c][j] = op == "multiply" ? x * scale :
                                     op == "add" ? x + y : x*(1.f-t) + y*t;
                }
            }
        } else throw Diagnostic{i, "Unknown operation"};
        for (const auto& row : out.rows) for (float v : row)
            if (!std::isfinite(v) || std::abs(v) > 8.f)
                throw Diagnostic{i, "Color transform exceeds coefficient budget"};
        visits[i] = Visit::Done;
        return out;
    }
public:
    explicit Compiler(const Json& list) : nodes(list) {}
    ShaderRows compile(const Json& output) {
        if (!nodes.is_array() || nodes.empty() || nodes.size() > MaxNodes)
            throw Diagnostic{-1, "Expected 1 to 12 nodes"};
        const int root = index(output, -1);
        const auto& value = visit(root);
        if (value.scalar || !value.scene) throw Diagnostic{root, "Output must use the RGB scene input"};
        for (int i = 0; i < int(nodes.size()); ++i)
            if (visits[i] != Visit::Done) throw Diagnostic{i, "Unreachable node"};
        return value.rows;
    }
};

std::string encode(uint64_t value) {
    std::string text(16, '0');
    for (int i = 15; i >= 0; --i, value >>= 4) text[i] = "0123456789abcdef"[value & 15];
    return text;
}

uint64_t decode(const Json& field) {
    if (!field.is_string()) return 0;
    const auto& text = field.get_ref<const std::string&>();
    if (text.size() != 16 || text.find_first_not_of("0123456789abcdef") != text.npos) return 0;
    uint64_t value{};
    return std::from_chars(text.data(), text.data()+16, value, 16).ec == std::errc{} ? value : 0;
}

bool editable(const Snapshot& state) {
    return state.inWorld && state.worldEpoch && state.worldSerial && state.editable && !state.paused;
}
} // namespace

void setShaderRenderer(ShaderBackend backend, bool (*prepare)()) {
    if (active) active->clear();
    preparePass = prepare;
    renderer.store(prepare ? backend : ShaderBackend::Unavailable);
}

const ShaderRows* activeShaderPass() {
    return active && active->lease.owner == active->owner.load() ? &active->lease.rows : nullptr;
}

void ShaderQueue::clear() {
    if (active == this) active = nullptr;
    lease = {};
}

ShaderQueue::~ShaderQueue() { clear(); }

int ShaderQueue::submit(Command request) {
    // One pipe producer. A timed-out Running command retains the slot until
    // the render thread finishes checking the native shader.
    const auto previous = phase.load();
    if (previous != Phase::Idle && previous != Phase::Done) return -32008;
    if (connected && !connected()) { revoke(); return -32009; }
    command = request;
    phase.store(Phase::Pending);
    while (phase.load() != Phase::Done) {
        const bool closed = connected && !connected();
        if (closed || Clock::now() >= request.deadline) {
            auto pending = Phase::Pending;
            phase.compare_exchange_strong(pending, Phase::Idle);
            if (closed) revoke();
            return -32009;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return result;
}

void ShaderQueue::pump(const Snapshot& state) {
    auto validWorld = [&](const Pass& pass) {
        return state.inWorld && state.worldEpoch == pass.epoch && state.worldSerial == pass.serial;
    };
    if (lease.handle && (lease.owner != owner.load() || !editable(state) || !validWorld(lease))) clear();
    auto pending = Phase::Pending;
    if (!phase.compare_exchange_strong(pending, Phase::Running)) return;
    const auto& pass = command.pass;
    auto cancelled = [&] { return pass.owner != owner.load() || Clock::now() >= command.deadline; };
    if (cancelled()) result = -32009;
    else if (!validWorld(pass)) result = -32004;
    else if (!editable(state)) result = -32008;
    else if (command.release) {
        if (lease.handle != pass.handle || lease.owner != pass.owner) result = -32004;
        else { clear(); result = 0; }
    } else if ((active && active != this) || !preparePass || renderer.load() != pass.backend || !preparePass()) {
        result = -32008;
    } else if (cancelled()) result = -32009;
    else {
        lease = pass;
        active = this;
        result = 0;
    }
    frame = state.frame;
    phase.store(Phase::Done);
}

std::string ShaderQueue::respond(const Json& id, std::string_view method, const Json& params,
        uint64_t& next, uint64_t world, const Snapshot& pinned, const Snapshot& state,
        std::chrono::milliseconds timeout) {
    auto success = [&](Json result) {
        return Json{{"jsonrpc","2.0"},{"id",id},{"result",std::move(result)}}.dump();
    };
    auto error = [&](int code, const char* message, Json data = nullptr) {
        Json body = {{"code",code},{"message",message}};
        if (!data.is_null()) body["data"] = std::move(data);
        return Json{{"jsonrpc","2.0"},{"id",id},{"error",std::move(body)}}.dump();
    };
    const bool validate = method == "shader.validate", release = method == "shader.releasePass";
    if (!validate && !release && method != "shader.installPass") return error(-32601, "Method not found");
    if (validate ? !fields(params, {"backend","graph"}) : release ? !fields(params, {"world","pass"})
                                                                 : !fields(params, {"world","backend","graph"}))
        return error(-32602, "Invalid params");
    if (!validate) {
        const auto supplied = decode(params.at("world"));
        if (!supplied) return error(-32602, "Invalid world handle");
        if (supplied != world || pinned.worldEpoch != state.worldEpoch || pinned.worldSerial != state.worldSerial)
            return error(-32004, "Stale snapshot handle");
        if (!editable(pinned)) return error(-32008, "Shader preview unavailable");
    }
    if (!editable(state)) return error(-32008, "Shader preview unavailable");
    Pass pass{owner.load(), state.worldEpoch, 0, state.worldSerial, renderer.load()};
    if (release) {
        pass.handle = decode(params.at("pass"));
        if (!pass.handle) return error(-32602, "Invalid pass handle");
    } else {
        const auto& graph = params.at("graph");
        const auto& target = params.at("backend");
        if (!target.is_string() || !graph.is_object()) return error(-32602, "Invalid params");
        try {
            if (pass.backend == ShaderBackend::Unavailable || target != name(pass.backend))
                throw Diagnostic{-1, "An active matching desktop renderer is required"};
            if (!fields(graph, {"stage","nodes","output"}) || graph.at("stage") != "postColor")
                throw Diagnostic{-1, "Expected a postColor graph with nodes and output"};
            pass.rows = Compiler(graph.at("nodes")).compile(graph.at("output"));
        } catch (Diagnostic d) {
            Json issue = {{"node",d.node},{"message",d.message}};
            if (validate) return success({{"valid",false},{"backend",name(pass.backend)},{"diagnostics",Json::array({issue})}});
            return error(-32602, "Invalid shader descriptor", issue);
        }
        if (validate) return success({{"valid",true},{"backend",name(pass.backend)},{"diagnostics",Json::array()},
                                      {"rows",pass.rows}});
        if (!next || next == UINT64_MAX) return error(-32006, "Pass limit reached");
        pass.handle = next++;
    }
    switch (submit({pass, release, Clock::now() + timeout})) {
        case 0:
            if (release) return success({{"active",false},{"frame",frame}});
            return success({{"active",true},{"frame",frame},{"backend",name(pass.backend)},
                            {"pass",encode(pass.handle)},{"ticket",encode(pass.handle)},{"status","installed"}});
        case -32004: return error(-32004, "Stale world or pass handle");
        case -32009: return error(-32009, "Shader timeout, completion unknown");
        default: return error(-32008, "Shader preview unavailable");
    }
}
} // namespace slyforge::dev
