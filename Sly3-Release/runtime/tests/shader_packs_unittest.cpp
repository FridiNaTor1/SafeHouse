// Standalone policy and archive regression tests. No guest code is executed.
// Optional arguments are extracted main.wasm files from known test packages.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../../../platform/shader_packs.h"
#include "../../guest_package.h"
#include "../../shader_menu.h"
#include <chrono>
#include <cstdio>

namespace {
using namespace slyforge;
using namespace slyforge::packs;
using Bytes = std::vector<uint8_t>;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(std::to_string(__LINE__) + ": " #expr); } while (0)

template<class Fn>
std::string rejection(Fn test) {
    try { test(); }
    catch (const std::exception& e) { return e.what(); }
    throw std::runtime_error("Expected rejection");
}

void uleb(Bytes& dest, size_t value) {
    do {
        dest.push_back(uint8_t((value & 127) | (value > 127 ? 128 : 0)));
        value >>= 7;
    } while (value);
}
void append(Bytes& dest, std::string_view text) {
    uleb(dest,text.size());
    dest.insert(dest.end(),text.begin(),text.end());
}
void add(Bytes& module, uint8_t id, const Bytes& data) {
    module.push_back(id);
    uleb(module,data.size());
    module.insert(module.end(),data.begin(),data.end());
}
Bytes fixture(std::string_view json, std::string_view name=preflight::shaderV1Name, bool duplicate=false) {
    // HUD module with the three required lifecycle signatures, a private
    // bounded memory and one v1 custom section.
    Bytes module{0,97,115,109,1,0,0,0};
    add(module,1,{3,0x60,0,1,0x7f,0x60,1,0x7d,0,0x60,0,0});
    add(module,3,{3,0,1,2});
    add(module,5,{1,1,1,1});
    Bytes exports{4};
    append(exports,"memory");
    exports.insert(exports.end(),{2,0});
    uint8_t index=0;
    for (auto key:{"sly_mod_init","sly_mod_update","sly_mod_shutdown"}) {
        append(exports,key);
        exports.insert(exports.end(),{0,index++});
    }
    add(module,7,exports);
    add(module,10,{3,4,0,0x41,0,11,2,0,11,2,0,11});
    Bytes payload;
    append(payload,name);
    payload.insert(payload.end(),json.begin(),json.end());
    add(module,0,payload);
    if (duplicate) add(module,0,payload);
    return module;
}

constexpr auto fragment="vec3 sfShade(vec3 rgb, vec2 uv){return rgb;}";
std::string pack(std::string_view common="") {
    return Json{{"studio-look",{{"common.glsl",std::string(common)},{"screen.vert",stockVertex},
                                {"post.frag",fragment}}}}.dump();
}

void checkTitlesAndWatch() {
    Browser ui;
    auto& lib=ui.library;
    const auto wasm=fixture(pack());
    lib.stock=embedded(wasm.data(),wasm.size());
    lib.ids={"studio-look","night"};
    ui.requested={"studio-look",true,1,80,90};
    ui.active=ui.requested.id;
    const auto saved=ui.requested;
    CHECK(lib.displayTitle("studio-look",2)=="Studio Look v2");
    for (const auto* name:{"Cinematic v2","Luna Notte v2","Studio Look v2"}) {
        lib.manifestName=name;
        CHECK(lib.displayTitle("studio-look")==name);
        CHECK(lib.displayTitle("studio-look",2)==name);
        CHECK(lib.displayTitle("night")=="Night");
        CHECK(!ui.canWatch() && !ui.watching() && ui.requested==saved);
    }
    lib.manifestName="  Luna Notte  ";
    CHECK(lib.displayTitle("studio-look",1)=="Luna Notte v1");
    lib.manifestName="Moon & Mist";
    CHECK(lib.displayTitle("studio-look")=="Moon & Mist");
    for (const auto& name:std::vector<std::string>{"","  ","hidden##id","bad\nname","bad\x7f",
                                                 std::string("a\0b",3),std::string(65,'A')}) {
        lib.manifestName=name;
        CHECK(lib.displayTitle("studio-look")=="Studio Look");
    }
    lib.manifestName="Cinematic v2";
    lib.stock.emplace("extra",Sources{});
    CHECK(lib.displayTitle("studio-look")=="Studio Look");
    CHECK(lib.displayTitle("extra")=="Extra");
    lib.stock.erase("extra");
    CHECK(!lib.canWatch("") && !lib.canWatch("absent") && lib.canWatch("night"));
    ui.select("night",ui.requested.watch);
    CHECK(!ui.watching()); // The embedded look is still active until a successful swap.
    ui.active=ui.requested.id;
    CHECK(ui.canWatch() && ui.watching());
    ui.select("",ui.requested.watch);
    ui.active.clear();
    CHECK(!ui.canWatch() && !ui.watching() && ui.requested.watch);
    ui.select("night",ui.requested.watch);
    ui.active=ui.requested.id;
    CHECK(ui.watching());
    ui.select("night",false);
    CHECK(ui.canWatch() && !ui.watching());
    lib.resources=true;
    CHECK(!ui.canWatch() && lib.displayTitle("studio-look")=="Studio Look");
}

void checkSizes() {
    std::string error;
    preflight::Imports info;
    // 65536 is the last writable payload. The next 19 bytes are legacy v1
    // reads only, through the old 65536-JSON-byte boundary. No v2 extension.
    for (size_t size : {65535,65536,65537,65555,65556}) {
        auto json=pack();
        json.resize(size-19,' ');
        auto wasm=fixture(json);
        bool ok=size<=65555;
        CHECK(ValidateGuest(wasm.data(),wasm.size(),error,info)==ok);
        CHECK(info.legacyShaderSize==(ok && size>65536));
        if (ok) CHECK(embedded(wasm.data(),wasm.size()).at("studio-look").fragment==fragment);
        else rejection([&]{ embedded(wasm.data(),wasm.size()); });
    }
    for (const auto& bytes : {fixture(pack(),"slyforge.shaders.3"),
                              fixture(pack(),preflight::shaderV1Name,true),fixture("")}) {
        CHECK(!ValidateGuest(bytes.data(),bytes.size(),error));
        rejection([&]{ embedded(bytes.data(),bytes.size()); });
    }
    auto invalid=fixture(pack());
    invalid[1]=0;
    rejection([&]{ embedded(invalid.data(),invalid.size()); });
    auto duplicate=pack();
    duplicate.insert(duplicate.find("\"common.glsl\""),"\"common.glsl\":\"duplicate\",");
    for (const auto& doc : {duplicate, pack()+'\0',pack(std::string(16385,' ')),pack(std::string("//\0",3))}) {
        auto bytes=fixture(doc);
        rejection([&]{ embedded(bytes.data(),bytes.size()); });
    }
}

void checkPipeline() {
    std::string error;
    preflight::Imports info;
    constexpr auto v2=preflight::shaderV2Name;
    auto doc=Json::parse(pack());
    const std::string validPipeline=R"({"version":2,"technique":"screen","passes":["look","lights","bloom"],"params":{"radius":4}})";
    doc["studio-look"]["pipeline.json"]=validPipeline;
    auto json=doc.dump();
    for (size_t size : {65535,65536,65537}) {
        json.resize(size-19,' ');
        auto wasm=fixture(json,v2);
        const bool ok=size<=65536;
        CHECK(ValidateGuest(wasm.data(),wasm.size(),error,info)==ok);
        CHECK(info.shaderPipeline==ok && !info.legacyShaderSize);
        if (ok) CHECK(embedded(wasm.data(),wasm.size()).at("studio-look").pipeline==validPipeline);
        else rejection([&]{ embedded(wasm.data(),wasm.size()); });
    }
    auto mixed=fixture(pack());
    Bytes second;
    append(second,v2);
    auto text=doc.dump();
    second.insert(second.end(),text.begin(),text.end());
    add(mixed,0,second);
    for (const auto& bytes : {mixed,fixture(text,v2,true)}) {
        CHECK(!ValidateGuest(bytes.data(),bytes.size(),error));
        rejection([&]{ embedded(bytes.data(),bytes.size()); });
    }
    for (const auto& bytes : {fixture(text),fixture(pack(),v2)})
        rejection([&]{ embedded(bytes.data(),bytes.size()); });
    for (auto file : {"screen.vert","common.glsl","post.frag"}) {
        auto raw=doc;
        // Even a graph that skips the editable look must not carry raw host resources.
        raw["studio-look"]["pipeline.json"]=R"({"version":2,"technique":"raster","passes":["bloom"],"params":{}})";
        raw["studio-look"][file]="void f(){float x=caneLightData.x;}";
        auto bytes=fixture(raw.dump(),v2);
        auto why=rejection([&]{ embedded(bytes.data(),bytes.size()); });
        CHECK(why.starts_with(std::string(file)+":1:") && why.find("host resource")!=std::string::npos);
    }
    for (const char* invalid : {
        "", "{}", "null",
        R"({"version":2.0,"technique":"screen","passes":["look"],"params":{}})",
        R"({"version":2,"version":2,"technique":"screen","passes":["look"],"params":{}})",
        R"({"version":2,"technique":"screen","passes":["look","look"],"params":{}})",
        R"({"version":2,"technique":"screen","passes":["bloom","look"],"params":{}})",
        R"({"version":2,"technique":"screen","passes":["lights"],"params":{"radius":13}})",
        R"({"version":2,"technique":"screen","passes":["lights"],"params":{"amount":null}})",
        R"({"version":2,"technique":"screen","passes":["lights"],"params":{},"inputs":[]})"}) {
        doc["studio-look"]["pipeline.json"]=invalid;
        auto bytes=fixture(doc.dump(),v2);
        // JSON is validated by the launcher and renderer, not the ABI pass.
        CHECK(ValidateGuest(bytes.data(),bytes.size(),error,info) && info.shaderPipeline);
        rejection([&]{ embedded(bytes.data(),bytes.size()); });
    }
}

#ifndef __SWITCH__
// Exercise the exact staged-library reader used before launcher approval.
// The temporary fixture is unrelated to any active game or Mods directory.
void checkStaged() {
    auto tag=std::chrono::steady_clock::now().time_since_epoch().count();
    auto dir=fs::canonical(fs::temp_directory_path()) / ("slyforge-packs-"+std::to_string(tag));
    CHECK(fs::create_directory(dir));
    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            std::error_code ec;
            for (auto file:{"binaries/main.wasm","binaries","mod.json","screen.vert","common.glsl","post.frag","pipeline.json"})
                fs::remove(dir/file,ec);
            fs::remove(dir,ec);
        }
    } cleanup{dir};
    CHECK(fs::create_directory(dir/"binaries"));
    auto save=[&](const char* name,std::string_view value) {
        std::ofstream file(dir/name,std::ios::binary);
        CHECK(file.write(value.data(),std::streamsize(value.size())));
    };
    auto doc=Json::parse(pack());
    const std::string graph=R"({"version":2,"technique":"raster","passes":["bloom"],"params":{}})";
    auto meta=Json::parse(R"({"game":"sly3","format":"safehouse-mod","format_version":3,"id":"shader-engine",
        "runtime":{"abi":"0.1","entrypoint":"binaries/main.wasm"},"permissions":["runtime.basic","hud.write","world.read"]})");
    auto accepts=[&](const std::string& pipeline) {
        doc["studio-look"]["pipeline.json"]=pipeline;
        auto wasm=fixture(doc.dump(),preflight::shaderV2Name);
        save("mod.json",meta.dump());
        save("binaries/main.wasm",std::string_view(reinterpret_cast<const char*>(wasm.data()),wasm.size()));
        Bytes module, manifest;
        bool world=false;
        std::string error;
        const bool ok=ReadStagedGuest(dir,module,error,nullptr,nullptr,&world,&manifest);
        CHECK(ok ? world && module==wasm : module.empty() && !world);
        return ok;
    };
    CHECK(accepts(graph));
    CHECK(!accepts(R"({"version":2,"technique":"screen","passes":["lights"],"params":{"radius":999}})"));
    CHECK(!accepts(""));
    meta["id"]="different-engine";
    CHECK(!accepts(graph));
    meta["id"]="shader-engine";
    meta["permissions"]=Json::array({"runtime.basic","hud.write"});
    CHECK(!accepts(graph));

    save("post.frag",fragment);
    CHECK(loadSources(dir).pipeline.empty());
    rejection([&]{ loadSources(dir,true); });
    save("screen.vert",stockVertex);
    save("common.glsl","");
    save("pipeline.json","\xef\xbb\xbf"+graph);
    CHECK(loadSources(dir,true).pipeline==graph);
    save("pipeline.json","");
    rejection([&]{ loadSources(dir); });
    save("pipeline.json","{}");
    rejection([&]{ loadSources(dir); });
}
#endif

void checkSources() {
    std::string bom="\xef\xbb\xbf";
    std::string exact=bom+"// \xf0\x9f\x8c\x99 \xc3\xa9\n";
    exact.resize(maxSourceBytes,' ');
    CHECK(!source(exact).empty());
    auto wasm=fixture(pack(exact));
    CHECK(embedded(wasm.data(),wasm.size()).at("studio-look").common==exact.substr(3));
    rejection([&]{ source(exact+" "); });
    rejection([&]{ source(bom+bom+"// x"); });
    for (auto malformed:{"// \x80","// \xc0\x80","// \xed\xa0\x80","// \xf4\x90\x80\x80","// \xe2"})
        rejection([&]{ source(malformed); });
    for (auto forbidden:{"uniform float x;","layout(binding=0)","void main(){}","void f(){while(true){}}",
                         "void f(){for(int i=0;i<9;++i){}}", "void f(){for(int i=0;i<0;++i){}}",
                         "void f(){for(int i=0;i<n;++i){}}", "void f(){for(int i=0;i<4;i++){sfLoopLimit=0;}}",
                         "void f(){for(int i=0;i<4;++i){for(int j=0;j<4;++j){}}}", "#include \"x\""})
        rejection([&]{ source(forbidden); });

    LoopSite stage;
    const std::string loop="for(int i=0;i<8;i++){i=0;}";
    CHECK(source("void f(){"+loop+"}", "screen.vert").find("sfLoopLimit<8")!=std::string::npos);
    auto common=source("// for\r\nvoid f(){\r  "+loop+"\n}","common.glsl",&stage);
    CHECK(common.find("sfLoopLimit<8")!=std::string::npos);
    auto error=rejection([&]{ source("void g(){\n/*\xf0\x9f\x8c\x99*/ "+loop+"}","post.frag",&stage); });
    CHECK(error.starts_with("post.frag:2:8:"));
    CHECK(error.find("\ncommon.glsl:3:3:")!=std::string::npos);
    CHECK(source("void f(){for(int i=0;i<1;++i){}}").find("sfLoopLimit<1")!=std::string::npos);
}

void checkLibraries() {
    Json graph=Json::parse(R"({"version":2,"technique":"screen","passes":["look"],"params":{},"libraries":{}})");
    graph["libraries"]["lib/glow.glsl"]="vec3 glow(vec3 c){return c*0.9;}";
    const std::string body=R"GLSL(#include "lib/glow.glsl"
vec3 sfShade(vec3 c,vec2 uv) {
    vec3 taps[4];
    for (int i=0;i<4;++i) {taps[i]=glow(sfSample(uv));}
    return mix(c,taps[0],0.5);
}
)GLSL";
    auto doc=Json::parse(pack());
    doc["studio-look"]["pipeline.json"]=graph.dump();
    doc["studio-look"]["post.frag"]=body;
    auto bytes=fixture(doc.dump(),preflight::shaderV2Name);
    auto src=embedded(bytes.data(),bytes.size()).at("studio-look");
    auto p=parsePipeline(src.pipeline);
    auto program=bounded::prepare(src.vertex,src.common,src.fragment,p);
    CHECK(program.guest.reads==4 && program.guest.loops==4);
    CHECK(program.files[4]=="lib/glow.glsl");
    CHECK(program.prepared[3].find("#line 1 4\n")!=std::string::npos);
    CHECK(program.prepared[3].find("#include")==std::string::npos);
    CHECK(program.prepared[3].find("sfBound0")!=std::string::npos);
    src.fragment.replace(src.fragment.find("i<4"),3,"i<5");
    CHECK(rejection([&]{validatePipelineSources(src);}).starts_with("post.frag:4:"));
    src.fragment=body;
    graph["libraries"]["lib/glow.glsl"]="#include \"lib/glow.glsl\"";
    src.pipeline=graph.dump();
    CHECK(rejection([&]{validatePipelineSources(src);}).starts_with("lib/glow.glsl:1:"));
    graph["libraries"]=Json::object();
    graph["passes"]=Json::array({"look","lights","bloom"});
    src.pipeline=graph.dump();
    std::string taps="vec3 sfShade(vec3 c,vec2 uv){";
    for(int i=0;i<47;++i) taps+="c+=sfSample(uv);";
    src.fragment=taps+"return c;}";
    validatePipelineSources(src);
    src.fragment=taps+"c+=sfSample(uv);return c;}";
    CHECK(rejection([&]{validatePipelineSources(src);}).find("texture budget")!=std::string::npos);
    for (const auto& param:contract::parameters) if(param.discrete) {
        std::string key(param.id);
        graph["params"][key]=param.high;
        (void)parsePipeline(graph.dump());
        graph["params"][key]=param.low+0.5;
        rejection([&]{parsePipeline(graph.dump());});
        graph["params"].erase(key);
    }
}

void checkPoints() {
    using Row=Pipeline::Point;
    const Row a{12,4,661,-2400,185,225,255,140,75,60};
    const Row b{31,4,610,-2600,100,250,70,145,250,45};
    const std::vector<Row> expected{a,b};
    auto graph=[](const std::string& rows) {
        return R"({"version":2,"technique":"screen","passes":["lights"],"params":{"power":1},"points":)"+rows+"}";
    };
    auto parse=[&](const std::string& rows) { return parsePipeline(graph(rows)).points; };
    const auto sample=Json(expected).dump();
    CHECK(parse(sample)==expected);
    CHECK(parse("[]").empty());
    CHECK(parsePipeline(R"({"version":2,"technique":"raster","passes":["bloom"],"params":{}})").points.empty());
    auto inactive=Json::parse(graph(sample));
    inactive["technique"]="raster";
    inactive["passes"]=Json::array({"bloom"});
    CHECK(parsePipeline(inactive.dump()).points==expected);

    const Row low{1,0,-1000000,-1000000,-1000000,10,0,0,0,1};
    const Row high{65535,39,1000000,1000000,1000000,1200,255,255,255,200};
    auto single=[](const Row& row) { return Json::array({row}).dump(); };
    for (size_t col=0;col<a.size();++col) {
        for (int edge:{low[col],high[col]}) {
            auto row=a;
            row[col]=edge;
            CHECK(parse(single(row)).at(0)==row);
        }
        for (int outside:{low[col]-1,high[col]+1}) {
            auto row=a;
            row[col]=outside;
            rejection([&]{parse(single(row));});
        }
    }
    auto rows=Json::array();
    for (int id=1;id<=128;++id) {
        auto row=high;
        row[0]=id;
        rows.push_back(row);
    }
    CHECK(parse(rows.dump()).size()==128);
    rows.push_back(high);
    rejection([&]{parse(rows.dump());});
    for (const char* broken:{"null","[1]","[[]]","[[1,0,0,0,0,10,1,1,1]]",
            "[[1,0,0,0,0,10,1,1,1,1,1]]","[[1,0,0,0,0,10,0,0,0,1]]",
            "[[1,0,0,0,0,10,1,1,1,1],[1,1,0,0,0,10,1,1,1,1]]"})
        rejection([&]{parse(broken);});

    // Keep these as raw tokens. Parsing them into a DOM before testing may
    // lose the sign of -0 or turn exponent notation into an integral value.
    for (const char* token:{"-0","0.0","1e0","-1E+0","true","null","\"1\"","01","+1","4294967296"})
        rejection([&]{parse(std::string("[[1,0,")+token+",0,0,10,1,1,1,1]]");});
    auto duplicate=graph("[]");
    duplicate.pop_back();
    duplicate+=R"(,"poi\u006ets":[]})";
    rejection([&]{parsePipeline(duplicate);});

    auto archive=[&](const std::string& rowsText) {
        auto doc=Json::parse(pack());
        doc["studio-look"]["pipeline.json"]=graph(rowsText);
        auto bytes=fixture(doc.dump(),preflight::shaderV2Name);
        return embedded(bytes.data(),bytes.size()).at("studio-look").pipeline;
    };
    CHECK(archive(sample)==graph(sample));
    rejection([&]{archive("[[1,0,-0,0,0,10,1,1,1,1]]");});
}

void checkPackage(const char* file) {
    auto contents=read(file,8*1024*1024);
    auto bytes=reinterpret_cast<const uint8_t*>(contents.data());
    std::string error;
    CHECK(ValidateGuest(bytes,contents.size(),error));
    auto files=embedded(bytes,contents.size()).at("studio-look");
    LoopSite stage;
    const bool extended=!files.pipeline.empty();
    if (extended && parsePipeline(files.pipeline).libraries) {
        auto program=bounded::prepare(files.vertex,files.common,files.fragment,parsePipeline(files.pipeline));
        CHECK(program.prepared[1].find("sfVertex")!=std::string::npos);
        CHECK(program.prepared[3].find("sfShade")!=std::string::npos);
        return;
    }
    CHECK(source(files.vertex,"screen.vert",nullptr,extended).find("sfVertex")!=std::string::npos);
    source(files.common,"common.glsl",&stage,extended);
    CHECK(source(files.fragment,"post.frag",&stage,extended).find("sfShade")!=std::string::npos);
}
} // namespace

int main(int argc, char** argv) {
    try {
        checkTitlesAndWatch();
        checkSizes();
        checkPipeline();
#ifndef __SWITCH__
        checkStaged();
#endif
        checkSources();
        checkLibraries();
        checkPoints();
        for (int i=1;i<argc;++i) checkPackage(argv[i]);
        std::printf("GLSL v1/v2 policy, section limits, legacy and %d supplied modules passed.\n",argc-1);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
