// Sly 3's power-up / gadget table and the Sly 2 <-> Sly 3 item ids (items3.h).

#include "game/items3.h"

#include "disc.h"
#include "../platform/platform.h"

#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <optional>
#include <set>
#include <string_view>

#include <nlohmann/json.hpp>

namespace sly3
{
namespace
{
// Sly 2 id -> Sly 3 id, paired by name (Sly 2's table 0x2BCD00 +0x14 and Sly 3's 0x343098 +0x1C in the two games'
// English text; s3-decomp 2026-11-10). 0..4 are the table's unnamed entries (the same in both); Sly 2's 6 (held) is
// Sly 3's 5. Sly 2 items with no Sly 3 twin: 5, 9 Snooze Bomb, 16 Turnbuckle Launch, 18 Atlas Strength, 25 Stealth
// Slide, 32 Tornado Strike, 35 Voltage Attack, 36 Long Toss, 38 Music Box, 39 Lightning Spin, 41 TOM, 42 Time Rush.
constexpr int c_aitem3[43] = {
    0, 1, 2, 3, 4, -1, 5,
    6,    // 7 Trigger Bomb
    14,   // 8 Size Destabilizer
    -1,   // 9 Snooze Bomb
    9,    // 10 Adrenaline Burst
    10,   // 11 Health Extractor
    11,   // 12 Hover Pack
    16,   // 13 Reduction Bomb
    22,   // 14 Temporal Lock
    21,   // 15 Fists of Flame
    -1,   // 16 Turnbuckle Launch
    19,   // 17 Juggernaut Throw
    -1,   // 18 Atlas Strength
    24,   // 19 Diablo Fire Slam
    18,   // 20 Berserker Charge
    20,   // 21 Guttural Roar
    23,   // 22 Raging Inferno Flop
    25,   // 23 Smoke Bomb
    26,   // 24 Combat Dodge
    -1,   // 25 Stealth Slide
    8,    // 26 Alarm Clock
    27,   // 27 Paraglide
    28,   // 28 Silent Obliteration
    33,   // 29 Thief Reflexes
    29,   // 30 Feral Pounce
    30,   // 31 Mega Jump
    -1,   // 32 Tornado Strike
    31,   // 33 Knockout Dive
    12,   // 34 Insanity Strike
    -1,   // 35 Voltage Attack
    -1,   // 36 Long Toss
    15,   // 37 Rage Bomb
    -1,   // 38 Music Box
    -1,   // 39 Lightning Spin
    32,   // 40 Shadow Power (Sly 3's Shadow Power Level 1)
    -1,   // 41 TOM
    -1,   // 42 Time Rush
};

int32_t S32(uint32_t va) { return int32_t(g_disc.U32Elf(va)); }

ITEM3 OriginalItem3(int id3)
{
    ITEM3 r;
    if (id3 < 0 || id3 >= C_ITEM) return r;
    const uint32_t va = VA_ITEMS + CB_ITEM * uint32_t(id3);
    r.use = S32(va);
    r.chr = S32(va + 0x4);
    r.price = S32(va + 0x8);
    r.cost = S32(va + 0xC);
    r.drain = S32(va + 0x10);
    r.episode = S32(va + 0x14);
    r.page = S32(va + 0x18);
    r.name = S32(va + 0x1C);
    r.desc = S32(va + 0x20);
    r.fmt = S32(va + 0x24);
    return r;
}

using Json = nlohmann::json;

struct GadgetOverride
{
    std::optional<int> price;
    std::optional<int> cost;
    std::optional<int> drain;
};

std::array<GadgetOverride, C_ITEM> s_gadgetOverrides;

constexpr const char* kPrice = "price";
constexpr const char* kCost = "powerCost";
constexpr const char* kDrain = "powerDrainPerSecond";
constexpr int kMaxPower = 100;
constexpr int kMaxPrice = 9999;

bool FNamedGadget(const ITEM3& item)
{
    return item.name > 0 && item.chr >= CHR3_SLY && item.chr <= CHR3_MURRAY;
}

bool FEditGadgetCost(const ITEM3& item)
{
    return (item.use == 1 || item.use == 2) && item.cost > 0;
}

bool FReadGadgetInteger(const Json& value, int lo, int hi, int& out)
{
    if (value.is_number_unsigned())
    {
        const auto n = value.get<Json::number_unsigned_t>();
        if (n < static_cast<unsigned>(lo) || n > static_cast<unsigned>(hi)) return false;
        out = static_cast<int>(n);
        return true;
    }
    if (!value.is_number_integer()) return false;
    const auto n = value.get<Json::number_integer_t>();
    if (n < lo || n > hi) return false;
    out = static_cast<int>(n);
    return true;
}

std::string ParseGadgetOverride(const std::string& path, const ITEM3& item, GadgetOverride& result)
{
    // One small file per stock gadget. Bound the read independently of reported file size.
    constexpr std::size_t kMaxBytes = 4096;
    std::array<char, kMaxBytes + 1> bytes;
    std::ifstream in(cane::path(path), std::ios::binary);
    if (!in) return "could not open configuration";
    in.read(bytes.data(), bytes.size());
    if (in.bad() || !in.eof()) return "could not read configuration or it exceeds 4096 bytes";

    bool duplicate = false;
    std::set<std::string> keys;
    const auto checkKeys = [&](int depth, Json::parse_event_t event, Json& value) {
        if (depth == 1 && event == Json::parse_event_t::key)
            duplicate |= !keys.insert(value.get<std::string>()).second;
        return true;
    };
    const Json json = Json::parse(bytes.data(), bytes.data() + in.gcount(), checkKeys, false);
    if (duplicate) return "duplicate field";
    if (!json.is_object()) return "expected a JSON object";
    int schema;
    if (!json.contains("schema") || !FReadGadgetInteger(json.at("schema"), 1, 1, schema))
        return "expected integer schema 1";
    if (json.size() == 1) return "no gadget values set";

    for (const auto& [key, value] : json.items())
    {
        if (key == "schema") continue;
        int n;
        if (key == kPrice && item.price > 0 && FReadGadgetInteger(value, 1, kMaxPrice, n))
            result.price = n;
        else if (key == kCost && FEditGadgetCost(item) && FReadGadgetInteger(value, 0, kMaxPower, n))
            result.cost = n;
        else if (key == kDrain && item.use == 1 && FReadGadgetInteger(value, 0, kMaxPower, n))
            result.drain = n;
        else
            return "invalid or unsupported field: " + key.substr(0, 60);
    }
    return {};
}

Json GadgetValues(const ITEM3& item)
{
    return {{kPrice, item.price}, {kCost, item.cost}, {kDrain, item.drain}};
}

std::map<int, const Json*> GadgetLabels(const Json& text)
{
    std::map<int, const Json*> labels;
    if (!text.is_object() || !text.contains("strings") || !text["strings"].is_array()) return labels;
    for (const Json& row : text["strings"])
    {
        int id;
        if (row.is_object() && row.contains("id") && FReadGadgetInteger(row["id"], 0, 0x7FFF, id))
            labels.emplace(id, &row);
    }
    return labels;
}

std::string GadgetLabel(const std::map<int, const Json*>& labels, int id, const char* language)
{
    const auto row = labels.find(id);
    if (row == labels.end()) return {};
    const auto text = row->second->find(language);
    return text != row->second->end() && text->is_string() ? text->get<std::string>() : std::string();
}

Json LoadGadgetLabels()
{
    auto root = cane::path(g_disc.Path());
    if (!g_disc.FConverted()) root = root.parent_path();
    const auto path = root / "Worlds" / "dvd_menu" / "World" / "Text.json";
    std::error_code error;
    if (const auto size = std::filesystem::file_size(path, error); error || size > 8 * 1024 * 1024) return {};
    std::ifstream in(path, std::ios::binary);
    return in ? Json::parse(in, nullptr, false) : Json();
}
}  // namespace

void LoadGadgetOverrides(const std::map<std::string, std::string>& files)
{
    s_gadgetOverrides = {};
    constexpr std::string_view folder = "Gadgets/";
    constexpr std::string_view extension = ".json";
    for (auto it = files.lower_bound(std::string(folder)); it != files.end() && it->first.starts_with(folder); ++it)
    {
        const auto& [rel, path] = *it;
        if (!rel.ends_with(extension) || rel.size() <= folder.size() + extension.size()) continue;
        const std::string_view idText = std::string_view(rel).substr(folder.size(), rel.size() - folder.size() - extension.size());
        if (idText.find('/') != std::string_view::npos) continue;  // Custom definitions are in their own subdirectories.
        int id = -1;
        const auto [end, error] = std::from_chars(idText.data(), idText.data() + idText.size(), id);
        if (error != std::errc{} || end != idText.data() + idText.size() || id < 0 || id >= C_ITEM || idText != std::to_string(id))
        {
            std::fprintf(stderr, "mods: %s: expected a stock gadget id\n", rel.c_str());
            continue;
        }

        const ITEM3 original = OriginalItem3(id);
        GadgetOverride replacement;
        const std::string reason = FNamedGadget(original) ? ParseGadgetOverride(path, original, replacement)
                                                        : "not a named stock gadget";
        if (!reason.empty())
        {
            std::fprintf(stderr, "mods: %s: %s\n", rel.c_str(), reason.c_str());
            continue;
        }
        s_gadgetOverrides[id] = replacement;
    }
}

ITEM3 Item3(int id3)
{
    ITEM3 item = OriginalItem3(id3);
    if (id3 < 0 || id3 >= C_ITEM) return item;
    const GadgetOverride& patch = s_gadgetOverrides[id3];
    item.price = patch.price.value_or(item.price);
    item.cost = patch.cost.value_or(item.cost);
    item.drain = patch.drain.value_or(item.drain);
    return item;
}

int ListGadgets()
{
    const Json text = LoadGadgetLabels();
    const auto labels = GadgetLabels(text);
    // The legacy converter wrote disc language IDs as enum names. PAL English has disc ID 1 (French enum)
    // and PAL Dutch ID 7 (Danish enum). Newer "sly3-text" exports already write the corrected names.
    const bool legacyPal = g_disc.Region() == DISCREGION::Europe && text.is_object() && text.contains("format")
                           && text["format"] == "sly2-text";
    const char* english = legacyPal ? "French" : "English";
    const char* dutch = legacyPal ? "Danish" : "Dutch";

    Json gadgets = Json::array();
    for (int id = 0; id < C_ITEM; ++id)
    {
        const ITEM3 original = OriginalItem3(id);
        if (!FNamedGadget(original)) continue;
        Json editable = Json::array();
        if (original.price > 0) editable.push_back(kPrice);
        if (FEditGadgetCost(original)) editable.push_back(kCost);
        if (original.use == 1) editable.push_back(kDrain);
        const char* actor = original.chr == CHR3_SLY ? "Sly" : original.chr == CHR3_BENTLEY ? "Bentley" : "Murray";
        gadgets.push_back({{"id", id}, {"character", original.chr}, {"actor", actor}, {"use", original.use},
                           {"nameTextId", original.name}, {"descriptionTextId", original.desc},
                           {"name", GadgetLabel(labels, original.name, english)},
                           {"description", GadgetLabel(labels, original.desc, english)},
                           {"nameNl", GadgetLabel(labels, original.name, dutch)},
                           {"descriptionNl", GadgetLabel(labels, original.desc, dutch)},
                           {"original", GadgetValues(original)}, {"effective", GadgetValues(Item3(id))},
                           {"editable", std::move(editable)}});
    }
    const char* region = g_disc.Region() == DISCREGION::Europe ? "Europe" : g_disc.Region() == DISCREGION::Japan ? "Japan" : "USA";
    const std::string output = Json{{"schema", 1}, {"region", region}, {"gadgets", std::move(gadgets)}}.dump();
    std::printf("sly3-gadgets:%s\n", output.c_str());
    return 0;
}

int Item3FromItem2(int id2)
{
    if (id2 >= ITEM2_SLY3) return id2 - ITEM2_SLY3 < C_ITEM ? id2 - ITEM2_SLY3 : -1;
    return id2 >= 0 && id2 < int(sizeof(c_aitem3) / sizeof(c_aitem3[0])) ? c_aitem3[id2] : -1;
}

int Item2FromItem3(int id3)
{
    if (id3 < 0 || id3 >= C_ITEM) return -1;
    for (int i = 0; i < int(sizeof(c_aitem3) / sizeof(c_aitem3[0])); ++i)
        if (c_aitem3[i] == id3) return i;
    return ITEM2_SLY3 + id3;
}

int Kind2FromChr3(int chr3)
{
    switch (chr3)
    {
    case CHR3_SLY: return 7;
    case CHR3_BENTLEY: return 8;
    case CHR3_MURRAY: return 9;
    default: return chr3;
    }
}

bool FItem2Valid(int id2) { return Item3FromItem2(id2) >= 0; }
}  // namespace sly3
