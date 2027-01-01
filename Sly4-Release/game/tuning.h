#pragma once
// Scripts/Tuning.xmb: <Tuning><var Name Value/></Tuning> (UI.3D.FOV, UI.3D.CameraPos, UI.KeyRepeat.*, UI.Slider.NumSteps ...)
#include <array>
#include <cstdint>
#include <map>
#include <sstream>
#include <string>

#include "name_hash.h"
#include "xmbl.h"

#include <cctype>

namespace cane::sly4 {

class Tuning {
public:
    void Load(const ape::XmblDocument& doc) {
        const auto root = doc.FindRoot("Tuning");
        for (auto v = root.FirstChild("var"); v; v = v.NextSibling("var")) {
            const char* name = v.GetString("Name");
            if (!name) continue;
            std::array<float, 3> value{0, 0, 0};
            if (const char* text = v.GetString("Value")) {
                m_strings[ape::HashName(name)] = text;
                std::string s(text);
                for (char& c : s)
                    if (c == '(' || c == ')' || c == ',') c = ' ';
                std::istringstream in(s);
                for (float& f : value)
                    if (!(in >> f)) break;
            } else if (std::array<uint8_t, 4> c{}; v.GetColour(ape::HashName("Value"), c.data(), c.data()) == 0) {
                m_colours[ape::HashName(name)] = c;   // (Game.Color.*: "#rrggbbaa", an XMB colour)
            } else {
                const float zero[3]{0, 0, 0};
                if (v.GetVec3(ape::HashName("Value"), value.data(), zero) != 0 &&
                    v.GetVec2(ape::HashName("Value"), value.data(), zero) != 0)
                    v.GetFloat(ape::HashName("Value"), &value[0], 0);
            }
            m_vars[ape::HashName(name)] = value;
        }
    }
    std::array<float, 3> Vec3(const char* key) const {
        const auto it = m_vars.find(ape::HashName(key));
        return it == m_vars.end() ? std::array<float, 3>{0, 0, 0} : it->second;
    }
    float Float(const char* key) const { return Vec3(key)[0]; }
    // (a value the file may not have: the default when it is absent)
    bool Has(const char* key) const { return m_vars.count(ape::HashName(key)) != 0; }
    float Float(const char* key, float def) const { return Has(key) ? Float(key) : def; }
    // a bool var ("true" / "false", or a number: not 0); the registered default when absent
    bool Bool(const char* key, bool def) const {
        const auto it = m_strings.find(ape::HashName(key));
        if (it == m_strings.end()) return Has(key) ? Float(key) != 0 : def;
        std::string v = it->second;
        for (char& c : v) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (v == "true") return true;
        if (v == "false") return false;
        return Float(key) != 0;
    }
    // a value as written (Entity.ElJefe.Tower1Pattern "SEQFSSEWFSEQFW", Stage1 "Burst6")
    std::string String(const char* key, const std::string& def = {}) const {
        const auto it = m_strings.find(ape::HashName(key));
        return it == m_strings.end() ? def : it->second;
    }

    // a colour var (Game.Color.Safehouse "#ffbf00ff", FUN_004883e0's table); false when absent
    bool Colour(const char* key, uint8_t out[4]) const {
        const auto it = m_colours.find(ape::HashName(key));
        if (it == m_colours.end()) return false;
        for (int i = 0; i < 4; ++i) out[i] = it->second[size_t(i)];
        return true;
    }

private:
    std::map<uint32_t, std::array<float, 3>> m_vars;
    std::map<uint32_t, std::array<uint8_t, 4>> m_colours;
    std::map<uint32_t, std::string> m_strings;
};

}  // namespace cane::sly4
