#pragma once
#include "shader_packs.h"
#include <string_view>

namespace slyforge::packs {
// The texture records are checked by the ordinary resource-pack index. Only
// these two fixed-size sprite slots may be read independently of a disc BMP.
struct Optics {
    std::array<std::string, 2> rim;
    bool mist = false;
};
inline Optics readOptics(const Json& rules) {
    Optics out;
    const auto it = rules.find("optics");
    if (it == rules.end()) return out;
    const auto& entry = *it;
    require(entry.is_object() && entry.at("format") == 1, "Unsupported optics format.");
    out.rim[0] = entry.at("frame").get<std::string>();
    out.rim[1] = entry.value("engineer", out.rim[0]);
    out.mist = entry.value("mist", false);
    for (const auto& name : out.rim) {
        const std::string_view s(name);
        require(s.size() == 28 && s.starts_with("256x384_") && s.ends_with(".png") &&
                s.substr(8,16).find_first_not_of("0123456789abcdef") == s.npos, "Invalid optics texture.");
    }
    return out;
}
} // namespace slyforge::packs
