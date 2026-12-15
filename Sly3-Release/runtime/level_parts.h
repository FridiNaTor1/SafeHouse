#pragma once

#include "library.h"
#include "../guest_package.h"
#include "../worldparts.h"
#include <algorithm>
#include <set>
#include <string_view>

namespace slyforge::library {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr size_t levelFileLimit = 8 * 1024 * 1024;
constexpr size_t levelTotalLimit = 12 * 1024 * 1024;

inline std::string foldedPath(std::string path) {
    for (char& ch : path)
        if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
    return path;
}

// Paths here are always relative to files/. Both the leading directory and
// the index filename must name the same world, with the original spelling.
inline void parseLevelParts(Package& pkg, const Json& list) {
    auto check = preflight::Reader::require;
    check(list.is_array() && !list.empty() && list.size() <= 16, "invalid level part count");
    std::set<std::string> paths;
    for (const auto& entry : list) {
        check(entry.is_object() && entry.size() == 5 && entry.at("format").is_number_integer() &&
              entry.at("format") == 3 && entry.at("record").is_number_integer() &&
              entry.at("record") >= 1 && entry.at("record") <= 999, "invalid level part metadata");
        LevelPart part;
        part.record = entry.at("record").get<int>();
        part.index = entry.at("index").get<std::string>();
        part.path = entry.at("path").get<std::string>();
        part.fnv64 = entry.at("fnv64").get<std::string>();
        check(part.fnv64.size() == 16 && part.fnv64.find_first_not_of("0123456789abcdef") == std::string::npos,
              "invalid level fingerprint");
        check(part.path.size() <= 240 && part.index.size() <= 240 && part.path.starts_with("Worlds/") &&
              part.path.ends_with("/Objects.bin"), "invalid level path");
        const auto slash = part.path.find('/', 7);
        const auto code = part.path.substr(7, slash-7);
        constexpr std::string_view chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
        const std::string root = "Worlds/" + code + "/";
        check(!code.empty() && code.find_first_not_of(chars) == code.npos &&
              part.index == root + code + ".world.json" && part.path.starts_with(root + "World/"),
              "invalid level index or world code");
        auto folder = std::string_view(part.path);
        folder.remove_prefix(root.size() + 6);
        check(folder.size() >= 5 + sizeof("/Objects.bin") - 1, "missing level group");
        folder.remove_suffix(sizeof("/Objects.bin") - 1);
        check(folder.substr(0,3).find_first_not_of("0123456789") == folder.npos && folder[3] == ' ' &&
              folder.substr(4).find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == folder.npos,
              "invalid level group");
        part.group = (folder[0]-'0')*100 + (folder[1]-'0')*10 + (folder[2]-'0');
        check((pkg.levelParts.empty() || pkg.levelParts.back().path < part.path) &&
              paths.insert(foldedPath(part.path)).second, "duplicate or unordered level path");
        for (const auto& other : pkg.levelParts) {
            if (other.record == part.record || foldedPath(other.index) == foldedPath(part.index))
                check(other.record == part.record && other.index == part.index && other.fnv64 == part.fnv64,
                      "inconsistent level source");
        }
        pkg.levelParts.push_back(std::move(part));
    }
}

inline void checkLevelBytes(const std::vector<uint8_t>& bytes) {
    auto check = preflight::Reader::require;
    check(bytes.size() >= 2 && bytes.size() <= levelFileLimit, "invalid Objects.bin size");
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
    for (const auto& part : pkg.levelParts) pending.insert(part.index);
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
    return occupied.contains(foldedPath(part.path)) || occupied.contains(index) ||
           occupied.contains(name + ".brx") || occupied.contains(root.substr(0,root.size()-1) + ".brx") ||
           occupied.contains(root + "world/groups.bin");
}
} // namespace slyforge::library
