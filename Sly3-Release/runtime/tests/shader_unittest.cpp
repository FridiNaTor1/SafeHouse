#include "../dev_rpc.h"
#include "../shader_api.h"

#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <future>
#include <limits>

using namespace slyforge::dev;
using namespace std::chrono_literals;
using Json = nlohmann::json;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "%d failed: %s\n", __LINE__, #test); return 1; } } while (0)

namespace {
bool ready = true;
unsigned prepares{};
bool prepare() { ++prepares; return ready; }
}

int main() {
    Snapshot state{true, 23, 41};
    state.worldEpoch = 5;
    state.record = 4;
    state.editable = true;
    state.entities = std::make_shared<const std::vector<Entity>>();
    bool connected = true;
    ShaderQueue queue([&] { return connected; });
    Session guest(100), dev(1000, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &queue);
    auto call = [&](Session& client, const char* method, Json params, std::chrono::milliseconds timeout = 1000ms) {
        const Json request{{"jsonrpc","2.0"},{"id",1},{"method",method},{"params",std::move(params)}};
        return Json::parse(respond(request.dump(), "private", client, state, timeout));
    };
    auto rpc = [&](const char* method, Json params = Json::object()) {
        return call(dev, method, std::move(params));
    };
    auto commit = [&](const char* method, Json params, const Snapshot& boundary) {
        auto pending = std::async(std::launch::async, [&] { return rpc(method, std::move(params)); });
        while (pending.wait_for(1ms) != std::future_status::ready) queue.pump(boundary);
        return pending.get();
    };
    constexpr auto check = "shader.validate", install = "shader.installPass", release = "shader.releasePass";
    const Json hello = {{"token","private"},{"shader",true}};
    Json query = Json::parse(R"({"backend":"opengl","graph":{"stage":"postColor","nodes":[
        {"op":"scene"},{"op":"rgb","value":[0.5,1,1.5]},{"op":"multiply","a":0,"b":1},
        {"op":"rgb","value":[0.2,0,-0.1]},{"op":"add","a":2,"b":3}],"output":4}})");
    CHECK(rpc(check, query)["error"]["code"] == -32001);
    CHECK(call(guest, "session.hello", hello)["error"]["code"] == -32007);
    CHECK(rpc("session.hello", {{"token","private"}}).contains("result"));
    CHECK(rpc("runtime.getCapabilities")["result"]["write"] == false);
    for (const auto* method : {check, install, release}) CHECK(rpc(method, query)["error"]["code"] == -32007);
    CHECK(rpc("session.hello", hello).contains("result"));
    auto caps = rpc("runtime.getCapabilities")["result"];
    CHECK(caps["write"] == true && caps["methods"].size() == 12);
    CHECK(rpc(check, query)["result"]["valid"] == false);
    setShaderRenderer(ShaderBackend::OpenGL, prepare);
    auto valid = rpc(check, query)["result"];
    CHECK(valid["valid"] == true && valid["diagnostics"].empty());
    const ShaderRows expected = {{{0.5f,0,0,0.2f},{0,1,0,0},{0,0,1.5f,-0.1f}}};
    CHECK(valid["rows"].get<ShaderRows>() == expected && prepares == 0 && !activeShaderPass());
    auto bad = [&](Json candidate, int node) {
        const auto result = rpc(check, std::move(candidate)).at("result");
        return result.at("valid") == false && result.at("diagnostics").at(0).at("node") == node;
    };
    for (auto target : {"vulkan", "compute", "OpenGL"}) {
        auto wrong = query;
        wrong["backend"] = target;
        CHECK(bad(wrong, -1));
    }
    auto wrong = query;
    wrong["graph"]["stage"] = "compute";
    CHECK(bad(wrong, -1));
    wrong = query;
    wrong["graph"]["source"] = "unapproved";
    CHECK(bad(wrong, -1));
    wrong = query;
    wrong["graph"]["nodes"][0]["resource"] = "depth";
    CHECK(bad(wrong, 0));
    for (auto link : {Json(-1), Json(9), Json(UINT64_MAX), Json(1.0), Json("1"), Json(nullptr)}) {
        wrong = query;
        wrong["graph"]["nodes"][2]["b"] = link;
        CHECK(bad(wrong, 2));
    }
    wrong = query;
    wrong["graph"]["nodes"][2]["a"] = 4;
    CHECK(bad(wrong, 4));
    wrong = query;
    wrong["graph"]["nodes"][2]["b"] = 0;
    CHECK(bad(wrong, 2));
    wrong = query;
    wrong["graph"]["nodes"][2]["op"] = "sampleTexture";
    CHECK(bad(wrong, 2));
    wrong = query;
    wrong["graph"]["nodes"][3] = {{"op","scalar"},{"value",1}};
    CHECK(bad(wrong, 4));
    wrong = query;
    wrong["graph"]["nodes"][1]["value"][2] = 2.01;
    CHECK(bad(wrong, 1));
    wrong = query;
    wrong["graph"]["nodes"][1]["value"][2] = std::numeric_limits<float>::infinity();
    CHECK(bad(wrong, 1));
    wrong = query;
    wrong["graph"]["nodes"].push_back({{"op","scene"}});
    CHECK(bad(wrong, 5));
    Json budget = Json::parse(R"({"backend":"opengl","graph":{"stage":"postColor","nodes":[
        {"op":"scene"},{"op":"scalar","value":2}],"output":5}})");
    for (int i = 2; i < 6; ++i)
        budget["graph"]["nodes"].push_back({{"op","multiply"},{"a",i == 2 ? 0 : i-1},{"b",1}});
    CHECK(bad(budget, 5));
    budget["graph"]["nodes"][1]["value"] = 1;
    for (int i = 6; i < 12; ++i) budget["graph"]["nodes"].push_back({{"op","invert"},{"a",i-1}});
    budget["graph"]["output"] = 11;
    CHECK(rpc(check, budget)["result"]["valid"] == true);
    budget["graph"]["nodes"].push_back({{"op","invert"},{"a",11}});
    CHECK(bad(budget, -1));

    auto world = rpc("world.getCurrent")["result"]["world"];
    auto descriptor = query;
    descriptor["world"] = world;
    CHECK(rpc(install, query)["error"]["code"] == -32602);
    CHECK(call(dev, install, descriptor, 0ms)["error"]["code"] == -32009);
    queue.pump(state);
    CHECK(!activeShaderPass());
    auto applied = commit(install, descriptor, state).at("result");
    CHECK(applied["pass"] == applied["ticket"] && applied["frame"] == 23 && applied["status"] == "installed");
    CHECK(activeShaderPass() && *activeShaderPass() == expected && prepares == 1);
    Json remove{{"world",world},{"pass",applied["pass"]}};
    wrong["world"] = world;
    CHECK(rpc(install, wrong)["error"]["code"] == -32602);
    CHECK(activeShaderPass() && *activeShaderPass() == expected && prepares == 1);
    auto replacement = Json::parse(R"({"backend":"opengl","graph":{"stage":"postColor","nodes":[
        {"op":"scene"},{"op":"scalar","value":0},{"op":"saturation","a":0,"factor":1},
        {"op":"invert","a":0},{"op":"scalar","value":0.5},{"op":"mix","a":2,"b":3,"factor":4}],"output":5}})");
    replacement["world"] = world;
    ready = false;
    CHECK(commit(install, replacement, state)["error"]["code"] == -32008);
    CHECK(activeShaderPass() && *activeShaderPass() == expected);
    ready = true;
    auto installed = commit(install, replacement, state).at("result");
    CHECK(installed["pass"] != applied["pass"] && activeShaderPass());
    CHECK(std::abs((*activeShaderPass())[0][0] + 0.3937f) < 0.00001f && (*activeShaderPass())[1][3] == 0.5f);
    CHECK(commit(release, remove, state)["error"]["code"] == -32004 && activeShaderPass());
    remove["pass"] = installed["pass"];
    CHECK(commit(release, remove, state)["result"]["active"] == false && !activeShaderPass());
    CHECK(commit(release, remove, state)["error"]["code"] == -32004);
    Snapshot changed = state;
    ++changed.worldEpoch;
    CHECK(commit(install, descriptor, changed)["error"]["code"] == -32004 && !activeShaderPass());
    CHECK(commit(install, descriptor, state).contains("result"));
    queue.pump(changed);
    CHECK(!activeShaderPass());
    state.paused = true;
    CHECK(rpc(check, query)["error"]["code"] == -32008);
    state.paused = false;
    state.editable = false;
    CHECK(rpc(install, descriptor)["error"]["code"] == -32008);
    state.editable = true;
    setShaderRenderer(ShaderBackend::Vulkan, prepare);
    CHECK(rpc(install, descriptor)["error"]["code"] == -32602);
    descriptor["backend"] = "vulkan";
    CHECK(commit(install, descriptor, state)["result"]["backend"] == "vulkan");
    CHECK(activeShaderPass());
    connected = false;
    CHECK(rpc(install, descriptor)["error"]["code"] == -32009 && !activeShaderPass());
    connected = true;
    CHECK(commit(install, descriptor, state).contains("result") && activeShaderPass());
    CHECK(rpc("session.hello", hello).contains("result") && !activeShaderPass());
    CHECK(rpc(install, descriptor)["error"]["code"] == -32004);
    setShaderRenderer(ShaderBackend::Unavailable, nullptr);
    std::puts("Shader IPC, graph validation, publication, rollback and revocation passed.");
}
