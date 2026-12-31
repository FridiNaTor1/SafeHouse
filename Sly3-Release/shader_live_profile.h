#pragma once
#include "../platform/shader_pipeline.h"
#include "shader_live_catalog.h"
#include <cstdint>
#include <limits>

// This layer stores preferences only. It cannot change a package path,
// introduce new GLSL, change grants, replace a LUT or edit world objects.
namespace slyforge::live {
using packs::Pipeline;
using std::string;
using std::string_view;
namespace contract = packs::contract;
inline constexpr size_t parameterCount=std::size(contract::parameters);

template<class T,size_t N>
constexpr size_t findRow(const T (&rows)[N],string_view id) {
    for(size_t i=0;i<N;++i) if(rows[i].id==id) return i;
    return N;
}

inline constexpr string_view order[]={"look","material","lights","occlusion","reflection","water",
    "atmosphere","world","adapt","bloom","grade","focus","lens","resolve"};
static_assert([] {
    if(std::size(order)!=std::size(catalog::passes) || parameterCount!=std::size(catalog::controls)) return false;
    for(size_t i=0;i<parameterCount;++i)
        if(catalog::controls[i].id!=contract::parameters[i].id ||
           findRow(catalog::passes,catalog::controls[i].pass)>=std::size(order)) return false;
    for(size_t i=0;i<std::size(order);++i)
        if(findRow(catalog::passes,order[i])>=std::size(order) ||
           std::find(order,order+i,order[i])!=order+i) return false;
    return true;
}());

// A change is either absent (inherit) or explicit, including explicit zero.
// Keep full precision in the preferences. Only the renderer consumes floats.
struct Tuning {
    int intensity=-1,parallax=-1,pbr=-1,bounces=-1;
    int roughness=-1,metallic=-1,keyLight=-1;
    int technique=-1,inspection=-1;
    std::array<std::optional<double>,parameterCount> numbers{};
    std::array<std::optional<bool>,std::size(order)> passes{};
    bool operator==(const Tuning&) const = default;
    static constexpr int off=-1;
    bool validNumber(size_t i,double n) const {
        if(i>=parameterCount || !std::isfinite(n)) return false;
        const auto& p=contract::parameters[i];
        return n>=p.low && n<=p.high && (!p.discrete || n==std::trunc(n));
    }
    void set(size_t index,double value) {
        if(!validNumber(index,value)) throw std::invalid_argument("Shader value out of range");
        numbers[index]=value;
    }
    bool pass(const Pipeline& base,string_view name) const {
        auto i=findRow(catalog::passes,name);
        return i<std::size(order) && (passes[i]?*passes[i]:base.has(name));
    }
    string_view method(const Pipeline& base) const {
        if(technique<0 || size_t(technique)>=std::size(catalog::techniques)) return base.technique;
        return catalog::techniques[technique].id;
    }
    // The pause menu must follow the staged choices. Changing a prerequisite
    // temporarily gates its controls without modifying their stored values.
    enum class Needs { None, EdgeAA, TemporalAA, Lighting, Geometry, LampShadows,
                       AboveHorizon, KeyLight, Rain, Shafts, Lights, LocalFog, NoScatter };
    Needs prerequisite(const Pipeline& base,string_view id) const {
        const auto value=[&](string_view key) {
            const size_t i=findRow(catalog::controls,key);
            return numbers.at(i).value_or(base.values.at(i));
        };
        const auto techniqueId=method(base);
        const bool geometry=(techniqueId=="hybrid" || techniqueId=="software") && pass(base,"world");
        if(id=="aaEdge" && value("aaMode")!=1 && value("aaMode")!=2) return Needs::EdgeAA;
        if((id=="aaWeight" || id=="aaJitter" || id=="aaMotion") && value("aaMode")!=3)
            return Needs::TemporalAA;
        if(id=="aaDenoise" && !geometry && !pass(base,"atmosphere")) return Needs::Lighting;
        if(!geometry && usesGeometry(id)) return Needs::Geometry;
        if(id=="lightSource" && value("lightOcclusion")<=0) return Needs::LampShadows;
        if((id=="airKey" || id=="airPenumbra") && value("airElevation")<=0) return Needs::AboveHorizon;
        if(id=="airPenumbra" && value("airKey")<=0) return Needs::KeyLight;
        if(id=="airRainSpeed" && value("airRain")<=0) return Needs::Rain;
        if((id=="airRayRed" || id=="airRayGreen" || id=="airRayBlue") && value("airShafts")<=0)
            return Needs::Shafts;
        if(id=="airLamp") {
            if(!pass(base,"lights")) return Needs::Lights;
            if(value("airLocal")<=0) return Needs::LocalFog;
            if(value("scatter")>0) return Needs::NoScatter;
        }
        return Needs::None;
    }
    static bool usesGeometry(string_view id) {
        return id=="lightOcclusion" || id=="lightSource" || id=="waterWorld" ||
               id=="airKey" || id=="airPenumbra" || id=="airRain" || id=="airRainSpeed";
    }
    bool inspectable(const Pipeline& base,size_t i,bool resolves) const {
        if(i>=std::size(catalog::debug)) return false;
        const auto& d=catalog::debug[i];
        if(d.needs.empty()) return true;
        if(!pass(base,d.needs)) return false;
        if(d.needs=="bloom" || d.needs=="adapt") return true;
        if(method(base)=="raster") return false;
        if(d.needs=="world") return method(base)!="screen";
        if(d.needs=="resolve") {
            if(!resolves) return false;
            const auto idx=findRow(catalog::controls,"aaMode");
            const auto mode=numbers[idx].value_or(base.values[idx]);
            return d.id=="edges" ? (mode==1 || mode==2) : mode==3;
        }
        return true;
    }
    Pipeline derive(const Pipeline& source,bool resolves) const {
        Pipeline out=source;
        out.technique=method(source);
        for(size_t i=0;i<numbers.size();++i)
            if(numbers[i]) out.values[i]=float(*numbers[i]);
        std::erase_if(out.passes,[&](auto& p) {return !pass(source,p);});
        // Insert explicitly added host operations. Never reorder the project's
        // existing passes or make a disabled optional stage run by implication.
        for(auto id:order) if(pass(source,id) && !out.has(id)) {
            const auto rank=std::find(std::begin(order),std::end(order),id);
            auto it=std::find_if(out.passes.begin(),out.passes.end(),[&](const auto& k){
                return std::find(std::begin(order),std::end(order),k)>rank;
            });
            out.passes.emplace(it,id);
        }
        if(out.passes.empty()) throw std::invalid_argument("Keep one pass or turn the look off");
        if(inspection>=0 && size_t(inspection)<std::size(catalog::debug))
            out.debug=catalog::debug[inspection].id;
        if(!inspectable(source,findRow(catalog::debug,out.debug),resolves)) out.debug="final";
        return out;
    }
    // Never reopen the game in a transient buffer view. The authored default
    // remains intact. Versions are isolated by the full pack identity.
    string encode() const {
        using Json=nlohmann::json;
        Json j{{"v",1}};
        auto put=[&](const char* k,int v){if(v>=0)j[k]=v;};
        put("intensity",intensity); put("parallax",parallax); put("pbr",pbr);
        put("bounces",bounces); put("rough",roughness); put("metal",metallic); put("key",keyLight);
        if(technique>=0 && size_t(technique)<std::size(catalog::techniques))
            j["mode"]=catalog::techniques[technique].id;
        for(size_t i=0;i<passes.size();++i)
            if(passes[i]) j["passes"][string(catalog::passes[i].id)]=*passes[i];
        for(size_t i=0;i<parameterCount;++i)
            if(numbers[i]) j["values"][string(catalog::controls[i].id)]=*numbers[i];
        return j.dump();
    }
    static std::optional<Tuning> decode(string_view raw) {
        using Json=nlohmann::json;
        if(raw.empty() || raw.size()>8192 || raw.find('\0')!=string_view::npos)return {};
        try {
            // Cap nesting before parsing a manually edited settings line.
            // Keys and values use ASCII identifiers, never free source text.
            if(raw.find_first_of("[]\\\n\r")!=string_view::npos ||
               std::count(raw.begin(),raw.end(),'{')>3) return {};
            // Reject ambiguous keys. Parsing a duplicate and silently taking
            // the last occurrence would make the displayed preference unclear.
            std::array<std::set<string>,3> keys;
            auto j=Json::parse(raw,[&](int depth,Json::parse_event_t event,Json& val) {
                if(depth<0 || depth>2) throw std::invalid_argument("Nested preference");
                if(event==Json::parse_event_t::object_start && depth<2) keys[depth+1].clear();
                if(event==Json::parse_event_t::key && !keys[depth].insert(val.get<string>()).second)
                    throw std::invalid_argument("Duplicate preference");
                return true;
            });
            constexpr string_view allowed[]{"v","intensity","parallax","pbr","bounces","rough",
                                            "metal","key","mode","passes","values"};
            for(const auto& [name,value]:j.items())
                if(std::find(std::begin(allowed),std::end(allowed),name)==std::end(allowed)) return {};
            Tuning r;
            if(!j.is_object() || !j.contains("v") || !j["v"].is_number_integer() || j["v"]!=1) return {};
            auto get=[&](const char* key,int lo,int hi,int& dst){
                if(!j.contains(key)) return true;
                auto& n=j[key];
                if(!n.is_number_integer() || n.get<double>()<lo || n.get<double>()>hi) return false;
                dst=n.get<int>(); return true;
            };
            if(!get("intensity",0,100,r.intensity) || !get("parallax",0,200,r.parallax) ||
               !get("pbr",0,200,r.pbr) || !get("bounces",0,2,r.bounces) ||
               !get("rough",5,100,r.roughness) || !get("metal",0,100,r.metallic) ||
               !get("key",0,400,r.keyLight)) return {};
            if(j.contains("mode")) {
                auto i=findRow(catalog::techniques,j.at("mode").get<string>());
                if(i==std::size(catalog::techniques)) return {};
                r.technique=int(i);
            }
            if(j.contains("passes")){
                if(!j["passes"].is_object()) return {};
                for(auto& [key,v]:j["passes"].items()){
                    auto i=findRow(catalog::passes,key);
                    if(i>=r.passes.size() || !v.is_boolean()) return {};
                    r.passes[i]=v.get<bool>();
                }
            }
            if(j.contains("values")){
                if(!j["values"].is_object()) return {};
                for(auto& [key,v]:j["values"].items()){
                    if(!v.is_number()) return {};
                    r.set(findRow(catalog::controls,key),v.get<double>());
                }
            }
            return r;
        } catch(const std::exception&) {return {};}
    }
};
}
