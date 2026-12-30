#include "modgadget.h"

#include "gadget_audio.h"
#include "gadget_attachment.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "actor.h"
#include "gadget.h"
#include "po.h"
#include "rigid_pose.h"
#include "runtime/behavior_bridge.h"
#include "runtime/gadget_api.h"
#include "sw.h"
#include "../tools/SlyForgeSDK/guest/include/sly/equipment.h"
#endif
#include "langstore.h"
#include "region.h"
#include "../platform/platform.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>

#include <nlohmann/json.hpp>
#include "../platform/mod_config.h"

namespace sly3
{
#ifdef SLY_RUNTIME_BEHAVIOR
// All alternatives are decoded from approved ability metadata at load time.
// The maps stay immutable while native menu cells refer to the current choice.
struct MODGADGETMENU
{
    using Style = slyforge::behavior::StyleResult;
    std::map<std::string, Style, std::less<>> icons;
    std::map<std::string, MODGADGETCAPTION, std::less<>> texts;
    const Style* icon{};
    const MODGADGETCAPTION* caption{};
    uint64_t handle{};

    void reset() { icon = nullptr; caption = nullptr; handle = 0; }
};
#endif

namespace
{
using Json = nlohmann::json;
// New packages can arrive while a live slot still references its definition.
// Append only, keeping both addresses and the indices used as native IDs stable.
std::deque<MODGADGET> s_definitions;
int AppendDefinition(MODGADGET&& gadget)
{
    if (s_definitions.size() > size_t(std::numeric_limits<int>::max() - MODGADGET_FIRST))
        throw std::overflow_error("gadget ID space exhausted");
    const int id = MODGADGET_FIRST + int(s_definitions.size());
    s_definitions.push_back(std::move(gadget));
    return id;
}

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

void ReadCaption(const Json& json, MODGADGETCAPTION& caption)
{
    caption.name = TextField(json, "name", 48);
    caption.description = TextField(json, "description", 180);
    if (const auto it = json.find("localized"); it != json.end())
    {
        if (!it->is_object() || it->size() > 20) throw std::runtime_error("expected up to 20 gadget localizations");
        for (const auto& [locale, text] : it->items())
        {
            if (!FLocale(locale) || !text.is_object() || text.size() != 2)
                throw std::runtime_error("invalid gadget localization: " + locale);
            caption.localized.emplace(locale, MODGADGETTEXT{TextField(text, "name", 48), TextField(text, "description", 180)});
        }
    }
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool MenuKey(std::string_view key)
{
    return !key.empty() && key.size() <= 31 &&
           key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == key.npos;
}

MODGADGETMENU::Style ReadIcon(const Json& data)
{
    if (!data.is_array() || data.empty() || data.size() > 20)
        throw std::runtime_error("expected 1 to 20 icon layers");
    MODGADGETMENU::Style icon{};
    for (const auto& polygon : data)
    {
        if (!polygon.is_object() || polygon.size() != 2) throw std::runtime_error("invalid icon layer");
        const auto color = TextField(polygon, "rgba", 8);
        const auto& points = polygon.at("points");
        if (color.size() != 8 || !points.is_array() || points.size() < 3 || points.size() > 7)
            throw std::runtime_error("expected RRGGBBAA and 3 to 7 icon points");
        auto& layer = icon.layers[icon.count++];
        const auto end = color.data() + color.size();
        const auto parsed = std::from_chars(color.data(), end, layer.rgba, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != end) throw std::runtime_error("invalid icon color");
        bool visible = false;
        for (const auto& point : points)
        {
            if (!point.is_array() || point.size() != 2 || !point[0].is_number_integer() ||
                !point[1].is_number_integer() || std::abs(point[0].get<double>()) > 36 ||
                std::abs(point[1].get<double>()) > 34) throw std::runtime_error("invalid icon point");
            auto& p = layer.corners[layer.count++];
            p.x = point[0].get<signed char>();
            p.y = point[1].get<signed char>();
            if (layer.count >= 3)
            {
                const auto a = layer.corners[0], b = layer.corners[layer.count - 2];
                visible |= (b.x - a.x) * (p.y - a.y) != (b.y - a.y) * (p.x - a.x);
            }
        }
        if (!visible) throw std::runtime_error("empty icon layer");
    }
    if (!slyforge::behavior::validIcon(icon.layers, icon.count)) throw std::runtime_error("invalid icon");
    return icon;
}

std::shared_ptr<MODGADGETMENU> ReadMenu(const Json& data)
{
    const auto& icons = data.at("icons");
    const auto& texts = data.at("texts");
    if (data.size() != 2 || !icons.is_object() || icons.empty() || icons.size() > 8 ||
        !texts.is_object() || texts.empty() || texts.size() > 8)
        throw std::runtime_error("expected 1 to 8 menu icons and text keys");
    auto menu = std::make_shared<MODGADGETMENU>();
    for (const auto& [key, layers] : icons.items())
    {
        if (!MenuKey(key)) throw std::runtime_error("invalid menu icon key");
        menu->icons.emplace(key, ReadIcon(layers));
    }
    for (const auto& [key, text] : texts.items())
    {
        if (!MenuKey(key) || !text.is_object() || text.size() != (text.contains("localized") ? 3u : 2u))
            throw std::runtime_error("invalid menu text entry");
        ReadCaption(text, menu->texts[key]);
    }
    return menu;
}
#endif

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
    ReadCaption(json, def);
    std::size_t known = 4 + json.count("localized");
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
#ifdef SLY_RUNTIME_BEHAVIOR
    if (scripted && json.contains("menu"))
    {
        if (def.characterKey.empty()) throw std::runtime_error("menu registration requires a character");
        def.menu = ReadMenu(json.at("menu"));
        def.registered = def.enabled = false;
        ++known;
    }
#endif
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
    if (GadgetDefinitionId(key) >= 0) return -1;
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
        return AppendDefinition(std::move(gadget));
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
    if (gadget.menu)
    {
        // A generic registerItem cannot invent or revive a private selection.
        if (registered && !gadget.menu->handle) return false;
        if (!registered) gadget.menu->reset();
    }
    gadget.registered = registered;
    gadget.enabled = registered && enabled;
    return true;
}
void ResetGuestRegistration(int id)
{
    const auto* def = FindGadgetDefinition(id);
    if (def && def->menu && SetGuestAvailability(id, false, false)) RefreshGuestGadgets();
}
const slyforge::behavior::StyleResult* GuestMenuStyle(const MODGADGET& gadget)
{
    return gadget.menu ? gadget.menu->icon : nullptr;
}
void RemoveGuestGadget(int id)
{
    if (!s_definitions.empty() && id == MODGADGET_FIRST + int(s_definitions.size() - 1))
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
            else AppendDefinition(std::move(gadget));
            std::printf("mods: gadget %s\n", key.c_str());
        }
        catch (const std::exception& e) { std::fprintf(stderr, "mods: gadget %s: %s\n", key.c_str(), e.what()); }
    }
#else
    std::fprintf(stderr, "mods: %s contains legacy gadgets. Import its WASM ability package in SlyForge.\n",
                 packageId.c_str());
#endif
}

const std::deque<MODGADGET>& GadgetDefinitions() { return s_definitions; }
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

const MODGADGETTEXT& GadgetText(const MODGADGET& definition)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    const MODGADGETCAPTION& gadget = definition.menu && definition.menu->caption
        ? *definition.menu->caption : static_cast<const MODGADGETCAPTION&>(definition);
#else
    const auto& gadget = definition;
#endif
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

#ifdef SLY_RUNTIME_BEHAVIOR
namespace slyforge::commands::gadgetApi {
namespace {
using sly::gadget::Registration;

template<size_t N> std::string_view selector(const char (&value)[N])
{
    const std::string_view bytes(value, N);
    const auto end = bytes.find('\0');
    if (end == bytes.npos || bytes.find_first_not_of('\0', end) != bytes.npos) return {};
    return bytes.substr(0, end);
}

// Check the authenticated definition and the actual player at both boundaries.
// No guest-controlled path, native item number or actor address is accepted.
Status select(int id, const Registration& request, uint64_t ticket)
{
    const auto key = selector(request.id), icon = selector(request.icon), text = selector(request.textKey);
    if (key.empty() || !sly3::MenuKey(icon) || !sly3::MenuKey(text)) return Status::Invalid;
    const auto* def = sly3::FindGadgetDefinition(id);
    if (!def || !def->usesGuestActions()) return Status::Stale;
    if (key != def->key) return Status::Denied;
    if (!def->menu) return Status::Unsupported;
    auto& menu = *def->menu;
    const auto image = menu.icons.find(icon);
    const auto caption = menu.texts.find(text);
    if (image == menu.icons.end() || caption == menu.texts.end()) return Status::Invalid;

    auto* player = g_psw ? PloPoCurrent(g_psw) : nullptr;
    if (!player || !player->fInWorld) return Status::NotReady;
    const auto character = ActorGadgetCharacter(PactorFromLo(player));
    if (character.empty()) return Status::NotReady;
    if (!def->matchesCharacter(character)) return Status::Conflict;
    if (!ticket) return Status::Ok;

    menu.icon = &image->second;
    menu.caption = &caption->second;
    menu.handle = ticket;
    sly3::SetGuestAvailability(id, true, true);
    RefreshGuestGadgets();
    return Status::Ok;
}
}

Status prepare(int gadget, const void* in, uint32_t n, uint32_t m, std::vector<uint8_t>& bytes)
{
    if (!in || n != sizeof(Registration) || m != sizeof(sly::gadget::Handle)) return Status::Invalid;
    Registration request;
    std::memcpy(&request, in, sizeof request);
    if (const auto rc = select(gadget, request, 0); rc != Status::Ok) return rc;
    const auto* first = static_cast<const uint8_t*>(in);
    bytes.assign(first, first + n);
    return Status::Ok;
}

Status commit(int gadget, const std::vector<uint8_t>& bytes, uint64_t ticket)
{
    if (!ticket || bytes.size() != sizeof(Registration)) return Status::Invalid;
    Registration request;
    std::memcpy(&request, bytes.data(), sizeof request);
    return select(gadget, request, ticket);
}

Status inspect(int gadget, const void* in, uint32_t n, void* out, uint32_t m)
{
    struct State { int32_t registered, enabled, available, slot; };
    if (!in || !out || n != sizeof(sly::gadget::Handle) || m != sizeof(State)) return Status::Invalid;
    uint64_t handle{};
    std::memcpy(&handle, in, sizeof handle);
    const auto* def = sly3::FindGadgetDefinition(gadget);
    if (!handle || !def || !def->registered || !def->menu || def->menu->handle != handle) return Status::Stale;
    const State state{1, def->enabled, GuestGadgetAllowed(gadget), GuestGadgetSlot(gadget)};
    std::memcpy(out, &state, sizeof state);
    return Status::Ok;
}
}
#endif
