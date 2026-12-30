#pragma once

#include "library.h"
#include "../guest_package.h"
#include "../worldparts.h"
#include <algorithm>
#include <map>
#include <set>
#include <string_view>

namespace slyforge::library {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr size_t levelFileLimit = 8 * 1024 * 1024;
constexpr size_t placementFileLimit = 10 * 1024 * 1024;
constexpr size_t groupTableLimit = 256 * 1024;
constexpr unsigned maxPlacements = 64;
constexpr size_t levelTotalLimit = 12 * 1024 * 1024;

inline std::string foldedPath(std::string path) {
    for (char& ch : path)
        if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
    return path;
}

// Logical paths are always relative to the disc. Both the leading directory and
// the index filename must name the same world, with the original spelling.
inline void parseLevelSet(Package& pkg, const Json& list, const std::string& edition) {
    auto check = preflight::Reader::require;
    const size_t first = pkg.levelParts.size();
    check(list.is_array() && !list.empty() && first + list.size() <= 16, "invalid level part count");
    std::set<std::string> paths;
    for (const auto& entry : list) {
        check(entry.is_object() && entry.size() == 5 && entry.at("format").is_number_integer() &&
              entry.at("format") == 3 && entry.at("record").is_number_integer() &&
              entry.at("record") >= 1 && entry.at("record") <= 999, "invalid level part metadata");
        LevelPart part;
        part.edition = edition;
        part.record = entry.at("record").get<int>();
        part.index = entry.at("index").get<std::string>();
        part.path = entry.at("path").get<std::string>();
        part.fnv64 = entry.at("fnv64").get<std::string>();
        check(part.fnv64.size() == 16 && part.fnv64.find_first_not_of("0123456789abcdef") == std::string::npos,
              "invalid level fingerprint");
        check(part.path.size() <= 240 && part.index.size() <= 240 && part.packagePath().size() <= 256 &&
              part.path.starts_with("Worlds/") &&
              (part.path.ends_with("/Objects.bin") || part.path.ends_with("/World/Groups.bin")), "invalid level path");
        const auto slash = part.path.find('/', 7);
        const auto code = part.path.substr(7, slash-7);
        constexpr std::string_view chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
        const std::string root = "Worlds/" + code + "/";
        check(!code.empty() && code.find_first_not_of(chars) == code.npos &&
              part.index == root + code + ".world.json" && part.path.starts_with(root + "World/"),
              "invalid level index or world code");
        if (part.path == root + "World/Groups.bin") {
            part.group = -1; // paired capacity table, never an object group
        } else {
            check(part.path.ends_with("/Objects.bin"), "invalid level group path");
            auto folder = std::string_view(part.path);
            folder.remove_prefix(root.size() + 6);
            check(folder.size() >= 5 + sizeof("/Objects.bin") - 1, "missing level group");
            folder.remove_suffix(sizeof("/Objects.bin") - 1);
            check(folder.substr(0,3).find_first_not_of("0123456789") == folder.npos && folder[3] == ' ' &&
                  folder.substr(4).find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == folder.npos,
                  "invalid level group");
            part.group = (folder[0]-'0')*100 + (folder[1]-'0')*10 + (folder[2]-'0');
        }
        check((pkg.levelParts.size() == first || pkg.levelParts.back().path < part.path) &&
              paths.insert(foldedPath(part.path)).second, "duplicate or unordered level path");
        for (size_t i = first; i < pkg.levelParts.size(); ++i) {
            const auto& other = pkg.levelParts[i];
            if (other.record == part.record || foldedPath(other.index) == foldedPath(part.index))
                check(other.record == part.record && other.index == part.index && other.fnv64 == part.fnv64,
                      "inconsistent level source");
        }
        pkg.levelParts.push_back(std::move(part));
    }
    for (size_t i = first; i < pkg.levelParts.size(); ++i) {
        const auto& table = pkg.levelParts[i];
        if (table.group != -1) continue;
        check(std::count_if(pkg.levelParts.begin()+first,pkg.levelParts.end(),
                  [&](const auto& part) { return part.index == table.index && part.group >= 0; }) == 1,
              "Groups.bin requires exactly one matching Objects.bin");
    }
}

inline void parseLevelParts(Package& pkg, const Json& parts) {
    if (!parts.is_object()) return parseLevelSet(pkg,parts,{});
    preflight::Reader::require(parts.size() == 2 && parts.contains("Europe") && parts.contains("USA"),
                               "expected Europe and USA level parts");
    // Keep the order of the physical filenames, regardless of JSON property order.
    for (const char* edition : {"Europe","USA"}) parseLevelSet(pkg,parts.at(edition),edition);
}

inline size_t levelReadLimit(const Package& pkg, const LevelPart& part) {
    if (part.group == -1) return groupTableLimit;
    for (const auto& table : pkg.levelParts)
        if (table.group == -1 && table.edition == part.edition && table.index == part.index) return placementFileLimit;
    return levelFileLimit;
}

inline void checkLevelBytes(const std::vector<uint8_t>& bytes, size_t limit = levelFileLimit) {
    auto check = preflight::Reader::require;
    check(bytes.size() >= 2 && bytes.size() <= limit, "invalid Objects.bin size");
    const unsigned count = bytes[0] | (unsigned(bytes[1]) << 8);
    // Signed 16-bit count followed by at least 13 header bytes per object.
    check(count <= 32767 && 2 + count * 13 <= bytes.size(), "invalid Objects.bin count");
}

// Supplied only by the converted-disc reader. The index is read from the
// original extraction, never the loose mod layer or a package's files/ tree.
struct LevelSource {
    fs::path installation;
    const Json* manifest{};
    bool (*validObjects)(const LevelPart&){};
};

namespace placement {
using Bytes = std::vector<uint8_t>;
// Each caller bounds the complete record before inspecting its fields.
inline unsigned u16(const Bytes& data, size_t i) {
    return unsigned(data[i]) | (unsigned(data[i+1]) << 8);
}
inline uint32_t u32(const Bytes& data, size_t i) {
    return uint32_t(u16(data,i)) | (uint32_t(u16(data,i+2)) << 16);
}
inline size_t tableOffset(const Bytes& data) {
    auto check = preflight::Reader::require;
    size_t pos = 0;
    for (int prefix = 0; prefix < 2; ++prefix) {
        check(pos < data.size(), "invalid group prefix");
        const auto count = data[pos++];
        for (int n = 0; n < count; ++n) {
            check(pos + 6 <= data.size(), "invalid group prefix item");
            pos += 6 + 4 * data[pos+5];
        }
    }
    check(pos + 2 <= data.size(), "missing group count");
    const auto rows = u16(data,pos);
    check(rows > 0 && rows <= 32767 && data.size() == pos + 2 + rows * 88, "invalid group table size");
    return pos + 2;
}

inline void checkPair(const LevelPart& table, const LevelPart& objects, const Json& index, const LevelSource& source) {
    auto check = preflight::Reader::require;
    const auto& groups = index.at("groups");
    const auto& group = groups.at(objects.group);
    check(group.value("level",false), "new proxies require the original level object group");
    const auto& data = objects.bytes;
    auto expected = ReadGuestFile(source.installation / table.path, groupTableLimit);
    const auto first = tableOffset(expected);
    check(expected.size() == table.bytes.size() && u16(expected,first-2) == groups.size(), "group table mismatch");

    const auto stock = ReadGuestFile(source.installation / objects.path, placementFileLimit);
    checkLevelBytes(stock, placementFileLimit);
    const unsigned original = u16(stock,0);
    check(data.size() > stock.size() && u16(data,0) > original, "missing new proxy records");
    const unsigned added = u16(data,0) - original;
    check(added <= maxPlacements && data.size() - stock.size() == added * 79,
          "only appended placement proxies can change group capacity");

    // The converter lists the exact record spans, excluding the final Align(16)
    // padding. The editor appends BEFORE that padding and changes the count.
    const Json* level = nullptr;
    bool foundTable = false;
    std::set<int> populated;
    for (const auto& entry : index.at("parts")) {
        const auto& kind = entry.at("kind");
        if (kind == "groups" || entry.value("file","") == "World/Groups.bin") {
            check(!foundTable && kind == "groups" && entry.at("file") == "World/Groups.bin" &&
                  entry.at("size") == expected.size() && entry.value("format","bin") == "bin" && !entry.contains("hex"),
                  "group index mismatch");
            foundTable = true;
        }
        if (kind != "objects") continue;
        const int row = entry.at("group").get<int>();
        if (row == objects.group) level = &entry;
        if (entry.contains("objects") && entry.at("objects").is_array() && !entry.at("objects").empty())
            populated.insert(row);
    }
    check(foundTable && level && level->at("size") == stock.size() && level->at("objects").is_array() &&
          level->at("objects").size() == original, "missing original placement metadata");
    size_t pos = 2;
    for (const auto& object : level->at("objects")) {
        const size_t size = object.at("size").get<size_t>();
        check(object.at("offset") == pos && size >= 13 && size <= stock.size() - pos, "invalid original object span");
        pos += size;
    }
    check(stock.size() - pos < 16 && std::equal(stock.begin()+2,stock.begin()+pos,data.begin()+2) &&
          std::equal(stock.begin()+pos,stock.end(),data.begin()+pos+added*79),
          "shared placements cannot be combined with edits to original objects or padding");

    std::set<uint32_t> ids;
    std::map<uint32_t,unsigned> increments;
    for (unsigned n = 0; n < added; ++n, pos += 79) {
        const uint32_t oid = u32(data,pos+3), target = u32(data,pos+13);
        check(data[pos] == 0 && u16(data,pos+1) == 8 && oid > 0 && oid <= INT32_MAX &&
              ids.insert(oid).second && u16(data,pos+7) == 0xffff && u32(data,pos+9) == 66 &&
              target > 0 && target <= INT32_MAX && data[pos+17] == 0 && u16(data,pos+18) == 0xffff &&
              u32(data,pos+68) == 255 && data[pos+72] == 0 && u32(data,pos+73) == 2 && u16(data,pos+77) == 0,
              "invalid appended placement proxy");
        for (size_t j = pos+20; j < pos+68; j += 4)
            check((u32(data,j) & 0x7f800000u) != 0x7f800000u, "non-finite proxy matrix");
        ++increments[target];
    }
    for (const auto& entry : index.at("parts")) {
        if (entry.at("kind") != "objects") continue;
        check(entry.contains("objects") && entry.at("objects").is_array(), "missing source object IDs");
        for (const auto& obj : entry.at("objects"))
            check(!ids.contains(obj.at("oid").get<uint32_t>()), "placement ID already used by the world");
    }

    // Derive the entire approved table from installed bytes, never trusting
    // names, flags, sizes, prefix lists or counts supplied by the package.
    std::set<uint32_t> applied;
    for (size_t row = 0; row < groups.size(); ++row) {
        const size_t base = first + row * 88;
        const auto id = u32(expected,base+72);
        const auto found = increments.find(id);
        if (found == increments.end()) continue;
        const auto count = u32(expected,base+80);
        check(applied.insert(id).second && groups.at(row).at("index") == row && !groups.at(row).value("level",false) &&
              populated.contains(int(row)) && u32(expected,base+64) == 0 && count > 0 &&
              count <= uint32_t(INT32_MAX) - found->second, "invalid or ambiguous shared group");
        for (unsigned b = 0; b < 4; ++b) expected[base+80+b] = uint8_t((count+found->second) >> (8*b));
    }
    check(applied.size() == increments.size() && expected == table.bytes,
          "Groups.bin differs from the exact per-proxy capacity increase");
}
} // namespace placement

inline void checkLevelSource(const Package& pkg, const char* region, const LevelSource& source) {
    auto check = preflight::Reader::require;
    check(!source.installation.empty() && source.manifest && source.validObjects,
          "level patch requires an extracted installation");
    const auto& manifest = *source.manifest;
    check(manifest.at("game") == "sly3" && manifest.at("format") == "sly3-files" &&
          manifest.at("format_version").is_number_integer() && manifest.at("format_version") == 3 &&
          manifest.at("region") == region && manifest.at("worlds").is_array() && manifest.at("files").is_array(),
          "incompatible level installation");
    std::set<std::string> pending;
    for (const auto& part : pkg.levelParts) {
        check(part.edition.empty() || part.edition == region, "wrong level edition");
        pending.insert(part.index);
    }
    for (const auto& file : manifest.at("files")) {
        if (file.value("kind", "") == "world" && file.value("layout", "") == "parts")
            pending.erase(file.at("path").get_ref<const std::string&>());
    }
    check(pending.empty(), "missing converted level");

    std::string previous, root;
    Json index;
    for (const auto& part : pkg.levelParts) {
        if (part.index != previous) {
            root = part.index.substr(0, part.index.rfind('/') + 1);
            const auto code = root.substr(7,root.size()-8);
            bool found = false;
            for (const auto& world : manifest.at("worlds")) {
                if (world.at("record") != part.record && world.value("path","") != part.index) continue;
                check(!found && world.at("record").is_number_integer() && world.at("record") == part.record &&
                      world.at("code") == code && world.at("path") == part.index, "wrong or ambiguous level record");
                found = true;
            }
            check(found, "missing level record");
            index = GuestJson(ReadGuestFile(source.installation / part.index, levelFileLimit));
            check(index.at("format") == SLY2_WORLD_PARTS_FORMAT && index.at("version").is_number_integer() &&
                  index.at("version") == SLY2_WORLD_PARTS_VERSION && index.at("fnv64") == part.fnv64 &&
                  index.at("groups").is_array() && index.at("parts").is_array(), "level index mismatch");
            previous = part.index;
        }
        if (part.group == -1) {
            const auto objects = std::find_if(pkg.levelParts.begin(),pkg.levelParts.end(),
                [&](const auto& candidate) { return candidate.index == part.index && candidate.group >= 0; });
            check(objects != pkg.levelParts.end(), "missing paired Objects.bin");
            placement::checkPair(part,*objects,index,source);
            continue;
        }
        const auto file = part.path.substr(root.size());
        const auto& group = index.at("groups").at(part.group);
        check(group.at("index").is_number_integer() && group.at("index") == part.group &&
              group.at("folder") == file.substr(0,file.rfind('/')), "level group mismatch");
        bool found = false;
        for (const auto& entry : index.at("parts")) {
            if (entry.value("file","") != file &&
                !(entry.at("kind") == "objects" && entry.contains("group") && entry.at("group") == part.group)) continue;
            check(!found && entry.at("kind") == "objects" && entry.at("group").is_number_integer() &&
                  entry.at("group") == part.group && entry.at("file") == file && entry.value("format","bin") == "bin" &&
                  !entry.contains("hex"), "level part mismatch");
            found = true;
        }
        const auto stock = source.installation / part.path;
        SafeGuestPath(stock);
        check(found && fs::is_regular_file(stock) && source.validObjects(part), "missing or invalid level objects");
    }
}

inline bool levelConflict(const LevelPart& part, const std::set<std::string>& occupied) {
    const auto index = foldedPath(part.index);
    const auto root = index.substr(0,index.rfind('/')+1);
    const auto name = index.substr(0,index.size()-sizeof(".world.json")+1);
    if (part.group == -1) {
        const auto prefix = root + "world/";
        const auto first = occupied.lower_bound(prefix);
        if (first != occupied.end() && first->starts_with(prefix)) return true;
    }
    return occupied.contains(foldedPath(part.path)) || occupied.contains(index) ||
           occupied.contains(name + ".brx") || occupied.contains(root.substr(0,root.size()-1) + ".brx") ||
           occupied.contains(root + "world/groups.bin");
}
} // namespace slyforge::library
