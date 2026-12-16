#include "dev_rpc.h"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <future>
#include <limits>

using namespace slyforge::dev;
using Json = nlohmann::json;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "%d failed: %s\n", __LINE__, #test); return 1; } } while (0)

int main() {
    constexpr std::string_view token = "local-test-token";
    Snapshot state{true, std::numeric_limits<unsigned long long>::max(), 1234};
    state.record=4;
    state.worldEpoch=7;
    auto entities=std::make_shared<std::vector<Entity>>(257);
    auto& player=entities->front();
    player.activation=state.playerActivation=123;
    player.oid=24;
    player.controlled=true;
    player.matrix[12]=2.5f;
    state.playerPosition[2]=91;
    state.entities=entities;
    constexpr auto ping = R"({"jsonrpc":"2.0","id":0,"method":"runtime.ping"})";
    constexpr auto hello = R"({"jsonrpc":"2.0","id":1,"method":"session.hello","params":{"token":"local-test-token"}})";
    Session session(3000);
    bool& authenticated=session.authenticated;
    auto exchange = [&](std::string_view request) {
        return Json::parse(respond(request, token, session, state));
    };
    auto fails = [&](std::string_view request, int code, const Json& id = nullptr) {
        auto body = respond(request, token, session, state);
        const auto reply = Json::parse(body);
        return body.find(token) == body.npos && reply.size() == 3 && reply.at("jsonrpc") == "2.0" &&
               reply.at("id") == id && reply.at("error").at("code") == code;
    };
    CHECK(fails(ping, -32001, 0));
    CHECK(fails(R"({"jsonrpc":"2.0","id":0,"method":"session.hello","params":{"token":"local-test-tokEn"}})", -32001, 0));
    CHECK(fails(R"({"jsonrpc":"2.0","id":0,"method":"session.hello","params":{"token":true}})", -32602, 0));
    CHECK(fails(R"({"jsonrpc":"2.0","id":0,"method":"session.hello","params":{"token":"local-test-token","write":true}})", -32602, 0));
    auto empty = R"({"jsonrpc":"2.0","id":1,"method":"session.hello","params":{"token":""}})";
    CHECK(Json::parse(respond(empty, "", session, state)).contains("error"));

    // Duplicate names must be detected after decoding escaped keys, even inside params.
    CHECK(fails(R"({"jsonrpc":"2.0","id":0,"\u0069d":2,"method":"runtime.ping"})", -32700));
    CHECK(fails(R"({"jsonrpc":"2.0","id":1,"method":"session.hello","params":{"token":"bad","t\u006fken":"local-test-token"}})", -32700));
    CHECK(fails(std::string(hello) + "\n{}", -32700));
    CHECK(fails(std::string(hello) + std::string("\0ignored", 8), -32700));
    CHECK(fails(std::string("\xef\xbb\xbf") + hello, -32700));
    CHECK(fails(std::string(MaxFrame, ' ') + hello, -32700));
    CHECK(fails(std::string(5000, '[') + std::string(5000, ']'), -32700));
    CHECK(fails(R"({"deep":[[[[[[[{}]]]]]]]})", -32700));
    CHECK(fails(std::string("[") + ping + "]", -32600));
    std::string many = "[0";
    for (unsigned i = 0; i < 256; ++i) many += ",0";
    CHECK(fails(many + "]", -32700));
    CHECK(fails(R"({"method":"\ud800"})", -32700));
    CHECK(fails("{\"method\":\"\xc0\x80\"}", -32700));
    CHECK(fails(R"({"jsonrpc":"2.0","id":1e999,"method":"runtime.ping"})", -32700));
    CHECK(fails("[]", -32600));
    CHECK(fails(R"({"jsonrpc":"2.0","method":"runtime.ping"})", -32600));
    CHECK(fails(R"({"jsonrpc":"2.0","id":0,"method":"runtime.ping","extra":0})", -32600));
    for (auto id : {"-1", "2147483648", "18446744073709551615", "null", "true", "\"1\"", "1.5", "1.0", "1e1"})
        CHECK(fails(std::string(R"({"jsonrpc":"2.0","method":"runtime.ping","id":)") + id + "}", -32600));
    CHECK(!authenticated);

    CHECK(exchange(hello).at("result").at("authenticated") == true);
    CHECK(authenticated);
    CHECK(exchange(std::string(MaxFrame - std::string_view(ping).size(), ' ') + ping).at("result").at("pong") == true);
    const auto version = exchange(R"({"jsonrpc":"2.0","method":"runtime.getVersion","id":2147483647,"params":{}})");
    CHECK(version.at("id") == 2147483647 && version.at("result").at("protocol") == 2);
    const auto caps = exchange(R"({"jsonrpc":"2.0","method":"runtime.getCapabilities","id":3})").at("result");
    CHECK(caps.at("read") == true && caps.at("write") == false && caps.at("maxFrame") == MaxFrame);
    CHECK(caps.at("methods").size() == 9);
    for (const auto& method : caps.at("methods")) {
        if (method=="world.listEntities" || method=="player.getState" || method=="camera.getState" ||
            method=="entity.getTransform") continue;
        Json q{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}};
        CHECK(exchange(q.dump()).contains("result"));
    }
    const auto snapshot = exchange(R"({"jsonrpc":"2.0","id":4,"method":"engine.getState"})").at("result");
    CHECK(snapshot.at("inWorld") == true && snapshot.at("frame") == state.frame && snapshot.at("worldSerial") == 1234);
    CHECK(fails(R"({"jsonrpc":"2.0","id":5,"method":"local-test-token"})", -32601, 5));
    CHECK(fails(R"({"jsonrpc":"2.0","id":6,"method":"engine.getState","params":[]})", -32602, 6));
    CHECK(fails(R"({"jsonrpc":"2.0","id":7,"method":"runtime.ping","params":{"write":true}})", -32602, 7));
    auto query=[](const char* method,Json params=Json::object()) {
        return Json{{"id",3},{"jsonrpc","2.0"},{"method",method},{"params",params}}.dump();
    };
    auto pin=query("world.getCurrent");
    auto world=exchange(pin).at("result");
    CHECK(world.at("count")==257 && world.at("world").get<std::string>().size()==16);
    Json ref{{"world",world.at("world")}};
    Json page=ref;
    page["cursor"]=0;
    page["count"]=256;
    auto first=exchange(query("world.listEntities",page)).at("result");
    CHECK(first.at("entities").size()==256 && first.at("next")==256);
    auto actor=query("player.getState",ref);
    auto controlled=exchange(actor).at("result");
    CHECK(controlled.at("entity")==first["entities"][0]["entity"] && controlled["position"][2]==91);
    CHECK(exchange(query("camera.getState",ref)).at("result").at("available")==false);
    auto transform=query("entity.getTransform",{{"entity",controlled.at("entity")}});
    CHECK(exchange(transform).at("result").at("matrix")[12]==2.5);
    CHECK(fails(query("entity.getTransform",{{"entity",world.at("world")}}),-32004,3));
    CHECK(fails(query("player.getState",{{"world",controlled.at("entity")}}),-32004,3));
    CHECK(fails(query("player.getState",{{"world","zzzzzzzzzzzzzzzz"}}),-32602,3));
    state.entities=std::make_shared<const std::vector<Entity>>();
    state.playerPosition[2]=48;
    page["cursor"]=256;
    auto last=exchange(query("world.listEntities",page)).at("result");
    CHECK(last["next"].is_null() && last["entities"].size()==1 && exchange(actor)["result"]["position"][2]==91);
    for (Json bad : {Json(-1),Json(0),Json(257),Json(UINT64_MAX),Json("1"),Json(1.0)}) {
        page["count"]=bad;
        CHECK(fails(query("world.listEntities",page),-32602,3));
    }
    page["count"]=1;
    page["cursor"]=UINT64_MAX;
    CHECK(fails(query("world.listEntities",page),-32602,3));
    CHECK(exchange(pin)["result"]["count"]==0 && fails(actor,-32004,3) && fails(transform,-32004,3));
    auto latest=[&]() {return query("player.getState",{{"world",exchange(pin)["result"]["world"]}});};
    auto ref2=latest();
    CHECK(exchange(ref2).at("result").at("entity").is_null());
    ++state.worldEpoch;
    CHECK(fails(ref2,-32004,3));
    ref2=latest();
    ++state.worldSerial;
    CHECK(fails(ref2,-32004,3));
    ref2=latest();
    CHECK(exchange(hello)["result"]["authenticated"]==true && fails(ref2,-32004,3));
    ref2=latest();
    state.inWorld=false;
    CHECK(fails(ref2,-32004,3) && fails(pin,-32005,3));
    state.inWorld=true;
    // The next world can reuse the same OID, CID, activation and slot. Only
    // the new pin may expose the transform, even if the serial was reused.
    {
        auto saved = state;
        state.entities = entities;
        auto current = exchange(latest()).at("result").at("entity");
        CHECK(!current.is_null());
        for (int step = 0; step < 2; ++step) {
            const auto prior = query("entity.getTransform", {{"entity", current}});
            CHECK(exchange(prior).at("result").at("matrix")[12] == (step ? 14.0 : 2.5));
            auto replacement = std::make_shared<std::vector<Entity>>(*state.entities);
            replacement->front().matrix[12] = step ? -3.f : 14.f;
            state.entities = replacement;
            if (step == 0) ++state.worldEpoch;
            else ++state.worldSerial;
            CHECK(fails(prior, -32004, 3));
            const auto fresh = exchange(latest()).at("result").at("entity");
            CHECK(!fresh.is_null() && fresh != current && fails(prior, -32004, 3));
            const auto read = query("entity.getTransform", {{"entity", fresh}});
            CHECK(exchange(read).at("result").at("matrix")[12] == (step ? -3.0 : 14.0));
            current = fresh;
        }
        session.release();
        state = saved;
        std::puts("Reused object IDs rejected across epoch and serial changes, fresh transforms verified");
    }
    const auto sample = query("runtime.getProfile",ref);
    CHECK(fails(sample,-32007,3));
    CHECK(fails(query("session.hello",{{"token",token},{"profile",false}}),-32602,3));
    CHECK(fails(query("session.hello",{{"token",token},{"profile",1}}),-32602,3));
    CHECK(fails(query("session.hello",{{"token",token},{"profile",true},{"events",true}}),-32602,3));
    CHECK(fails(sample,-32001,3));
    CHECK(exchange(query("session.hello",{{"token",token},{"profile",true}})).contains("result"));
    CHECK(exchange(query("runtime.getCapabilities"))["result"]["methods"].back()=="runtime.getProfile");
    CHECK(fails(sample,-32004,3));
    CHECK(fails(query("runtime.getProfile",{{"world",exchange(pin)["result"]["world"]}}),-32005,3));
    auto profileData = std::make_shared<Profile>();
    profileData->total = {102,100,322,277,0};
    profileData->mods.push_back({"example","hud",false,{20,129,0,1,322,277},0,"hostCallLimit"});
    state.profile = std::move(profileData);
    auto id = exchange(pin)["result"]["world"];
    auto readProfile = query("runtime.getProfile",{{"world",id}});
    state.profile.reset();
    const auto profile = exchange(readProfile)["result"];
    CHECK(profile.size()==10 && profile["ticks"]==100 && profile["frame"]==102);
    CHECK(profile["mods"][0]["reason"]=="hostCallLimit" && profile["mods"][0]["hostCalls"]==129);
    CHECK(profile["budgetNs"]==2000000 && profile["hostCallLimit"]==128 && profile["serviceCallLimit"]==8);
    CHECK(fails(query("runtime.getProfile",{{"world",id},{"write",true}}),-32602,3));
    ++state.worldEpoch;
    CHECK(fails(readProfile,-32004,3));
    CHECK(exchange(hello).contains("result") && fails(readProfile,-32007,3));
    CHECK(exchange(query("session.hello",{{"token",token},{"profile",true}})).contains("result"));
    auto multiple = std::make_shared<Profile>();
    multiple->total.frame = 200;
    for (unsigned i = 0; i < 257; ++i)
        multiple->mods.push_back({"mod-"+std::to_string(i),"hud",true,{},0,""});
    state.profile = multiple;
    auto worldId = exchange(pin)["result"]["world"];
    state.profile.reset();
    auto requestPage = [&](unsigned cursor, unsigned count=ProfilePage) {
        return query("runtime.getProfile",{{"world",worldId},{"cursor",cursor},{"count",count}});
    };
    const auto firstPage = exchange(query("runtime.getProfile",{{"world",worldId}}))["result"];
    CHECK(firstPage["mods"].size()==128 && firstPage["total"]==257 && firstPage["next"]==128);
    CHECK(fails(requestPage(1),-32602,3) && fails(requestPage(384),-32602,3));
    CHECK(fails(requestPage(128,9999),-32602,3) && fails(requestPage(0),-32602,3));
    const auto nextPage = exchange(requestPage(128))["result"];
    CHECK(nextPage["mods"][0]["modId"]=="mod-128" && nextPage["next"]==256 && nextPage["frame"]==200);
    const auto lastPage = exchange(requestPage(256))["result"];
    CHECK(lastPage["mods"].size()==1 && lastPage["next"]==257 && lastPage["total"]==257);
    auto over = std::make_shared<Profile>();
    over->mods.resize((MaxSessionRequests-6)*ProfilePage + 1);
    state.profile = std::move(over);
    worldId = exchange(pin)["result"]["world"];
    CHECK(fails(query("runtime.getProfile",{{"world",worldId}}),-32010,3));
    state.profile.reset();
    CHECK(exchange(hello).contains("result"));
    session.next=UINT64_MAX;
    CHECK(fails(pin,-32006,3));
    CHECK(fails(empty, -32001, 1));
    CHECK(!authenticated && fails(ping, -32001, 0));

    // The edit grant belongs to the server, not to hello or the snapshot.
    state.editable = state.camera.valid = true;
    CHECK(exchange(hello)["result"]["authenticated"]==true);
    CHECK(fails(query("camera.preview",ref),-32007,3));
    CHECK(fails(query("camera.reset",ref),-32007,3));
    using namespace std::chrono_literals;
    CameraQueue queue;
    Snapshot live = state;
    std::vector<float> calls;
    bool available = true;
    auto apply = [&](float fov) { calls.push_back(fov); return available; };
    auto pump = [&] { queue.pump(live, apply); };
    unsigned probes{};
    CameraQueue dropping([&] { return ++probes == 1; });
    CHECK(dropping.submit(state, 60.f, 1s)==-32009 && probes==2);
    dropping.pump(live, apply);
    CHECK(calls.empty());
    {
        Session editor(7000, &queue);
        auto ask = [&](const std::string& msg) { return Json::parse(respond(msg, token, editor, state)); };
        auto run = [&](std::string msg) {
            auto reply = std::async(std::launch::async, [&] { return ask(msg); });
            while (reply.wait_for(1ms) != std::future_status::ready) pump();
            return reply.get();
        };
        CHECK(ask(query("camera.preview",ref))["error"]["code"]==-32001);
        CHECK(ask(hello)["result"]["authenticated"]==true);
        CHECK(ask(query("runtime.getVersion"))["result"]["protocol"]==3);
        const auto granted=ask(query("runtime.getCapabilities"))["result"];
        CHECK(granted["write"]==true && granted["methods"].size()==11);
        Json target{{"world",ask(pin)["result"]["world"]}};
        auto preview = [&](Json degrees) {
            return query("camera.preview", {{"world",target["world"]},{"fovY",degrees}});
        };
        auto reset = [&] { return query("camera.reset", target); };
        for (Json bad : {Json("60"),Json(false),Json(nullptr),Json(19.9999999),Json(110.0000001)})
            CHECK(ask(preview(bad))["error"]["code"]==-32602);
        CHECK(ask(query("camera.preview",target))["error"]["code"]==-32602);
        CHECK(ask(query("camera.reset",{{"world",target["world"]},{"fovY",0}}))["error"]["code"]==-32602);
        CHECK(run(reset())["error"]["code"]==-32008);
        state.paused = true;
        CHECK(ask(preview(55))["error"]["code"]==-32008);
        state.paused = false;
        live.editable = false;
        CHECK(run(preview(55))["error"]["code"]==-32008);
        live.editable = true;
        live.paused = true;
        CHECK(run(preview(55))["error"]["code"]==-32008);
        live.paused = false;
        ++live.worldEpoch;
        CHECK(run(preview(55))["error"]["code"]==-32004);
        live = state;
        ++live.worldSerial;
        CHECK(run(preview(55))["error"]["code"]==-32004);
        live = state;
        CHECK(Json::parse(respond(preview(55),token,editor,state,0ms))["error"]["code"]==-32009);
        pump();
        CHECK(calls.empty());
        available = false;
        CHECK(run(preview(65))["error"]["code"]==-32008);
        available = true;
        CHECK(run(reset())["error"]["code"]==-32008 && calls.size()==1);
        const auto applied=run(preview(20))["result"];
        CHECK(applied["active"]==true && applied["fovY"]==20 && calls.back()==20);
        const auto staleReset=reset();
        target["world"]=ask(pin)["result"]["world"];
        CHECK(ask(staleReset)["error"]["code"]==-32004);
        CHECK(run(preview(110))["result"]["fovY"]==110 && calls.back()==110);
        const auto released=run(reset())["result"];
        CHECK(released["active"]==false && released["fovY"].is_null() && calls.back()==0);
        CHECK(calls.size()==4);
        CHECK(run(preview(60.5))["result"]["active"]==true);
        ++live.worldEpoch;
        pump();
        CHECK(calls.back()==0 && calls.size()==6);
        live = state;
        CHECK(run(preview(60))["result"]["active"]==true);
        CHECK(ask(hello)["result"]["authenticated"]==true);
        pump();
        CHECK(calls.back()==0 && calls.size()==8);
        target["world"]=ask(pin)["result"]["world"];
        CHECK(run(preview(80))["result"]["active"]==true && calls.back()==80);
    }
    pump();
    pump();
    CHECK(calls.back()==0 && calls.size()==10);
    CHECK(fails(query("package.reload",ref),-32007,3));
    const std::string digest(64,'A'), stage(32,'b');
    int swaps=0, reads=0;
    ReloadQueue::Loader loader = [&](const std::string& id, const std::string& hash, const std::string& tag)
        -> ReloadQueue::Candidate {
        ++reads;
        if (hash!=digest || tag!=stage) throw "unapproved";
        if (id=="changed") return {{},ReloadStatus::RestartRequired};
        return {{1,2,3}};
    };
    ReloadQueue reload(loader);
    Session client(9000,nullptr,&reload);
    auto applyCode = [&](ReloadQueue::Candidate batch) {
        ++swaps;
        return !batch.assets && batch.code==ReloadQueue::Bytes{1,2,3} ? ReloadStatus::Applied : ReloadStatus::Rejected;
    };
    live = state;
    live.frame = 1342;
    auto request = [&](std::string msg) { return Json::parse(respond(msg,token,client,state)); };
    CHECK(request(query("package.reload",ref))["error"]["code"]==-32001);
    CHECK(request(hello)["result"]["authenticated"]==true);
    CHECK(request(query("runtime.getVersion"))["result"]["protocol"]==4);
    auto reloadCaps=request(query("runtime.getCapabilities"))["result"];
    CHECK(reloadCaps["write"]==true && reloadCaps["methods"].size()==10 && reloadCaps["methods"].back()=="package.reload");
    CHECK(request(query("camera.reset",ref))["error"]["code"]==-32007);
    Json data{{"world",request(pin)["result"]["world"]},{"modId","a"},{"stage",stage},{"digest",digest}};
    auto cmd = [&] { return query("package.reload",data); };
    auto swap = [&] {
        auto msg = cmd();
        auto reply = std::async(std::launch::async,[&] { return request(msg); });
        while (reply.wait_for(1ms)!=std::future_status::ready) reload.pump(live,applyCode);
        return reply.get();
    };
    data["path"]="unsupported";
    CHECK(request(cmd())["error"]["code"]==-32602);
    data.erase("path");
    data["stage"]="../"+std::string(29,'b');
    CHECK(request(cmd())["error"]["code"]==-32602);
    data["stage"]=stage;
    data["digest"]=std::string(64,'a');
    CHECK(request(cmd())["error"]["code"]==-32602 && reads==0);
    data["digest"]=std::string(64,'B');
    CHECK(swap()["result"]["status"]=="rejected");
    CHECK(request(cmd())["error"]["code"]==-32004);
    data["world"]=request(pin)["result"]["world"];
    data["digest"]=digest;
    data["modId"]="changed";
    CHECK(swap()["result"]["status"]=="restartRequired");
    data["world"]=request(pin)["result"]["world"];
    data["modId"]="a";
    live.paused=true;
    CHECK(swap()["error"]["code"]==-32008);
    live.paused=false;
    ++live.worldEpoch;
    CHECK(swap()["error"]["code"]==-32004);
    --live.worldEpoch;
    CHECK(Json::parse(respond(cmd(),token,client,state,0ms))["error"]["code"]==-32009);
    probes=0;
    ReloadQueue disconnected(loader,[&]{ return ++probes==1; });
    CHECK(disconnected.submit(state,"a",digest,stage,1s).error==-32009);
    disconnected.pump(live,applyCode);
    CHECK(swaps==0);
    for (int n=0;n<32;++n) {
        data["world"]=request(pin)["result"]["world"];
        auto result = swap()["result"];
        CHECK(result["applied"]==true && result["status"]=="applied" && result["digest"]==digest && result["frame"]==1342);
    }
    CHECK(swaps==32);

    History history;
    Session observer(10000,nullptr,nullptr,&history,711);
    auto monitor = [&](const std::string& msg) { return Json::parse(respond(msg,token,observer,live)); };
    const auto optIn = query("session.hello",{{"token",token},{"events",true}});
    const auto subscribe = query("events.subscribe",{{"topic","lifecycle"}});
    CHECK(monitor(subscribe)["error"]["code"]==-32001);
    CHECK(monitor(hello)["result"]["authenticated"]==true);
    CHECK(monitor(subscribe)["error"]["code"]==-32007);
    CHECK(monitor(query("session.hello",{{"token",token},{"events",1}}))["error"]["code"]==-32602);
    CHECK(monitor(optIn)["result"]["authenticated"]==true);
    auto grants = monitor(query("runtime.getCapabilities"))["result"];
    CHECK(grants["methods"].size()==12 && grants["write"]==false);
    CHECK(monitor(query("events.subscribe",{{"topic","all"}}))["error"]["code"]==-32602);
    auto sub = monitor(subscribe)["result"];
    CHECK(sub["stream"]=="00000000000002c7" && sub["subscription"]!="0000000000000000");
    CHECK(monitor(subscribe)["error"]["code"]==-32006);
    auto poll = [&](Json cursor, Json limit) {
        return monitor(query("events.poll",{{"subscription",sub["subscription"]},{"cursor",cursor},{"count",limit}}));
    };
    CHECK(poll(0,16)["result"]["events"].empty());
    for (Json bad : {Json(-1),Json("0"),Json(0.5),Json(nullptr),Json(1u)})
        CHECK(poll(bad,1)["error"]["code"]==-32602);
    for (Json bad : {Json(0),Json(17),Json(1.0),Json(false),Json(UINT64_MAX)})
        CHECK(poll(0,bad)["error"]["code"]==-32602);
    live.frame=1;
    CHECK(history.observe(live));
    history.started("one");
    CHECK(!history.observe(live));
    live.paused=true;
    ++live.frame;
    CHECK(!history.observe(live));
    live.paused=false;
    ++live.frame;
    CHECK(!history.observe(live));
    history.stopped("one",false);
    history.unload();
    history.unload();
    auto records=poll(0,16)["result"];
    CHECK(records["events"].size()==6 && records["next"]==6 && records["more"]==false && records["dropped"]==0);
    int index=0;
    for (auto name : {"world.loaded","mod.started","world.paused","world.resumed","mod.failed","world.unloaded"})
        CHECK(records["events"][index++]["kind"]==name);
    CHECK(history.observe(live));
    for (unsigned i=0;i<70;++i) history.reloaded("two",ReloadStatus::Applied);
    auto gap=poll(6,16)["result"];
    CHECK(gap["dropped"]==7 && gap["more"]==true && gap["next"]==29);
    CHECK(gap["events"][0]["sequence"]==14 && gap["events"][0]["modId"]=="two");
    CHECK(gap["events"][0]["kind"]=="reload.applied");
    CHECK(poll(76,1)["result"]["more"]==false);
    CHECK(poll(77,1)["result"]["events"].empty());
    CHECK(monitor(query("events.unsubscribe",{{"subscription",sub["subscription"]}}))["result"]["unsubscribed"]==true);
    CHECK(poll(0,16)["error"]["code"]==-32004);
    sub=monitor(subscribe)["result"];
    CHECK(monitor(optIn)["result"]["authenticated"]==true);
    CHECK(poll(0,16)["error"]["code"]==-32004);
    sub=monitor(subscribe)["result"];
    CHECK(monitor(hello)["result"]["authenticated"]==true);
    CHECK(poll(0,16)["error"]["code"]==-32007);

    // Poll concurrently while a fast producer wraps the fixed ring.
    auto writer=std::async(std::launch::async,[&]{
        for (int i=0;i<10000;++i) history.reloaded("two",ReloadStatus::Rejected);
    });
    uint64_t cursor=77;
    do {
        auto batch=history.read(cursor,16);
        if (!batch) continue;
        cursor+=batch->dropped;
        for (unsigned i=0;i<batch->size;++i) {
            CHECK(batch->items[i]->sequence==++cursor);
            CHECK(batch->items[i]->modId=="two");
        }
        CHECK(batch->next==cursor);
    } while (writer.wait_for(0ms)!=std::future_status::ready);
    writer.get();
    const auto finalPage=history.read(10076,16);
    CHECK(finalPage && finalPage->size==1 && finalPage->next==10077);

    // Extension negotiation is explicit. Legacy hello and profiling retain
    // their previous method sets even on a developer-enabled runtime.
    Session ordinary(92);
    auto call = [&](Session& client, const char* method, Json args) {
        return Json::parse(respond(query(method,args),token,client,live));
    };
    CHECK(call(ordinary,"session.hello",{{"token",token}}).contains("result"));
    for (auto method: {"debug.attach","debug.step","profile.capture","shader.validate","shader.installPass","shader.releasePass"})
        CHECK(call(ordinary,method,{})["error"]["code"]==-32007);
    for (auto key: {"debug","capture","shader"})
        CHECK(call(ordinary,"session.hello",{{"token",token},{key,true}})["error"]["code"]==-32007);
    CHECK(call(ordinary,"session.hello",{{"token",token},{"debug",true},{"profile",true}})["error"]["code"]==-32602);

    FrameHistory timing;
    Session timed(10,nullptr,nullptr,nullptr,0,nullptr,&timing);
    CHECK(call(timed,"session.hello",{{"token",token},{"capture",true}}).contains("result"));
    live.inWorld=live.editable=true;
    live.paused=false;
    live.worldEpoch=8;
    live.worldSerial=7;
    auto sampledProfile = std::make_shared<Profile>();
    sampledProfile->mods.push_back({"probe","hud",true});
    live.profile=sampledProfile;
    for (auto bad: {Json(-1), Json(0), Json(121), Json(12.0), Json("10"), Json(UINT64_MAX)})
        CHECK(call(timed,"profile.capture",{{"frames",bad}})["error"]["code"]==-32602);
    CHECK(call(timed,"profile.capture",{{"frames",1}})["error"]["code"]==-32005);
    for (unsigned i=1;i<=200;++i) {
        sampledProfile->total={i+200,i,i*12u,12,i/20};
        sampledProfile->mods[0].work={i,i*3u,i,0,i*12u,12};
        timing.publish(live,i*40u,i*20u);
        timing.publish(live,i*40u+1,{}); // interpolation-only duplicate
    }
    auto captured=call(timed,"profile.capture",{{"frames",120}});
    CHECK(captured.dump().size()<=MaxFrame);
    auto& rows=captured["result"]["frames"];
    CHECK(rows.size()==120 && rows.front()["tick"]==81 && rows.back()["frame"]==400);
    CHECK(rows.back()["guestNs"]==12 && rows.back()["threadCpuNs"]==20 && rows.back()["wallNs"]==40);
    CHECK(rows.back()["hostCalls"]==3 && rows.back()["callbacks"]==1 && rows.back()["overruns"]==1);
    CHECK(captured["result"]["gpuNs"].is_null());
    sampledProfile->total.ticks+=2;
    timing.publish(live,9999,{});
    CHECK(timing.read(live,1).empty());
    ++sampledProfile->total.ticks;
    timing.publish(live,10000,{});
    CHECK(call(timed,"profile.capture",{{"frames",1}})["result"]["frames"][0]["threadCpuNs"].is_null());
    ++live.worldEpoch;
    CHECK(timing.read(live,1).empty());

    // No interpreter or transport waits in an import. Attach only to an
    // observed symbol, reject malformed watches, expire on world changes.
    DebugControl debug("probe");
    debug.pump(live);
    CHECK(debug.accepts("probe",{1,1,live.worldEpoch}) && !debug.accepts("foreign",{1,2,live.worldEpoch}));
    sly::debug::Sample point{{"main.cpp","sly_mod_update",12,0},1,{{"score",sly::debug::I32,17}}};
    unsigned suspend{};
    auto hit=[&] { return debug.checkpoint(&point,sizeof point,&suspend,sizeof suspend,1); };
    point.location.source[0]='/';
    CHECK(hit()==slyforge::Status::Invalid);
    point.location.source[0]='m';
    point.location.source[48]='X';
    CHECK(hit()==slyforge::Status::Invalid);
    point.location.source[48]=0;
    point.count=9;
    CHECK(hit()==slyforge::Status::Invalid);
    point.count=1;
    point.watches[0].type=sly::debug::F32;
    point.watches[0].bits=0x7f800000u;
    CHECK(hit()==slyforge::Status::Invalid);
    point.watches[0].bits=0;
    CHECK(hit()==slyforge::Status::Ok && !suspend);
    Session controlledSession(160,nullptr,nullptr,nullptr,0,&debug);
    auto exchangeDebug = [&](const char* method,Json params) {
        auto worker=std::async(std::launch::async,[&] { return call(controlledSession,method,params); });
        while (worker.wait_for(1ms)!=std::future_status::ready) {
            debug.pump(live);
            if (!debug.paused()) {
                hit();
                debug.returned(true,1);
            }
        }
        return worker.get();
    };
    CHECK(exchangeDebug("session.hello",{{"token",token},{"debug",true}}).contains("result"));
    auto sessionKey=exchangeDebug("debug.attach",{{"instance","probe"}})["result"]["session"];
    CHECK(sessionKey.is_string());
    CHECK(exchangeDebug("debug.pause",{{"session",sessionKey}})["result"]["reason"]=="pause");
    CHECK(debug.paused());
    ++live.worldEpoch;
    debug.pump(live);
    CHECK(!debug.paused());
    CHECK(exchangeDebug("debug.inspect",{{"session",sessionKey},{"frame",0}})["error"]["code"]==-32004);
    CHECK(debug.submit(live,{DebugControl::Action::Attach,42},0ms).error==-32009);
    debug.pump(live);
    CHECK(!debug.paused());
    std::puts("Cooperative debug grants, malformed watches, world expiry, timeout and 120-tick capture passed");
    return 0;
}
