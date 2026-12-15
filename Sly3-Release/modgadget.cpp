#include "modgadget.h"

#include "gadget_audio.h"
#include "gadget_attachment.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "rigid_pose.h"
#endif
#include "langstore.h"
#include "region.h"
#include "../platform/platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string_view>

#include <nlohmann/json.hpp>
#include "../platform/mod_config.h"

namespace sly3
{
namespace
{
using Json = nlohmann::json;
std::vector<MODGADGET> s_definitions;
const char* const s_folder = "Gadgets/Definitions";
constexpr std::array<std::string_view, LANG_Max> s_gameLocales =
    {"en", "fr", "it", "de", "es", "nl", "pt", "da", "fi", "no", "sv", "ja", "ko", "zh"};

bool FLocale(std::string_view code)
{
    if (code.size() < 2 || code.size() > 35) return false;
    std::size_t part = 0;
    bool primary = true;
    for (const char ch : code)
    {
        if (ch == '-')
        {
            if (part < (primary ? 2 : 1)) return false;
            primary = false;
            part = 0;
        }
        else
        {
            if (++part > 8 || !((ch >= 'a' && ch <= 'z') || (!primary && ch >= '0' && ch <= '9')))
                return false;
        }
    }
    return part >= (primary ? 2 : 1);
}

#if SLY_LEGACY_GADGETS
bool FLocalId(std::string_view id)
{
    const auto letterOrDigit = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    return !id.empty() && id.size() <= 48 && letterOrDigit(id.front()) && letterOrDigit(id.back()) &&
           std::all_of(id.begin(), id.end(), [&](char c) { return letterOrDigit(c) || c == '-'; });
}

#endif
std::string TextField(const Json& json, const char* field, std::size_t limit)
{
    const auto& text = json.at(field).get_ref<const std::string&>();
    const bool plain = std::none_of(text.begin(), text.end(), [](unsigned char ch) { return ch <= 0x1F || ch == 0x7F || ch == '&'; });
    if (text.empty() || text.size() > limit || !plain || text.find_first_not_of(' ') == std::string::npos)
        throw std::runtime_error(std::string("invalid plain text field ") + field);
    return text;
}

struct NumericField
{
    const char* name;
    float MODGADGET::*member;
    double minimum, maximum;
};

constexpr NumericField s_numbers[] = {
    {"fuelCapacity", &MODGADGET::fuelCapacity, 1, 1000},
    {"fuelPerSecond", &MODGADGET::fuelPerSecond, 0.1, 1000},
    {"fuelRecoveryPerSecond", &MODGADGET::fuelRecoveryPerSecond, 0, 1000},
    {"heatPerSecond", &MODGADGET::heatPerSecond, 0.1, 1000},
    {"heatRecoveryPerSecond", &MODGADGET::heatRecoveryPerSecond, 0.1, 1000},
    {"liftAcceleration", &MODGADGET::liftAcceleration, 100, 10000},
    {"maxRiseSpeed", &MODGADGET::maxRiseSpeed, 50, 3000},
};
struct SoundField { const char* name; int MODGADGET::*member; };
constexpr SoundField s_sounds[] = {
    {"startSound", &MODGADGET::startSound},
    {"stopSound", &MODGADGET::stopSound},
    {"overheatSound", &MODGADGET::overheatSound},
};
struct SoundFileField
{
    const char* field;
    const char* event;
    std::shared_ptr<const MODGADGETSOUND> MODGADGET::*member;
};
constexpr SoundFileField s_soundFiles[] = {
    {"startSoundFile", "start", &MODGADGET::startClip},
    {"stopSoundFile", "stop", &MODGADGET::stopClip},
    {"overheatSoundFile", "overheat", &MODGADGET::overheatClip},
};

std::array<float, 3> AttachmentVector(const Json& values, float limit)
{
    if (!values.is_array() || values.size() != 3) throw std::runtime_error("expected three attachment coordinates");
    std::array<float, 3> result{};
    for (std::size_t index = 0; index < result.size(); ++index)
    {
        if (!values[index].is_number()) throw std::runtime_error("attachment coordinates must be numbers");
        const double value = values[index].get<double>();
        if (!std::isfinite(value) || std::abs(value) > limit) throw std::runtime_error("attachment coordinate out of range");
        result[index] = static_cast<float>(value);
    }
    return result;
}

std::shared_ptr<const MODGADGETATTACHMENT> ReadAttachment(const Json& data, const std::filesystem::path& definition,
                                                       const std::string& key, bool scripted)
{
    const auto filename = scripted ? "attachment.glb" : cane::utf8(definition.stem()) + ".glb";
    if (!data.is_object() || data.size() != 5 || data.at("file") != filename
        || !data.at("joint").is_number_integer() || !data.at("scale").is_number())
        throw std::runtime_error("invalid gadget attachment definition");
    const auto rawJoint = data.at("joint");
    const double joint = rawJoint.get<double>();
    const double scale = data.at("scale").get<double>();
    if (joint < 0 || joint > 255 || !std::isfinite(scale) || scale < 0.05 || scale > 4)
        throw std::runtime_error("attachment joint or scale out of range");
    const auto offset = AttachmentVector(data.at("offset"), 3);
    const auto rotation = AttachmentVector(data.at("rotation"), 360);
    std::string error;
    auto attached = ReadGadgetAttachment(definition.parent_path() / "Models" / cane::path(filename),
                                         static_cast<int>(joint), offset, rotation, static_cast<float>(scale), error);
    if (!attached) std::fprintf(stderr, "mods: gadget %s attachment: %s\n", key.c_str(), error.c_str());
    return attached;
}

MODGADGET ReadDefinition(const std::filesystem::path& path, const std::string& key, bool scripted = false)
{
    constexpr std::size_t kMaxBytes = 8192;
    std::array<char, kMaxBytes + 1> bytes;
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("could not open definition");
    in.read(bytes.data(), bytes.size());
    if (in.bad() || !in.eof()) throw std::runtime_error("could not read definition or exceeds 8192 bytes");
    std::vector<std::set<std::string>> seen;
    const auto checkKeys = [&](int, Json::parse_event_t event, Json& value) {
        if (event == Json::parse_event_t::object_start) seen.emplace_back();
        if (event == Json::parse_event_t::object_end) seen.pop_back();
        if (event == Json::parse_event_t::key && !seen.back().insert(value.get<std::string>()).second)
            throw std::runtime_error("duplicate field");
        return true;
    };
    Json json = Json::parse(bytes.data(), bytes.data() + in.gcount(), checkKeys);
    if (scripted)
        cane::mods::config::apply(json, path.parent_path().parent_path().parent_path().parent_path(), false);
    if (!json.is_object() || !json.contains("schema") || !json["schema"].is_number_integer() || json["schema"] != 1)
        throw std::runtime_error("expected integer gadget definition schema 1");
    const char* role = "ability";
#if SLY_LEGACY_GADGETS
    if (!scripted) role = "jetpack";
#endif
    if (json.at("behavior") != role) throw std::runtime_error("unsupported gadget behavior");
    MODGADGET def;
    def.key = key;
    def.name = TextField(json, "name", 48);
    def.description = TextField(json, "description", 180);
    std::size_t known = 4;
    if (scripted && json.contains("character")) {
        def.characterKey = TextField(json, "character", 71);
        const std::string_view character = def.characterKey;
        if (character != "sly" && character != "bentley" && character != "murray" &&
            !(character.starts_with("custom:") && character.size() > 7 && character.size() <= 71 &&
              character.substr(7) != "stock" &&
              character.substr(7).find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == character.npos))
            throw std::runtime_error("invalid ability character");
        ++known;
    }
    for (const NumericField& field : s_numbers)
    {
        const auto it = json.find(field.name);
        if (it == json.end()) continue;
        ++known;
        if (!it->is_number()) throw std::runtime_error(std::string("expected number for ") + field.name);
        const double n = it->get<double>();
        if (!std::isfinite(n) || n < field.minimum || n > field.maximum)
            throw std::runtime_error(std::string("out of range: ") + field.name);
        def.*field.member = static_cast<float>(n);
    }
    for (const SoundField& field : s_sounds)
    {
        const auto it = json.find(field.name);
        if (it == json.end()) continue;
        ++known;
        const bool validSound = it->is_number_unsigned() ? it->get<uint64_t>() <= 65535 :
            it->is_number_integer() && it->get<int64_t>() >= 0 && it->get<int64_t>() <= 65535;
        if (!validSound) throw std::runtime_error(std::string("out of range: ") + field.name);
        def.*field.member = it->get<int>();
    }
    for (const auto& field : s_soundFiles)
    {
        const auto it = json.find(field.field);
        if (it == json.end()) continue;
        ++known;
        const auto expected = scripted
            ? (std::string(field.event) == "overheat" ? "limit.wav" : std::string(field.event) + ".wav")
            : cane::utf8(path.stem()) + "-" + field.event + ".wav";
        if (!it->is_string() || it->get_ref<const std::string&>() != expected)
            throw std::runtime_error(std::string("invalid package WAV for ") + field.field);
    }
    for (const auto& [field, member] : {std::pair{"showFuelPercent", &MODGADGET::showFuelPercent},
                                       std::pair{"showHeatMeter", &MODGADGET::showHeatMeter}})
    {
        const auto it = json.find(field);
        if (it == json.end()) continue;
        ++known;
        if (!it->is_boolean()) throw std::runtime_error(std::string("expected boolean for ") + field);
        def.*member = it->get<bool>();
    }
    if (const auto it = json.find("localized"); it != json.end())
    {
        ++known;
        if (!it->is_object() || it->size() > 20) throw std::runtime_error("expected up to 20 gadget localizations");
        for (const auto& [locale, text] : it->items())
        {
            if (!FLocale(locale) || !text.is_object() || text.size() != 2)
                throw std::runtime_error("invalid gadget localization: " + locale);
            def.localized.emplace(locale, MODGADGETTEXT{TextField(text, "name", 48), TextField(text, "description", 180)});
        }
    }
    const auto attachment = json.find("attachment");
    if (attachment != json.end()) ++known;
    if (known != json.size()) throw std::runtime_error("unexpected gadget definition field");
    if (attachment != json.end()) def.attachment = ReadAttachment(*attachment, path, key, scripted);
    for (const auto& field : s_soundFiles)
    {
        if (const auto it = json.find(field.field); it != json.end())
        {
            std::string error;
            def.*field.member = ReadGadgetSound(path.parent_path() / "Audio" / cane::path(it->get<std::string>()), error);
            if (!(def.*field.member))
                std::fprintf(stderr, "mods: gadget %s %s: %s\n", key.c_str(), field.field, error.c_str());
        }
    }
    return def;
}
}

#ifdef SLY_RUNTIME_BEHAVIOR
int RegisterGuestGadget(const std::filesystem::path& files, const std::string& key,
                        const slyforge::behavior::PartLayout* layout)
{
    const bool scripted = key.ends_with(":ability");
    const char* filename = "ability.json";
    if (!scripted) {
#if SLY_LEGACY_GADGETS
        if (!key.ends_with(":jetpack")) return -1;
        filename = "jetpack.json";
#else
        std::fprintf(stderr, "sly-runtime: %s requires a behavior.2 ability package\n", key.c_str());
        return -1;
#endif
    }
    if (GadgetDefinitionId(key) >= 0 || s_definitions.size() >= MODGADGET_MAX) return -1;
    const auto path = files / s_folder / cane::path(key.substr(0, key.find(':'))) / filename;
    try {
        auto gadget = ReadDefinition(path, key, scripted);
        gadget.binding = scripted ? GadgetBinding::GuestV2 : GadgetBinding::GuestV1;
        if (!gadget.attachment) throw std::runtime_error("invalid guest attachment");
        if (layout)
        {
            if (!scripted) throw std::runtime_error("part poses require an ability");
            gadget.pose = BindGadgetPose(*gadget.attachment, *layout);
        }
        s_definitions.push_back(std::move(gadget));
        return MODGADGET_FIRST + int(s_definitions.size()) - 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sly-runtime: gadget %s: %s\n", key.c_str(), e.what());
        return -1;
    }
}
bool SetGuestAvailability(int id, bool registered, bool enabled)
{
    const auto* def = FindGadgetDefinition(id);
    if (!def || !def->usesGuestActions()) return false;
    auto& gadget = s_definitions[size_t(id - MODGADGET_FIRST)];
    gadget.registered = registered;
    gadget.enabled = registered && enabled;
    return true;
}
void RemoveGuestGadget(int id)
{
    if (!s_definitions.empty() && id == MODGADGET_FIRST + int(s_definitions.size()) - 1)
        s_definitions.pop_back();
    else SetGuestAvailability(id, false, false); // Never renumber live slots.
}
#endif

void ClearGadgetDefinitions() { s_definitions.clear(); }

void LoadGadgetDefinitions(const std::filesystem::path& packageFiles, const std::string& packageId)
{
    namespace fs = std::filesystem;
    const fs::path dir = packageFiles / s_folder / cane::path(packageId);
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
#if SLY_LEGACY_GADGETS
    std::vector<fs::path> paths;
    for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec))
        if (entry.is_regular_file(ec) && entry.path().extension() == ".json") paths.push_back(entry.path());
    std::sort(paths.begin(), paths.end());
    for (const fs::path& path : paths)
    {
        const std::string id = cane::utf8(path.stem());
        const std::string key = packageId + ":" + id;
        try
        {
            if (!FLocalId(id)) throw std::runtime_error("invalid gadget ID");
            MODGADGET gadget = ReadDefinition(path, key);
            const int existing = GadgetDefinitionId(key);
            if (existing >= 0) s_definitions[existing - MODGADGET_FIRST] = std::move(gadget);
            else if (s_definitions.size() < MODGADGET_MAX) s_definitions.push_back(std::move(gadget));
            else throw std::runtime_error("too many installed gadgets (maximum 12)");
            std::printf("mods: gadget %s\n", key.c_str());
        }
        catch (const std::exception& e) { std::fprintf(stderr, "mods: gadget %s: %s\n", key.c_str(), e.what()); }
    }
#else
    std::fprintf(stderr, "mods: %s contains legacy gadgets. Import its WASM ability package in SlyForge.\n",
                 packageId.c_str());
#endif
}

const std::vector<MODGADGET>& GadgetDefinitions() { return s_definitions; }
const MODGADGET* FindGadgetDefinition(int id)
{
    if (id < MODGADGET_FIRST) return nullptr;
    const std::size_t i = std::size_t(id - MODGADGET_FIRST);
    return i < s_definitions.size() ? &s_definitions[i] : nullptr;
}

int GadgetDefinitionId(const std::string& key)
{
    const auto pos = std::find_if(s_definitions.begin(), s_definitions.end(), [&](const MODGADGET& entry) { return entry.key == key; });
    return pos == s_definitions.end() ? -1 : MODGADGET_FIRST + int(pos - s_definitions.begin());
}

const MODGADGETTEXT& GadgetText(const MODGADGET& gadget)
{
    if (g_nLang >= LANG_Max && FStoreTextShown())
    {
        if (const char* code = SzLangStoreCode(g_nLang))
        {
            std::string locale = code;
            for (char& ch : locale)
                if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            const auto exact = gadget.localized.find(locale);
            if (exact != gadget.localized.end()) return exact->second;
            const auto base = gadget.localized.find(std::string_view(locale).substr(0, locale.find('-')));
            if (base != gadget.localized.end()) return base->second;
        }
    }
    const int lang = LangText();
    if (lang >= 0 && lang < LANG_Max)
    {
        const auto it = gadget.localized.find(s_gameLocales[lang]);
        if (it != gadget.localized.end()) return it->second;
    }
    return gadget;
}
}
