#pragma once

// A loaded world contains only its own episode's missions. These are the
// retail PAL / USA MISSIONs with a name in the six hubs. Each row comes
// from options 1364 (first task), 1401 (that task's world) and 1370 (name).
// Keep just the references. The player's disc supplies the actual strings.
#include "disc.h"
#include "langstore.h"
#include "region.h"
#include "textmod.h"
#include "platform.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace debugjobs3
{
struct Job
{
    int hub, oid, first, world, idPal, idUsa;
    int id() const { return g_disc.Region() == DISCREGION::Europe ? idPal : idUsa; }
};

inline constexpr Job jobs[] = {
    // v_ext
    { 3, 2085, 2086,  3, 4704, 4707},
    { 3, 2139, 2141,  3, 4710, 4713},
    { 3, 2168, 2171,  3, 4692, 4695},
    { 3, 2187, 2192,  3, 4706, 4709},
    { 3, 2230, 2237,  3, 4698, 4701},
    { 3, 2283, 2284,  3, 4700, 4703},
    { 3, 2329, 2331,  3, 4694, 4697},
    { 3, 2352, 2353,  3, 4696, 4699},
    { 3, 2419, 2422,  3, 4702, 4705},
    // o_ext
    { 8, 2577, 2578,  8, 4726, 4729},
    { 8, 2596, 2597,  8, 4714, 4717},
    { 8, 2623, 2627,  8, 4718, 4721},
    { 8, 2663, 1806,  8, 4728, 4731},
    { 8, 2695, 2704,  8, 4720, 4723},
    { 8, 2730, 2731,  8, 4712, 4715},
    { 8, 2780, 2786,  8, 4722, 4725},
    { 8, 2805, 2809,  8, 4716, 4719},
    { 8, 2843, 2845,  8, 4724, 4727},
    // h_ext
    {15, 2983, 2985, 16, 4740, 4743},
    {15, 3025, 3027, 15, 4732, 4735},
    {15, 3061, 3062, 15, 4730, 4733},
    {15, 3101, 3102, 15, 4734, 4737},
    {15, 3140, 3141, 15, 4742, 4745},
    {15, 3164, 3170, 15, 4744, 4747},
    {15, 3202, 3204, 15, 4746, 4749},
    {15, 3225, 3226, 15, 4738, 4741},
    {15, 3259, 3261, 15, 4736, 4739},
    // c_ext
    {23, 3381, 3383, 24, 4756, 4759},
    {23, 3449, 3451, 23, 4750, 4753},
    {23, 3509, 3514, 23, 4760, 4763},
    {23, 3540, 3543, 23, 4762, 4765},
    {23, 3584, 3585, 23, 4758, 4761},
    {23, 3629, 3632, 23, 4764, 4767},
    {23, 3672, 3673, 23, 4754, 4757},
    {23, 3684, 3685, 23, 4748, 4751},
    {23, 3712, 3713, 23, 4752, 4755},
    // p_ext
    {31, 3848, 3852, 31, 4776, 4779},
    {31, 3907, 3908, 31, 4774, 4777},
    {31, 3991, 3993, 31, 4780, 4783},
    {31, 4038, 4039, 31, 4772, 4775},
    {31, 4071, 4074, 32, 4778, 4781},
    {31, 4101, 4102, 32, 4768, 4771},
    {31, 4120, 4121, 32, 4766, 4769},
    {31, 4145, 4146, 32, 4770, 4773},
    // m_ext
    {35, 1797, 1798, 35, 4690, 4693},
    {35, 4327, 1841, 35, 4790, 4793},
    {35, 4369, 1842, 35, 4794, 4797},
    {35, 4396, 1843, 35, 4788, 4791},
    {35, 4412, 1844, 35, 4786, 4789},
    {35, 4436, 1845, 35, 4782, 4785},
    {35, 4479, 1846, 37, 4792, 4795},
    {35, 4505, 1847, 37, 4796, 4799},
    {35, 4544, 1848, 39, 4784, 4787},
};

inline constexpr int hubs[] = {3, 8, 15, 23, 31, 35};

using Labels = std::map<int, std::string>;

// Use the front end's language table without loading a second world into
// the running task system. Converted Text.json keys encode *disc* language
// IDs. PAL's key for English is "French", for Dutch it is "Danish", etc.
// Use the same translation as LoadTextFromBrx, then honour the text mods.
inline Labels readLabels()
{
    if (!g_disc.FConverted()) return {};
    if (g_disc.Region() != DISCREGION::Europe && g_disc.Region() != DISCREGION::Usa) return {};
    const auto path = cane::path(g_disc.Path()) / "Worlds" / "dvd_menu" / "World" / "Text.json";
    std::error_code ec;
    if (const auto size = std::filesystem::file_size(path, ec); ec || size > 8 * 1024 * 1024) return {};
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    const auto table = nlohmann::json::parse(in, nullptr, false);
    if (!table.is_object() || !table.contains("strings") || !table.at("strings").is_array()) return {};
    const char* key = nullptr;
    for (int i = 0; i < LANG_Max; ++i)
        if (LanguageFromDiscId(i) == LangWorld()) { key = SzLanguageModName(i); break; }
    if (!key) return {};
    std::vector<std::pair<int, std::string>> names;
    for (const auto& row : table.at("strings"))
    {
        if (!row.is_object() || !row.contains("id") || !row.at("id").is_number_integer()) continue;
        const int id = row.at("id").get<int>();
        bool namedJob = false;
        for (const auto& job : jobs)
            if (job.id() == id) { namedJob = true; break; }
        if (!namedJob) continue;
        const auto it = row.find(key);
        if (it != row.end() && it->is_string()) names.emplace_back(id, GameTextOfUtf8(it->get<std::string>()));
    }
    ApplyLanguageStoreText(names, false);
    ApplyLanguageStoreText(names, true);
    ApplyTextMods(names);
    Labels labels;
    for (auto& [id, name] : names)
        if (!name.empty()) labels.emplace(id, std::move(name));
    return labels;
}

inline const Labels& labels()
{
    static int language = -1;
    static Labels cached;
    if (language != g_nLang)
    {
        language = g_nLang;
        cached = readLabels();
    }
    return cached;
}
}  // namespace debugjobs3
