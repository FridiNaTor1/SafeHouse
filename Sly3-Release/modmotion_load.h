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
#include <type_traits>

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
constexpr size_t maxClips = 64;

inline Json document(const std::string& data)
{
    check(!data.empty() && data.size() <= limit);
    // All formats are shallow. Reject repeated members instead of silently
    // interpreting only the last copy of e.g. a region, clip ID or track list.
    std::vector<std::set<std::string>> fields;
    return Json::parse(data, [&](int depth, Json::parse_event_t event, Json& value) {
        check(depth <= 8);
        if (event == Json::parse_event_t::object_start) fields.emplace_back();
        if (event == Json::parse_event_t::key)
            check(!fields.empty() && fields.back().insert(value.get<std::string>()).second);
        if (event == Json::parse_event_t::object_end) {
            check(!fields.empty());
            fields.pop_back();
        }
        return true;
    });
}

inline Overlay clip(const Json& json, std::string_view region, bool precise = false)
{
    check(json.is_object() && json.size() == (precise ? 5u : 7u));
    number(json.at("v"), precise ? 3 : 1, precise ? 3 : 1);
    Overlay o{};
    if (!precise) {
        o.aseg = number(json.at("aseg"), 1, std::numeric_limits<int>::max());
        o.hash = hash(json.at("hash"));
    }
    o.ticks = number(json.at("ticks"), 1, 3600);
    o.slots = number(json.at("slots"), 1, 512);
    const auto& targets = json.at("targets");
    check(targets.is_array() && targets.size() >= 1 && targets.size() <= 2);
    std::set<std::string> regions;
    for (const auto& entry : targets) {
        const auto& t = precise ? entry.at("site") : entry;
        check(t.is_object() && t.size() == 6);
        const auto key = t.at("region").get<std::string>();
        check((key == "Europe" || key == "USA") && regions.emplace(key).second);
        Target target{number(t.at("world"), 0, 65535), number(t.at("group"), 0, 65535),
                      number(t.at("oid"), 1, std::numeric_limits<int>::max()), number(t.at("cid"), 0x33, 0x43),
                      hash(t.at("owner"))};
        if (precise) {
            check(entry.is_object() && entry.size() == 4);
            const int id = number(entry.at("aseg"), 1, std::numeric_limits<int>::max());
            const int offset = number(entry.at("bodyOffset"), 13, 8 * 1024 * 1024 - 1);
            auto digest = hash(entry.at("hash"));
            if (key == region) {
                o.aseg = id;
                o.hash = std::move(digest);
                o.bodyOffset = size_t(offset);
            }
        }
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

inline Overlay parse(const std::string& data, std::string_view region)
{
    return clip(document(data), region);
}

inline void validateId(const std::string& id)
{
    check(!id.empty() && id.size() <= 80 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos);
}

// Parsing is also used by the launcher. No active overlays are modified here.
inline std::vector<Overlay> decode(const cane::mods::Manifest& pkg, const std::string& data, std::string_view region)
{
    check(pkg.game == "sly3" && pkg.formatVersion == 1);
    validateId(pkg.id);
    const int version = number(pkg.extra.at("motion_overlay"), 1, 3);
    if (region == "Europe v1.00") region = "Europe";
    std::vector<Overlay> result;
    if (version == 1) {
        result.push_back(parse(data, region));
        return result;
    }

    const auto json = document(data);
    check(json.is_object() && json.size() == 2);
    number(json.at("v"), version, version);
    const bool precise = version == 3;
    const auto& clips = json.at("motions");
    check(clips.is_array() && clips.size() >= (precise ? 1u : 2u) && clips.size() <= maxClips);
    const auto& targets = clips.front().at("targets");
    check(targets.is_array() && !targets.empty() && targets.size() == pkg.regions.size() && targets.size() <= 2);
    const auto site = [&](const Json& t) -> const Json& { return precise ? t.at("site") : t; };
    for (size_t i = 0; i < targets.size(); ++i)
        check(site(targets[i]).at("region") == pkg.regions[i] && (i == 0 || pkg.regions[i - 1] < pkg.regions[i]));
    std::set<int> ids;
    std::array<std::set<int>, 2> offsets;
    std::array<int, 512> parents;
    parents.fill(-2);
    result.reserve(clips.size());
    for (const auto& entry : clips) {
        auto item = clip(entry, region, precise);
        const auto& local = entry.at("targets");
        if (precise) {
            check(local.size() == targets.size());
            for (size_t i = 0; i < targets.size(); ++i) {
                check(site(local[i]) == site(targets[i]));
                check(offsets[i].insert(local[i].at("bodyOffset").get<int>()).second);
            }
        } else check(ids.insert(item.aseg).second && local == targets);
        check(result.empty() || item.slots == result.front().slots);
        for (const auto& track : item.tracks) {
            int& parent = parents[track.slot];
            check(parent == -2 || parent == track.parent);
            parent = track.parent;
        }
        result.push_back(std::move(item));
    }
    return result;
}
} // namespace input

// Resolve every replacement and reserve before the first write. A malformed
// final clip or insufficient room cannot replace an earlier package partially.
inline void install(std::vector<Overlay> pending)
{
    static_assert(std::is_nothrow_move_constructible_v<Overlay> && std::is_nothrow_move_assignable_v<Overlay>);
    input::check(!pending.empty() && pending.size() <= input::maxClips);
    std::array<size_t, input::maxClips> positions{};
    size_t count = active.size();
    input::check(count <= input::maxClips);
    std::array<bool, input::maxClips> claimed{};
    for (size_t i = 0; i < pending.size(); ++i) {
        const auto& o = pending[i];
        size_t old = active.size();
        for (size_t j = 0; j < active.size(); ++j) {
            const auto& item = active[j];
            const auto& a = item.target; const auto& b = o.target;
            if (claimed[j] || item.aseg != o.aseg || a.world != b.world || a.group != b.group ||
                a.oid != b.oid || a.cid != b.cid || a.owner != b.owner || item.hash != o.hash ||
                (item.bodyOffset && o.bodyOffset && item.bodyOffset != o.bodyOffset)) continue;
            // An unqualified legacy replacement must never pick one of two
            // identical but independently addressed active siblings.
            input::check(old == active.size());
            old = j;
        }
        if (old == active.size()) positions[i] = count++;
        else { positions[i] = old; claimed[old] = true; }
    }
    input::check(count <= input::maxClips);
    active.reserve(count);
    static uint64_t nextSet = 0;
    const uint64_t set = pending.size() > 1 ? ++nextSet : 0;
    for (size_t i = 0; i < pending.size(); ++i) {
        pending[i].setId = set;
        const bool append = positions[i] == active.size();
        if (append) active.push_back(std::move(pending[i]));
        else active[positions[i]] = std::move(pending[i]);
        trace(append ? "loaded" : "replaced", active[positions[i]]);
    }
}

inline void load(const cane::mods::Manifest& pkg, std::string_view region)
{
    if (pkg.game != "sly3" || pkg.formatVersion != 1 || !pkg.extra.contains("motion_overlay")) return;
    try {
        input::number(pkg.extra.at("motion_overlay"), 1, 3);
        namespace fs = std::filesystem;
        auto path = pkg.filesDir();
        const auto id = pkg.id;
        input::validateId(id);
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
        install(input::decode(pkg, data, region));
    } catch (const std::exception&) {
        std::fprintf(stderr, "motion-overlay invalid package id=%s\n", pkg.id.c_str());
    }
}
} // namespace sly3::motion
