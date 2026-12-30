#pragma once

#include "mod_atmosphere_settings.h"
#include <nlohmann/json.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace slyforge {
namespace atmosphere_file {
using Json = nlohmann::json;

template<class Visit>
inline void fields(Atmosphere& v, Visit apply)
{
    apply("sky", v.sky, 0, 1);
    apply("clouds", v.clouds, 0, 1);
    apply("moon", v.moon, 0, 1);
    apply("fog", v.fog, 0, 1);
    apply("water", v.water, 0, 1);
    apply("horizon", v.horizon, 0, 1);
    apply("zenith", v.zenith, 0, 1);
    apply("skyMix", v.skyMix, 0, 1);
    apply("cloudCover", v.cloudCover, 0, 1);
    apply("cloudDensity", v.cloudDensity, 0, 1);
    apply("cloudSpeed", v.cloudSpeed, -8, 8);
    apply("cloudHeight", v.cloudHeight, 500, 100000);
    apply("moonColor", v.moonColor, 0, 1);
    apply("moonYaw", v.moonYaw, -180, 180);
    apply("moonElevation", v.moonElevation, -5, 90);
    apply("moonSize", v.moonSize, .25f, 20);
    apply("moonLight", v.moonLight, 0, 2);
    apply("exposure", v.post.exposure, -1, 1);
    apply("contrast", v.post.contrast, .5f, 1.5f);
    apply("saturation", v.post.saturation, 0, 2);
    apply("warmth", v.post.warmth, -1, 1);
    apply("fogColor", v.fogColor, 0, 1);
    apply("fogNear", v.fogNear, 0, 99000);
    apply("fogFar", v.fogFar, 1, 150000);
    apply("fogDensity", v.fogDensity, 0, 2);
    apply("fogOpacity", v.fogOpacity, 0, 1);
    apply("fogBase", v.fogBase, -500000, 500000);
    apply("fogHeight", v.fogHeight, 10, 100000);
    apply("fogNoise", v.fogNoise, 0, 1);
    apply("waterOid", v.waterOid, 0, 2147483647);
    apply("waterGroup", v.waterGroup, -1, 2147483647);
    apply("waterCenter", v.waterCenter, -500000, 500000);
    apply("waterColor", v.waterColor, 0, 1);
    apply("waterHalfSize", v.waterHalfSize, 25, 100000);
    apply("waterFlow", v.waterFlow, -5000, 5000);
    apply("waterOpacity", v.waterOpacity, 0, 1);
    apply("waveHeight", v.waveHeight, 0, 250);
    apply("waveLength", v.waveLength, 30, 5000);
    apply("waveSpeed", v.waveSpeed, -5, 5);
    apply("foam", v.foam, 0, 1);
    apply("waterReflection", v.waterReflection, 0, 1);
}

inline Json encode(Atmosphere env, int record)
{
    Json data = {{"version",1},{"world",record}};
    fields(env,[&](const char* key,const auto& value,double,double) {
        if constexpr (std::is_arithmetic_v<std::decay_t<decltype(value)>>) data[key] = value;
        else for (int i = 0; i < value.length(); ++i) data[key].push_back(value[i]);
    });
    if (!env.waterAreas.empty()) {
        // Keep the compact, flat v1 profile. A five-number record is a
        // centre (world XYZ) plus two half extents, all in centimetres.
        auto& areas = data["waterAreas"] = Json::array();
        for (const auto& a : env.waterAreas) {
            for (float v : {a.center.x,a.center.y,a.center.z,a.halfSize.x,a.halfSize.y})
                areas.push_back(v);
        }
    }
    return data;
}

inline bool decode(const Json& data, int record, Atmosphere& target)
{
    if (!data.is_object() || !data.contains("version") || data.at("version") != 1 ||
        record < 0 || !data.contains("world") || data.at("world") != record) return false;
    bool ok = true;
    Atmosphere env;
    fields(env,[&](const char* key,auto& value,double lo,double hi) {
        if (!data.contains(key)) return;
        const auto& row = data.at(key);
        auto number = [&](const Json& item, auto& dest) {
            if (!item.is_number()) { ok = false; return; }
            auto n = item.get<double>();
            if (!std::isfinite(n) || n < lo || n > hi) { ok = false; return; }
            dest = static_cast<std::decay_t<decltype(dest)>>(n);
        };
        using Field = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Field, bool>) {
            if (!row.is_boolean()) ok = false;
            else value = row.get<bool>();
        } else if constexpr (std::is_arithmetic_v<Field>) {
            if (std::is_integral_v<Field> && !row.is_number_integer()) ok = false;
            else number(row,value);
        } else {
            if (!row.is_array() || row.size()!=static_cast<std::size_t>(value.length())) ok = false;
            else for (int i=0; i<value.length(); ++i) number(row[i],value[i]);
        }
    });
    if (!ok || !(env.fogFar > env.fogNear)) return false;
    if (data.contains("waterAreas")) {
        const auto& areas = data.at("waterAreas");
        if (!areas.is_array() || areas.size() > 5 * MaxWaterAreas || areas.size() % 5) return false;
        env.waterAreas.reserve(areas.size() / 5);
        for (size_t i = 0; i < areas.size(); i += 5) {
            float v[5];
            for (unsigned j = 0; j < 5; ++j) {
                if (!areas[i+j].is_number()) return false;
                const double n = areas[i+j].get<double>();
                if (!std::isfinite(n) || (j < 3 ? std::abs(n) > 500000 : n < 25 || n > 100000)) return false;
                v[j] = static_cast<float>(n);
            }
            env.waterAreas.push_back({{v[0],v[1],v[2]}, {v[3],v[4]}});
        }
    }
    target = env;
    return true;
}

inline Json readProfile(const std::filesystem::path& path)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || std::filesystem::file_size(path,ec)>16384 || ec) return {};
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return {};
    std::string bytes(16385, '\0');
    stream.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<std::size_t>(stream.gcount()));
    if (bytes.size()>16384 || stream.bad() || bytes.find('\0')!=std::string::npos) return {};
    // The Studio profile is flat. Nested objects and arrays are never valid settings.
    int depth = 0;
    for (char c : bytes) {
        if (c=='{' || c=='[') { if (++depth>2) return {}; }
        else if (c=='}' || c==']') { if (--depth<0) return {}; }
        else if (c=='\\') return {};
    }
    if (depth != 0) return {};
    return Json::parse(bytes,nullptr,false);
}

inline bool load(const std::filesystem::path& path, int record, Atmosphere& target)
{
    return decode(readProfile(path), record, target);
}
}
}
