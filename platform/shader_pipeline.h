#pragma once
// The launcher, checker and runtime use the same schema. An operation is a
// host-owned subgraph; a package cannot choose a texture name, address or size.
#include "shader_pipeline_generated.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace slyforge::packs {

inline bool libraryName(std::string_view key) {
    if (!key.starts_with("lib/") || !key.ends_with(".glsl") || key.size()<10 || key.size()>41) return false;
    key.remove_prefix(4);
    key.remove_suffix(5);
    return key[0]>='a' && key[0]<='z' && key.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789")==key.npos;
}

struct Pipeline {
    std::string technique{"raster"}, debug{"final"};
    std::vector<std::string> passes;
    // Missing preserves original v2. An empty object explicitly opts into
    // bounded expressions and arrays. Keys are virtual, never filesystem paths.
    std::optional<std::map<std::string,std::string>> libraries;
    // Stable local id, world, XYZ and radius in cm, sRGB and power (%).
    using Point = std::array<int,10>;
    std::vector<Point> points;
    // 9³ display RGB table. Lowercase hex, red index changes fastest.
    // The host chooses the resource format and coordinates in both backends.
    std::string lut;
    std::array<float,std::size(contract::parameters)> values{};
    Pipeline() {
        for(size_t i=0;i<values.size();++i)
            values[i]=static_cast<float>(contract::parameters[i].initial);
    }
    bool has(std::string_view id) const {
        return std::find(passes.begin(),passes.end(),id)!=passes.end();
    }
    float param(std::string_view id) const {
        for(size_t i=0;i<values.size();++i)
            if(contract::parameters[i].id==id) return values[i];
        throw std::logic_error("Unknown Shader Studio parameter");
    }
    bool lights() const { return has("lights") && technique!="raster"; }
    bool operator==(const Pipeline&) const = default;
};

inline Pipeline parsePipeline(std::string_view bytes) {
    using Doc=nlohmann::json;
    auto check=[](bool ok,const char* why) {
        if(!ok) throw std::runtime_error(std::string("src/pipeline.json:1: ")+why);
    };
    check(!bytes.empty() && bytes.size()<=16384 && bytes.find('\0')==bytes.npos,
          "Expected valid UTF-8 JSON (16 KiB maximum)");
    // The JSON scanner accepts exactly one leading UTF-8 signature.
    std::array<std::set<std::string>,5> keys;
    Doc doc;
    try {
        doc=Doc::parse(bytes.begin(),bytes.end(),[&](int depth,Doc::parse_event_t event,Doc& value) {
            check(depth>=0 && depth<5,"Maximum depth exceeded");
            if(event==Doc::parse_event_t::object_start && depth<4) keys[depth+1].clear();
            if(event==Doc::parse_event_t::key)
                check(keys[depth].insert(value.get<std::string>()).second,"Duplicate key");
            return true;
        });
    } catch (const Doc::exception&) {
        throw std::runtime_error("src/pipeline.json:1: Invalid JSON or numeric value");
    }
    const auto member=[](const Doc& field,const auto& options){
        return field.is_string() && std::find(std::begin(options),std::end(options),
            field.get_ref<const std::string&>())!=std::end(options);
    };
    check(doc.is_object() && doc.contains("version") && doc.contains("technique") &&
          doc.contains("passes") && doc.contains("params"),"Missing pipeline fields");
    check(doc.size()==4+size_t(doc.contains("debug"))+size_t(doc.contains("libraries"))+
          size_t(doc.contains("points"))+size_t(doc.contains("lut")),"Unknown pipeline field");
    check(doc.at("version").is_number_integer() && doc.at("version")==2,"Expected version 2");
    Pipeline result;
    if(doc.contains("lut")) {
        const auto& value=doc.at("lut");
        check(value.is_string(),"Expected a 9x9x9 RGB lookup table");
        const auto& table=value.get_ref<const std::string&>();
        check(table.size()==9*9*9*6 && table.find_first_not_of("0123456789abcdef")==table.npos,
              "Expected 4374 lowercase hexadecimal characters in lut");
        result.lut=table;
    }
    if(doc.contains("points")) {
        const auto& points=doc.at("points");
        check(points.is_array() && points.size()<=128,"Expected up to 128 point lights");
        using Point=Pipeline::Point;
        constexpr Point lo={1,0,-1000000,-1000000,-1000000,10,0,0,0,1};
        constexpr Point hi={65535,39,1000000,1000000,1000000,1200,255,255,255,200};
        std::set<int> seen;
        for(const auto& row:points) {
            Point point{};
            check(row.is_array() && row.size()==point.size(),"Expected ten point light fields");
            for(size_t i=0;i<point.size();++i) {
                const auto& v=row[i];
                // JSON stores positive integer tokens as unsigned, and -0 as
                // signed zero. Match the raw-token checks in both editors.
                check(v.is_number_integer() && (v.is_number_unsigned() || v!=0),
                      "Expected canonical point light integers");
                const double number=v.get<double>();
                check(number>=lo[i] && number<=hi[i],"Point light value out of range");
                point[i]=static_cast<int>(number);
            }
            check(point[6] || point[7] || point[8],"Choose a non-black point light colour");
            check(seen.insert(point[0]).second,"Duplicate point light id");
            result.points.push_back(point);
        }
    }
    if (doc.contains("libraries")) {
        const auto& libs=doc.at("libraries");
        check(libs.is_object() && libs.size()<=8,"Expected an object with at most eight libraries");
        auto& files=result.libraries.emplace();
        for(const auto& [key,v]:libs.items()) {
            check(libraryName(key) && v.is_string(),"Expected lib/name.glsl with UTF-8 text");
            const auto& src=v.get_ref<const std::string&>();
            check(src.find("\xef\xbb\xbf")==std::string::npos && src.find('\0')==std::string::npos,
                  "Remove BOM and NUL inside library text");
            files.emplace(key,src);
        }
    }
    check(member(doc.at("technique"),contract::techniques),"Unknown lighting technique");
    result.technique=doc.at("technique").get<std::string>();
    if(doc.contains("debug")) {
        check(member(doc.at("debug"),contract::debug),"Unknown debug view");
        result.debug=doc.at("debug").get<std::string>();
    }
    const auto& list=doc.at("passes");
    check(list.is_array() && !list.empty() && list.size()<=std::size(contract::passes),"Invalid pass list");
    for(const auto& item:list) {
        check(member(item,contract::passes),"Unknown operation");
        auto key=item.get<std::string>();
        check(!result.has(key),"Duplicate operation");
        check(key!="look" || result.passes.empty(),"Move the GLSL look to the start");
        result.passes.emplace_back(std::move(key));
    }
    const auto& params=doc.at("params");
    check(params.is_object(),"Expected numeric parameters");
    for(const auto& [key,v]:params.items()){
        auto first=std::begin(contract::parameters),end=std::end(contract::parameters);
        auto p=std::find_if(first,end,[&](const auto& param){return param.id==key;});
        check(p!=end && v.is_number(),"Unknown or non-numeric parameter");
        double number=v.get<double>();
        check(std::isfinite(number) && number>=p->low && number<=p->high,"Parameter out of range");
        check(!p->discrete || std::trunc(number)==number,"Expected an integer parameter choice");
        result.values[size_t(p-first)]=static_cast<float>(number);
    }
    return result;
}

} // namespace slyforge::packs
