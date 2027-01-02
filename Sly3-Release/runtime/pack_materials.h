#pragma once
// Material descriptors only affect static, opaque draws, never a skinned model,
// particle, alpha cutout, HUD or guest-owned mesh. A two-palette material
// must opt in on BOTH native textures before either pass can be displaced.
#include "material_api.h"
#include "../../platform/shader_packs.h"
#include "../../platform/pack_optics.h"
#include "texmod.h"
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb/stb_image.h>
#undef STBI_ONLY_PNG
#undef STB_IMAGE_IMPLEMENTATION
#undef STB_IMAGE_STATIC
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <unordered_map>

namespace slyforge::packs {
void configureMaterials(const std::filesystem::path&);
struct Surface : commands::materialApi::Surface {
    float heightScale{};
    float grain{}, phase{};
    bool layered{};
    unsigned minDepth{}; // conservative lower bound in 1/255 units for paired relief
    unsigned edgeMask{}; // bits 0/1 clamp U/V, bit 2 selects bounded contact shadows
};
struct MaterialSet {
    fs::path directory;
    Json definitions;
    Optics optics;
    struct Rim { unsigned texture{}; bool tried{}; };
    std::array<Rim,2> rims{};
    void releaseRims() {
        for (auto& rim : rims) {
            if (rim.texture) commands::materialApi::retire(rim.texture);
            rim = {};
        }
    }
    std::unordered_map<unsigned,Surface> byTexture;
    std::unordered_map<unsigned,std::string> trace;
    // Independent of the match trace. An ineligible or culled pass must not
    // consume the first queued Shader Studio command for this binding.
    std::unordered_map<unsigned,std::string> studioTrace;
    std::map<std::string,Surface> atlases;
    size_t resident=0;
    void configure(const fs::path& pack) {
        EnablePackSurfaces(false);
        definitions.clear();
        releaseRims();
        optics = {};
        directory=pack/"Materials";
        if (pack.empty() || !plain(pack/"Materials.json",false)) return;
        if (std::getenv("SLY3_STUDIO_MATERIAL_TRACE"))
            std::printf("resource-packs: studio-v2-trace enabled\n");
        try {
            auto parsed=Json::parse(read(pack/"Materials.json",4*1024*1024),
                [](int depth,auto,auto&){ require(depth<6,"Nested material");return true;});
            auto& data=parsed.at("materials");
            require(parsed.at("format")==1 && data.is_object() && data.size()<=32768,"Unknown material format");
            EnablePackSurfaces(parsed.value("applyToReplacements",false));
            definitions=std::move(data);
            optics=readOptics(parsed);
            std::printf("resource-packs: %zu material rules\n",definitions.size());
        } catch(const std::exception& e){ std::fprintf(stderr,"resource-packs: %.200s\n",e.what()); }
    }
    void clear() {
        releaseRims();
        for(auto& [key,asset]:atlases)
            if(asset.atlas) commands::materialApi::retire(asset.atlas);
        atlases.clear();
        byTexture.clear();
        trace.clear();
        studioTrace.clear();
        resident=0;
    }
    Surface atlas(const std::string& id) {
        require(valid(id) && plain(directory,true),"Invalid material name");
        if(auto it=atlases.find(id);it!=atlases.end()) return it->second;
        auto raw=read(directory/(id+".png"),96u<<20);
        const auto* data=reinterpret_cast<const stbi_uc*>(raw.data());
        int w=0,h=0;
        require(raw.starts_with("\x89PNG\r\n\x1a\n") && stbi_info_from_memory(data,int(raw.size()),&w,&h,nullptr)
                && w>=2 && h>=2 && w<=8192 && h<=8192 && !(w%2) && !(h%2),"Invalid PBR atlas");
        size_t bytes=size_t(w)*h*4u;
        require(resident+bytes<=(320u<<20),"Material budget reached");
        std::unique_ptr<stbi_uc,decltype(&stbi_image_free)> pixels(
            stbi_load_from_memory(data,int(raw.size()),&w,&h,nullptr,4),stbi_image_free);
        require(bool(pixels),"Cannot decode atlas");
        Surface s;
        s.width=w/2;
        s.height=h/2;
        // The upper-right quadrant supplies height in alpha, in PNG order.
        // Clamped bilinear filtering cannot exceed the largest input value.
        // Leave two UNORM steps for filtering and coordinate rounding.
        unsigned peak=0;
        for(int y=0;y<h/2 && peak<253;++y) {
            const auto* row=pixels.get()+size_t(y)*w*4u;
            for(int x=w/2;x<w;++x) peak=std::max(peak,unsigned(row[4*x+3]));
        }
        s.minDepth=peak<253 ? 253-peak : 0;
        s.atlas=commands::materialApi::upload(w,h,pixels.get());
        require(s.atlas!=0,"Atlas upload failed");
        resident+=bytes;
        atlases.emplace(id,s);
        return s;
    }
    // A tile can be released without a world reset. Only forget its bindings,
    // since other textures can still use the same material atlas.
    void forget(unsigned tex) {
        byTexture.erase(tex);
        trace.erase(tex);
        studioTrace.erase(tex);
    }
    void replace(unsigned original,unsigned replacement) {
        auto prior=byTexture.extract(original);
        auto name=trace.extract(original);
        auto tag=studioTrace.extract(original);
        if(!prior || (prior.mapped().atlas && !prior.mapped().layered) ||
           !FTextureIsPackSurface(replacement)) return;
        prior.key()=replacement;
        if(tag && prior.mapped().layered) {
            tag.key()=replacement;
            studioTrace.insert(std::move(tag));
        }
        byTexture.insert(std::move(prior));
        if(name) {
            name.key()=replacement;
            trace.insert(std::move(name));
        }
    }
    void match(unsigned tex,const std::vector<uint8_t>& rgba,int w,int h,bool replacement=false) {
        if(definitions.empty() || !tex || !commands::materialApi::prepareRenderer()) return;
        auto name=SzTextureModName(rgba,w,h);
        auto def=definitions.find(name);
        if(def==definitions.end()) return;
        if(replacement) {
            if(def->contains("atlas") && !def->contains("palettePair")) return;
            for(size_t i=3;i<rgba.size();i+=4) if(rgba[i]<128) return;
        }
        try {
            const Json& d=*def;
            require(d.is_object(),"Expected material settings");
            auto param=[&](const char* key,float start,float lo,float hi){
                float v=d.value(key,start);
                require(std::isfinite(v) && v>=lo && v<=hi,"Invalid material value");
                return v;
            };
            auto asset=d.value("atlas",std::string{});
            const bool paired=d.value("palettePair",false);
            const auto axes=d.value("tileAxes",std::string{"xy"});
            require(!d.contains("tileAxes") || (paired &&
                    (axes=="none" || axes=="x" || axes=="y" || axes=="xy")),
                    "Invalid tile axes for paired surface");
            if(replacement && d.contains("atlas") && !paired) return;
            require(!paired || !asset.empty(),"A palette pair requires an atlas");
            const float scale=param("heightScale",0,0,paired?.12f:.05f);
            const float grain=param("grain",0,0,.15f);
            auto source=d.value("heightSource",std::string{});
            const bool luma=source=="luma";
            require(source.empty() || (luma && asset.empty()),"Use luma only with a native texture");
            require(!grain || luma,"Fine grain needs a local surface");
            require(!asset.empty() || luma || !scale,"Height needs an atlas or heightSource luma");
            sly::material::Factors f{};
            f.roughness=param("roughness",0.78f,0.07f,1);
            f.metallic=param("metallic",0,0,1);
            f.normalScale=param("normalScale",1,0,2);
            f.emission=param("emission",1,0,4);
            auto s=asset.empty()?Surface{}:atlas(asset);
            if(paired) {
                require(s.width==uint32_t(w)*4 && s.height==uint32_t(h)*4,
                        "Palette atlas must match the two 4x textures");
                s.layered=true;
                if (d.contains("tileAxes"))
                    s.edgeMask=4u | (axes.find('x')==axes.npos ? 1u : 0u) |
                                   (axes.find('y')==axes.npos ? 2u : 0u);
            }
            if(luma) {
                s.width=w;
                s.height=h;
                s.grain=grain;
                unsigned seed=0;
                for(unsigned char c:name) seed=seed*31u+c;
                s.phase=float(seed & 65535u) / 65536.f;
            }
            s.factors=f;
            s.heightScale=scale;
            byTexture[tex]=s;
            if(std::getenv("SLY2N_MATERIALS")) trace[tex]=name;
            if(std::getenv("SLY3_STUDIO_MATERIAL_TRACE")) {
                if(s.atlas && (s.layered || !replacement)) studioTrace[tex]=name;
                else studioTrace.erase(tex);
            }
        } catch(const std::exception& e) {
            std::fprintf(stderr,"resource-packs: %s ignored, %.160s\n",name.c_str(),e.what());
        }
    }
};
inline MaterialSet materials;
}
