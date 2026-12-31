// Standalone C++20 policy test. Include Libraries/include. No interpreter or
// graphics context is required. An optional new directory exercises loose files.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../../platform/shader_packs.h"
#include <cstdio>

namespace {
using namespace slyforge;
using namespace slyforge::packs;
using Bytes = std::vector<uint8_t>;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(std::to_string(__LINE__) + ": " #expr); } while (0)

template<class Fn> void reject(Fn fn) {
    try { fn(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("Expected rejection");
}

void number(Bytes& out, size_t n) {
    do {
        out.push_back(uint8_t((n & 127) | (n > 127 ? 128 : 0)));
        n >>= 7;
    } while (n);
}
void text(Bytes& out, std::string_view s) {
    number(out,s.size());
    out.insert(out.end(),s.begin(),s.end());
}
void sectionBytes(Bytes& wasm, uint8_t id, const Bytes& content) {
    wasm.push_back(id);
    number(wasm,content.size());
    wasm.insert(wasm.end(),content.begin(),content.end());
}
Bytes module() {
    Bytes wasm{0,97,115,109,1,0,0,0};
    sectionBytes(wasm,1,{3,0x60,0,1,0x7f,0x60,1,0x7d,0,0x60,0,0});
    sectionBytes(wasm,3,{3,0,1,2});
    sectionBytes(wasm,5,{1,1,1,1});
    Bytes exports{4};
    text(exports,"memory");
    exports.insert(exports.end(),{2,0});
    uint8_t index=0;
    for (auto name : {"sly_mod_init","sly_mod_update","sly_mod_shutdown"}) {
        text(exports,name);
        exports.insert(exports.end(),{0,index++});
    }
    sectionBytes(wasm,7,exports);
    sectionBytes(wasm,10,{3,4,0,0x41,0,11,2,0,11,2,0,11});
    return wasm;
}
void custom(Bytes& wasm, std::string_view name, const Bytes& body) {
    Bytes combined;
    text(combined,name);
    combined.insert(combined.end(),body.begin(),body.end());
    sectionBytes(wasm,0,combined);
}
Json profile() {
    auto plan=Json::parse(R"({"version":2,"technique":"screen","passes":["look"],"params":{},"libraries":{}})");
    plan["libraries"]["lib/sky.glsl"]=
        "vec3 studioSky(vec3 rgb,vec2 uv){return mix(rgb,sfSkyImage(sfSkyUV(uv)),sfSkyMask(uv)*sfHasSky());}";
    plan["libraries"]["lib/water.glsl"]=
        "vec3 studioWater(vec3 rgb,vec2 uv){return mix(rgb,sfWaterImage(sfWaterUV(uv)),sfWaterMask(uv)*sfHasWater()*0.72);}";
    return {{"screen.vert",stockVertex},{"common.glsl",""},{"pipeline.json",plan.dump()},
            {"post.frag",R"GLSL(#include "lib/sky.glsl"
#include "lib/water.glsl"
vec3 sfShade(vec3 rgb,vec2 uv){return studioWater(studioSky(rgb,uv),uv);}
)GLSL"}};
}
void shaders(Bytes& wasm,const Json& data,std::string_view name=preflight::shaderV2Name) {
    const auto json=data.dump();
    custom(wasm,name,Bytes(json.begin(),json.end()));
}
Bytes pixels(uint8_t flags) {
    Bytes out{flags};
    for (unsigned i=0;(flags&1) && i<512u*256u*3u;++i) out.push_back(uint8_t(i));
    for (unsigned i=0;(flags&2) && i<256u*256u*3u;++i) out.push_back(uint8_t(255-i));
    return out;
}
bool prechecked(const Bytes& data) {
    std::string why;
    return ValidateGuest(data.data(),data.size(),why);
}
Sources unpack(const Bytes& data) {
    return embedded(data.data(),data.size()).at("studio-look");
}
void bad(const Bytes& data) {
    CHECK(!prechecked(data));
    reject([&]{ unpack(data); });
}
void archives() {
    const Json pack={{"studio-look",profile()}};
    const auto key=preflight::shaderImagesName;
    auto base=module();
    shaders(base,pack);
    CHECK(prechecked(base) && unpack(base).skyRgb.empty() && unpack(base).waterRgb.empty());
    for (uint8_t flags : {1,2,3}) {
        auto wasm=base;
        auto body=pixels(flags);
        custom(wasm,key,body);
        CHECK(prechecked(wasm));
        const auto files=unpack(wasm);
        const auto sky=(flags&1) ? 393216u : 0u;
        const auto water=(flags&2) ? 196608u : 0u;
        CHECK(files.skyRgb.size()==sky && files.waterRgb.size()==water);
        CHECK(std::equal(files.skyRgb.begin(),files.skyRgb.end(),body.begin()+1));
        CHECK(std::equal(files.waterRgb.begin(),files.waterRgb.end(),body.begin()+1+sky));
        CHECK(files!=unpack(base));
        custom(wasm,key,body);
        bad(wasm);
        for (auto delta : {-1,1}) {
            auto broken=base;
            auto wrong=body;
            wrong.resize(delta<0 ? body.size()-1 : body.size()+1);
            custom(broken,key,wrong);
            bad(broken);
        }
    }
    for (auto invalid : {Bytes{},Bytes{0},Bytes{4},Bytes{255}}) {
        auto wasm=base;
        custom(wasm,key,invalid);
        bad(wasm);
    }
    auto unsupported=base;
    custom(unsupported,"slyforge.images.2",pixels(2));
    bad(unsupported);
    auto early=module();
    custom(early,key,pixels(2));
    shaders(early,pack);
    bad(early);
    auto legacy=module();
    auto v1=pack;
    v1["studio-look"].erase("pipeline.json");
    v1["studio-look"]["post.frag"]="vec3 sfShade(vec3 c,vec2 uv){return c;}";
    shaders(legacy,v1,preflight::shaderV1Name);
    CHECK(prechecked(legacy) && unpack(legacy).pipeline.empty());
    custom(legacy,key,pixels(1));
    bad(legacy);
    auto many=module();
    auto two=pack;
    two["extra"]=profile();
    shaders(many,two);
    CHECK(embedded(many.data(),many.size()).size()==2);
    custom(many,key,pixels(2));
    reject([&]{ unpack(many); });
    auto over=module();
    custom(over,preflight::shaderV2Name,Bytes(65536-18,' '));
    custom(over,key,pixels(1));
    bad(over);
}
void helpers() {
    auto wasm=module();
    shaders(wasm,Json{{"studio-look",profile()}});
    const auto files=unpack(wasm);
    const auto program=bounded::prepare(files.vertex,files.common,files.fragment,parsePipeline(files.pipeline));
    CHECK(program.guest.reads==6);
    const auto testGraph=R"({"version":2,"technique":"screen","passes":["look"],"params":{},"libraries":{}})";
    auto stage=files;
    stage.pipeline=testGraph;
    stage.fragment="vec3 sfShade(vec3 c,vec2 uv){return sfSkyImage(uv)*sfHasSky();}";
    stage.vertex="vec2 sfVertex(vec2 uv){return sfWaterUV(uv);}";
    CHECK(!source(stage.vertex,"screen.vert").empty()); // v1 identifier policy
    reject([&]{ source(stage.vertex,"screen.vert",nullptr,true); });
    reject([&]{ validatePipelineSources(stage); });
    stage.vertex=stockVertex;
    validatePipelineSources(stage);
    for (auto badCall : {"sfWaterImage(uv,uv)","sfSkyUV()","sfHasWater(uv)","sfSkyUnknown(uv)"}) {
        stage.fragment=std::string("vec3 sfShade(vec3 c,vec2 uv){return c*")+badCall+";}";
        reject([&]{ validatePipelineSources(stage); });
    }
    stage.fragment="vec3 sfShade(vec3 c,vec2 uv){";
    for (int i=0;i<64;++i) stage.fragment+="c+=sfWaterImage(uv);";
    stage.fragment+="return c;}";
    validatePipelineSources(stage);
    stage.fragment.insert(stage.fragment.find("return"),"c+=sfWaterImage(uv);");
    reject([&]{ validatePipelineSources(stage); });
    reject([&]{ source(std::string(16385,' '),"post.frag",nullptr,true); });
}
void loose(const fs::path& path) {
    CHECK(fs::create_directory(path));
    auto write=[](const fs::path& file,const auto& bytes) {
        std::ofstream out(file,std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));
        out.close();
        CHECK(out.good());
    };
    const auto stages=profile();
    for(const auto& [key,value]:stages.items()) write(path/key,value.get<std::string>());
    const auto absent=loadSources(path,true);
    CHECK(absent.skyRgb.empty() && absent.waterRgb.empty());
    CHECK(fs::create_directory(path/"images"));
    for(auto name : {"sky.rgb","water.rgb"}) {
        const auto file=path/"images"/name;
        auto bytes=pixels(name==std::string_view("sky.rgb")?1:2);
        bytes.erase(bytes.begin());
        write(file,bytes);
        const auto present=loadSources(path,true);
        CHECK((name==std::string_view("sky.rgb")?present.skyRgb:present.waterRgb)==bytes);
        bytes.pop_back();
        write(file,bytes);
        reject([&]{ loadSources(path,true); });
        write(file,Bytes{});
        reject([&]{ loadSources(path,true); });
        CHECK(fs::remove(file) && loadSources(path,true)==absent);
    }
    CHECK(fs::remove(path/"images"));
    for(const auto& [key,value]:stages.items()) CHECK(fs::remove(path/key));
    CHECK(fs::remove(path));
}
} // namespace

int main(int argc,char** argv) {
    try {
        archives();
        helpers();
        if (argc>1) loose(argv[1]);
        std::printf("Shader image wire format and helper policy passed%s.\n",argc>1?" including loose reload":"");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
