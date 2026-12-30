#pragma once

#include "modmotion.h"
#include "../platform/mod_package.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>

namespace sly3::motion {
namespace input {
using Json = nlohmann::json;
inline void check(bool valid)
{
    if (!valid) throw std::invalid_argument("invalid motion overlay");
}
inline int number(const Json& value, int lo, int hi)
{
    check(value.is_number_integer());
    const double n = value.get<double>();
    check(n >= lo && n <= hi);
    return static_cast<int>(n);
}
inline float scalar(const Json& value, float lo, float hi)
{
    check(value.is_number());
    const float v = value.get<float>();
    check(std::isfinite(v) && v >= lo && v <= hi);
    return v;
}
inline std::string hash(const Json& value)
{
    const std::string text = value.get<std::string>();
    check(text.size() == 64 && text.find_first_not_of("0123456789abcdef") == std::string::npos);
    return text;
}
constexpr size_t limit = 1u << 20;
inline Overlay parse(const std::string& data, std::string_view region)
{
    check(!data.empty() && data.size() <= limit);
    // Reject excessively nested input before constructing the DOM.
    const auto json = Json::parse(data, [](int depth, Json::parse_event_t, Json&) {
        check(depth <= 8);
        return true;
    });
    check(json.is_object() && json.size() == 7);
    number(json.at("v"), 1, 1);
    Overlay o{};
    o.aseg = number(json.at("aseg"), 1, std::numeric_limits<int>::max());
    o.ticks = number(json.at("ticks"), 1, 3600);
    o.slots = number(json.at("slots"), 1, 512);
    o.hash = hash(json.at("hash"));
    const auto& targets = json.at("targets");
    check(targets.is_array() && targets.size() >= 1 && targets.size() <= 2);
    std::set<std::string> regions;
    for (const auto& t : targets) {
        check(t.is_object() && t.size() == 6);
        const auto key = t.at("region").get<std::string>();
        check((key == "Europe" || key == "USA") && regions.emplace(key).second);
        Target target{number(t.at("world"), 0, 65535), number(t.at("group"), 0, 65535),
                      number(t.at("oid"), 1, std::numeric_limits<int>::max()), number(t.at("cid"), 0x33, 0x43),
                      hash(t.at("owner"))};
        if (key == region) o.target = std::move(target);
    }
    check(!o.target.owner.empty());
    const auto& tracks = json.at("tracks");
    check(tracks.is_array() && !tracks.empty() && tracks.size() <= 512);
    std::set<std::pair<int, Kind>> used;
    size_t total = 0;
    for (const auto& t : tracks) {
        check(t.is_object() && t.size() == 5);
        Track track{};
        track.slot = number(t.at("slot"), 0, o.slots - 1);
        track.parent = number(t.at("parent"), -1, track.slot - 1);
        const auto type = t.at("kind").get<std::string>();
        check(type == "translation" || type == "rotation" || type == "scale");
        track.kind = type == "translation" ? Kind::translation : type == "rotation" ? Kind::rotation : Kind::scale;
        check(used.emplace(track.slot, track.kind).second);
        const bool rotation = track.kind == Kind::rotation, scale = track.kind == Kind::scale;
        track.step = t.at("step").get<bool>();
        const auto& keys = t.at("keys");
        total += keys.size();
        check(keys.is_array() && keys.size() >= 2 && total <= 16384);
        for (const auto& k : keys) {
            check(k.is_array() && k.size() == (rotation ? 5u : 4u));
            Key key{scalar(k[0], 0, float(o.ticks)), {}};
            check(track.keys.empty() || key.tick > track.keys.back().tick);
            float norm2 = 0;
            for (size_t i = 1; i < k.size(); ++i) {
                const auto f = scalar(k[i], scale ? .05f : rotation ? -1.001f : -5000.f,
                                      scale ? 20.f : rotation ? 1.001f : 5000.f);
                key.value[i - 1] = f;
                norm2 += f * f;
            }
            if (rotation) check(std::abs(norm2 - 1.f) < .001f);
            track.keys.push_back(key);
        }
        o.tracks.push_back(std::move(track));
    }
    return o;
}
} // namespace input

inline void load(const cane::mods::Manifest& pkg, std::string_view region)
{
    if (pkg.game != "sly3" || pkg.formatVersion != 1 || !pkg.extra.contains("motion_overlay")) return;
    try {
        input::number(pkg.extra.at("motion_overlay"), 1, 1);
        namespace fs = std::filesystem;
        auto path = pkg.filesDir();
        const auto id = pkg.id;
        input::check(!id.empty() && id.size() <= 80 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos);
        input::check(!fs::is_symlink(path));
        for (const auto* part : {"SlyForge", "Animations", id.c_str(), "Motion.json"}) {
            path /= part;
            input::check(!fs::is_symlink(path));
        }
        input::check(fs::is_regular_file(path));
        const auto size = fs::file_size(path);
        input::check(size > 0 && size <= input::limit);
        std::string data(static_cast<size_t>(size), '\0');
        std::ifstream file(path, std::ios::binary);
        input::check(bool(file.read(data.data(), std::streamsize(size))) && file.peek() == EOF);
        auto o = input::parse(data, region);
        const auto old = std::find_if(active.begin(), active.end(), [&](const Overlay& item) {
            const auto& a = item.target; const auto& b = o.target;
            return item.aseg == o.aseg && a.world == b.world && a.group == b.group &&
                   a.oid == b.oid && a.cid == b.cid && a.owner == b.owner && item.hash == o.hash;
        });
        if (old == active.end()) {
            input::check(active.size() < 64);
            active.push_back(std::move(o));
            trace("loaded", active.back());
        } else {
            *old = std::move(o);
            trace("replaced", *old);
        }
    } catch (const std::exception&) {
        std::fprintf(stderr, "motion-overlay invalid package id=%s\n", pkg.id.c_str());
    }
}
} // namespace sly3::motion
