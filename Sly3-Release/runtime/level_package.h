#pragma once
// Shared by the game and the launcher's ZIP importer. A level is a closed,
// data-only document. It never grants access to the guest or overlay loaders.
#include "level_npc_plan.h"
#include "../mod_atmosphere_io.h"
#include "../../platform/mod_config.h"
#include "../../platform/mod_package.h"
#include <regex>
#include <optional>

namespace cane::mods::levels {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using config::require;
inline constexpr size_t manifestLimit = 512 * 1024, levelLimit = 64 * 1024;
inline constexpr size_t atmosphereLimit = 16 * 1024;
// User-created test worlds have an isolated coordinate space inside v_ext.
inline constexpr int stagingRecord = 3;
inline constexpr auto folder = "files/SlyForge/Levels/";

inline std::string payload(const std::string& id) { return folder + id + "/LevelDesign.json"; }
inline std::string atmospherePath(const std::string& id) { return folder + id + "/atmosphere.json"; }

inline Json parse(const std::string& bytes) {
    using Event = Json::parse_event_t;
    std::vector<std::set<std::string>> keys;
    return Json::parse(bytes, [&](int depth, Event event, Json& value) {
        require(depth <= 8, "SlyForge level JSON nested too deeply.");
        if (event == Event::object_start) keys.emplace_back();
        if (event == Event::object_end) keys.pop_back();
        if (event == Event::key)
            require(keys.back().insert(value.get<std::string>()).second, "Duplicate SlyForge level JSON field.");
        return true;
    });
}

inline bool validLevelId(std::string id) {
    if (!validId(id) || id.back() == '.' ||
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != id.npos) return false;
    for (char& c : id) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    const auto base = id.substr(0, id.find('.'));
    return !id.ends_with(".disabled") && base != "con" && base != "prn" && base != "aux" && base != "nul" &&
           !(base.size() == 4 && (base.starts_with("com") || base.starts_with("lpt")) && base[3] >= '0' && base[3] <= '9');
}

// JSON parsing has already verified UTF-8. Match Studio's UTF-16 length
// limits, including supplementary characters and non-ASCII whitespace.
inline bool validText(const Json& value, bool description = false) {
    const auto& text = value.get_ref<const std::string&>();
    size_t units = 0;
    bool visible = false;
    for (size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        unsigned cp = first;
        if (first >= 128) {
            int n = first < 224 ? 1 : first < 240 ? 2 : 3;
            cp &= 0x3f >> n;
            while (n--) cp = (cp << 6) | (text.at(i++) & 0x3f);
        }
        units += cp > 0xffff ? 2 : 1;
        if (cp < 32 || (cp >= 127 && cp <= 159)) {
            if (!description || (cp != '\t' && cp != '\r' && cp != '\n')) return false;
        }
        if (cp != 32 && cp != 0xa0 && cp != 0x1680 && (cp < 0x2000 || cp > 0x200a) &&
            cp != 0x2028 && cp != 0x2029 && cp != 0x202f && cp != 0x205f && cp != 0x3000) visible = true;
    }
    return description ? units <= 16000 : visible && units <= 120;
}

inline std::string validateManifest(const std::string& bytes, const std::string& region) {
    require(bytes.size() <= manifestLimit && (region == "Europe" || region == "USA"), "This level requires Sly 3 Europe or USA.");
    const auto j = parse(bytes);
    const auto one = [](const Json& n) { return n.is_number_integer() && n == 1; };
    require(j.is_object() && j.size() == 11 && j.at("format") == kFormat && one(j.at("format_version")) &&
            j.at("game") == "sly3" && j.at("category") == "world" && one(j.at("level_design")),
            "Invalid SlyForge level manifest.");
    const auto& regions = j.at("regions");
    require(regions == Json::array({"Europe", "USA"}) || regions == Json::array({"USA", "Europe"}),
            "A SlyForge level must support both Europe and USA.");
    const auto id = j.at("id").get<std::string>();
    const auto version = j.at("version").get<std::string>();
    static const std::regex semver(R"((0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(-[0-9A-Za-z-]+(\.[0-9A-Za-z-]+)*)?(\+[0-9A-Za-z-]+(\.[0-9A-Za-z-]+)*)?)");
    require(validLevelId(id) && version.size() <= 64 && std::regex_match(version, semver) &&
            validText(j.at("name")) && validText(j.at("author")) && validText(j.at("description"), true),
            "Invalid SlyForge level ID, version or description.");
    return id;
}

struct Design {
    bool sea = false;
    std::array<std::string, 64> rows;
    int x = 0, y = 0;
    level_npcs::Plan plan;
    std::optional<slyforge::Atmosphere> environment;
};

inline slyforge::Atmosphere decodeAtmosphere(const std::string& bytes) {
    require(!bytes.empty() && bytes.size() <= atmosphereLimit && bytes.find('\0') == std::string::npos,
            "Missing or oversized atmosphere.json.");
    const auto data = parse(bytes);
    slyforge::Atmosphere profile;
    require(data.is_object() && data.at("version").is_number_integer() && data.at("world").is_number_integer() &&
            slyforge::atmosphere_file::decode(data, stagingRecord, profile) &&
            profile.waterOid == 0 && profile.waterGroup == -1, "Invalid atmosphere for a generated level.");
    // Only the checked fields are accepted. A generated map never targets a campaign object.
    size_t known = 2 + size_t(data.contains("waterAreas"));
    slyforge::atmosphere_file::fields(profile, [&](const char* key, const auto&, double, double) {
        known += size_t(data.contains(key));
    });
    require(known == data.size(), "Unknown generated level atmosphere setting.");
    return profile;
}

inline Design decode(const std::string& bytes) {
    require(!bytes.empty() && bytes.size() <= levelLimit, "Missing or oversized LevelDesign.json.");
    const auto data = parse(bytes);
    require(data.is_object() && data.size() == 5 && data.at("version").is_number_integer() && data.at("version") == 1 &&
            (data.at("base") == "water" || data.at("base") == "empty"), "Unsupported level format.");
    Design next;
    next.sea = data.at("base") == "water";
    const auto& rows = data.at("land");
    require(rows.is_array() && rows.size() == 64, "Expected 64 level rows.");
    for (size_t y = 0; y < 64; ++y) {
        const auto& row = rows[y].get_ref<const std::string&>();
        require(row.size() == 64 && row.find_first_not_of(".#X") == std::string::npos, "Invalid level row.");
        next.rows[y] = row;
    }
    auto ground = [&](int x, int y) { return unsigned(x) < 64 && unsigned(y) < 64 && next.rows[y][x] == '#'; };
    const auto& start = data.at("spawn");
    auto valid = [](const Json& n) { return n.is_number_integer() && n >= 0 && n < 64; };
    require(start.is_object() && start.size() == 2 && valid(start.at("x")) && valid(start.at("y")), "Invalid level spawn.");
    next.x = start.at("x");
    next.y = start.at("y");
    require(ground(next.x, next.y), "The player must start on clear land.");
    std::string why;
    if (!level_npcs::validate(data.at("npcs"), ground, next.plan, why, next.x, next.y)) throw std::runtime_error(why);
    return next;
}

inline std::string read(const fs::path& file, size_t limit) {
    config::safePath(file);
    require(fs::is_regular_file(file) && fs::hard_link_count(file) == 1 && fs::file_size(file) <= limit,
            "Missing, linked or oversized SlyForge level file.");
    std::ifstream input(file, std::ios::binary);
    std::string bytes(limit + 1, '\0');
    input.read(bytes.data(), bytes.size());
    require(input.eof() && !input.bad() && input.gcount() > 0, "Cannot read SlyForge level.");
    bytes.resize(size_t(input.gcount()));
    return bytes;
}

// Only the selected, enabled folder is eligible. No recursive search or
// package-supplied path. Check ancestors before reading either file.
inline Design installed(const fs::path& dir, const std::string& region, bool loose = false) {
    require(dir.is_absolute() && dir == dir.lexically_normal(), "Use the absolute SlyForge level package directory.");
#ifdef _WIN32
    const auto drive = dir.root_name().native();
    require(drive.size() == 2 && drive.back() == L':', "A local SlyForge level is required.");
    const auto type = GetDriveTypeW(dir.root_path().c_str());
    require(type == DRIVE_FIXED || type == DRIVE_REMOVABLE || type == DRIVE_RAMDISK, "A local SlyForge level is required.");
#endif
    const auto id = validateManifest(read(dir / kManifestName, manifestLimit), region);
    // The existing --mod-package test shortcut also accepts a staging
    // folder named Package. Installed folders must always match the ID.
    require(dir.filename() == id || (loose && dir.filename() == "Package" && dir.parent_path().filename() != kPackagesFolder),
            "The installed level is disabled or its folder differs from the package ID.");
    const auto file = dir / pathOf(payload(id));
    auto design = decode(read(file, levelLimit));
    const auto atmosphere = dir / pathOf(atmospherePath(id));
    for (auto part = file; part != dir; part = part.parent_path()) {
        for (const auto& entry : fs::directory_iterator(part.parent_path())) {
            if (entry.path() == atmosphere) {
                design.environment = decodeAtmosphere(read(atmosphere, atmosphereLimit));
                continue;
            }
            require(entry.path() == part || entry.path() == dir / kManifestName, "Unexpected file in a SlyForge level package.");
        }
    }
    return design;
}
} // namespace cane::mods::levels
