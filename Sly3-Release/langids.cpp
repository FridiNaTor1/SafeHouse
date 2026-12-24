// See langids.h.
#include "langids.h"

#include "textids.h"

#include "../platform/install.h"
#include "../platform/platform.h"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using ojson = nlohmann::ordered_json;

namespace
{
constexpr const char* SZ_STAGING = "Dialog.renumbered";
constexpr const char* SZ_ENGLISH_UK = "English (UK)";

ojson JsonOf(const fs::path& path)
{
    std::ifstream in(path);
    if (!in) return ojson();
    ojson j = ojson::parse(in, nullptr, false, true);
    return j.is_discarded() ? ojson() : j;
}

bool FWriteAtomic(const fs::path& path, const ojson& j)
{
    const fs::path tmp = path.parent_path() / (cane::utf8(path.filename()) + ".partial");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << j.dump(1) << '\n';
        out.flush();
        if (!out) return false;
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    return !ec;
}

bool FUsaIds(const ojson& j) { return j.is_object() && j.value("ids", "") == SZ_LANGUAGE_IDS; }
bool FFromEurope(const ojson& j) { return j.is_object() && j.value("source", "").rfind("Europe", 0) == 0; }

bool FNumber(const std::string& s, int& n)
{
    if (s.empty() || s.size() > 6) return false;
    for (char c : s)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    n = std::stoi(s);
    return true;
}

// the file's name with its USA number (a dialog line "2057.flac"; a movie's sound "Movie 343.flac"); others as they are
std::string NameRenumbered(const std::string& name, bool fMovie)
{
    const auto dot = name.rfind('.');
    if (dot == std::string::npos) return name;
    std::string stem = name.substr(0, dot);
    if (fMovie && stem.rfind("Movie ", 0) != 0) return name;
    int id = 0;
    if (!FNumber(fMovie ? stem.substr(6) : stem, id)) return name;
    const int idUsa = fMovie ? sly3ids::IdMovieUsaOfEurope(id) : sly3ids::IdUsaOfEurope(IdEuropeOfOldFolder(id));
    return idUsa < 0 ? name : (fMovie ? "Movie " : "") + std::to_string(idUsa) + name.substr(dot);
}

// "3273.wav": a line the European disc has another recording of
bool FOwnTake(const std::string& name)
{
    int id = 0;
    return FNumber(name.substr(0, name.rfind('.')), id) && sly3ids::FLineRecordedAgain(id);
}

// {"<old number>": value} with USA ids; an id without a string on the USA disc is left out
ojson Renumbered(const ojson& old)
{
    std::map<int, ojson> mp;
    for (const auto& [k, v] : old.items())
        if (int id = 0; FNumber(k, id))
            if (const int idUsa = sly3ids::IdUsaOfEurope(IdEuropeOfOldFolder(id)); idUsa >= 0) mp[idUsa] = v;
    ojson out = ojson::object();
    for (const auto& [id, v] : mp) out[std::to_string(id)] = v;
    return out;
}

bool FHasFiles(const fs::path& dir)
{
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec))
        if (ec || !it->is_directory(ec)) return true;
    return false;
}

// Dialog/'s files under their new numbers in the staging folder beside it: every rename is final, so an interrupted
// run goes on with what is left.
// The European import kept its English lines in "English": the ones it has other recordings of than the USA disc go to
// "English (UK)" (langstore.h).
bool FStageDialog(const fs::path& dir)
{
    std::error_code ec;
    const fs::path from = dir / "Dialog", to = dir / SZ_STAGING;
    const fs::path dirOwn = dir.filename() == "English" ? dir.parent_path() / SZ_ENGLISH_UK / "Dialog" : fs::path();
    if (!fs::is_directory(from, ec)) return true;
    fs::create_directories(to, ec);
    if (ec) return false;
    std::vector<fs::path> afile;
    for (auto it = fs::recursive_directory_iterator(from, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) afile.push_back(it->path());
    if (ec) return false;
    for (const fs::path& path : afile)
    {
        const fs::path rel = path.lexically_relative(from);
        if (rel == "lengths.json")
        {
            const ojson lengths = Renumbered(JsonOf(path));
            if (!FWriteAtomic(to / rel, lengths)) return false;
            if (!dirOwn.empty())
            {
                fs::create_directories(dirOwn, ec);
                if (!FWriteAtomic(dirOwn / rel, lengths)) return false;
            }
            fs::remove(path, ec);
            if (ec) return false;
            continue;
        }
        const std::string name = NameRenumbered(cane::utf8(rel.filename()), false);
        const fs::path dst = (!dirOwn.empty() && FOwnTake(name) ? dirOwn : to) / rel.parent_path() / name;
        fs::create_directories(dst.parent_path(), ec);
        if (!ec) fs::rename(path, dst, ec);
        if (ec) return false;
    }
    return true;
}

bool FUpgradeFolder(const fs::path& dir, bool fText, bool fAudio)
{
    std::error_code ec;
    if (fText)
        if (ojson j = JsonOf(dir / "Text.json"); FFromEurope(j) && !FUsaIds(j) && j.contains("strings") && j["strings"].is_object())
        {
            j["ids"] = SZ_LANGUAGE_IDS;
            // (ten strings of the old numbering shared their number with another one and were not written: the import
            // adds them, langstore.cpp)
            j["incomplete"] = true;
            j["strings"] = Renumbered(j["strings"]);
            if (!FWriteAtomic(dir / "Text.json", j)) return false;
        }
    if (fAudio)
    {
        if (!FStageDialog(dir)) return false;
        if (fs::is_directory(dir / "Movies", ec))
        {
            std::vector<fs::path> afile;
            for (const auto& e : fs::directory_iterator(dir / "Movies", ec)) afile.push_back(e.path());
            for (const fs::path& path : afile)
                if (const fs::path dst = path.parent_path() / NameRenumbered(cane::utf8(path.filename()), true); dst != path)
                {
                    fs::rename(path, dst, ec);   // (the two discs' movie numbers do not overlap)
                    if (ec) return false;
                }
        }
    }
    ojson lj = JsonOf(dir / "language.json");
    if (!lj.is_object()) lj = ojson::object();
    lj["ids"] = SZ_LANGUAGE_IDS;
    return FWriteAtomic(dir / "language.json", lj);
}

// (the last step: language.json says USA ids, the renumbered lines still wait beside Dialog/)
bool FFinishFolder(const fs::path& dir)
{
    std::error_code ec;
    if (!fs::is_directory(dir / SZ_STAGING, ec)) return true;
    if (fs::is_directory(dir / "Dialog", ec))
    {
        if (FHasFiles(dir / "Dialog")) return false;
        fs::remove_all(dir / "Dialog", ec);   // (its emptied folders)
        if (ec) return false;
    }
    fs::rename(dir / SZ_STAGING, dir / "Dialog", ec);
    return !ec;
}
}  // namespace

// (before: 0x12E..0x137 were the European ids + 5, 3..25, 0x40..0x44 and 86 those + 2, all others the ids themselves)
int IdEuropeOfOldFolder(int id)
{
    if (id >= 0x12E && id <= 0x137) return id - 5;
    if ((id >= 3 && id <= 25) || (id >= 0x40 && id <= 0x44) || id == 86) return id - 2;
    return id;
}

void UpgradeLanguageFolders(const fs::path& root)
{
    std::error_code ec;
    if (root.empty() || !fs::is_directory(root, ec)) return;
    struct WORK { fs::path dir; bool fText, fAudio; };
    std::vector<WORK> awork;
    std::vector<fs::path> afinish;
    // (the European import kept its English text in "English (UK)" and its English lines in "English", which has a
    // language.json only when the USA disc's were imported too)
    const bool fEuropeEnglish = [&] {
        const ojson j = JsonOf(root / "English (UK)" / "language.json");
        return FFromEurope(j) && !FUsaIds(j);
    }();
    for (const auto& e : fs::directory_iterator(root, ec))
    {
        if (!e.is_directory(ec)) continue;
        const fs::path dir = e.path();
        const std::string key = cane::utf8(dir.filename());
        const ojson lj = JsonOf(dir / "language.json");
        if (FUsaIds(lj))
        {
            if (fs::is_directory(dir / SZ_STAGING, ec)) afinish.push_back(dir);
            continue;
        }
        const bool fStaged = fs::is_directory(dir / SZ_STAGING, ec);
        const bool fImported = fStaged || fs::is_regular_file(dir / "Dialog" / "lengths.json", ec);   // (the import writes it)
        const bool fText = FFromEurope(JsonOf(dir / "Text.json"));
        if (key == "English")
        {
            if (!fEuropeEnglish || !(fImported || fs::is_directory(dir / "Movies", ec))) continue;
            if (lj.is_object() || fs::exists(dir / "Text.json", ec))
            {
                std::printf("languages: %s has lines of the USA and the European disc under the same numbers: import it again\n", cane::utf8(dir).c_str());
                continue;
            }
            awork.push_back({dir, false, true});
        }
        else if (fText || FFromEurope(lj) || (fImported && lj.is_object() && lj.contains("source")))
            awork.push_back({dir, fText, key != SZ_ENGLISH_UK});   // (it had no lines of its own)
    }
    if (awork.empty() && afinish.empty()) return;
    try
    {
        const cane::FileLock lock(root / ".renumber.lock");
        // (another program may have done it meanwhile)
        // "English (UK)" last: it tells about "English"
        std::stable_partition(awork.begin(), awork.end(), [](const WORK& w) { return w.dir.filename() != "English (UK)"; });
        for (const WORK& w : awork)
        {
            const std::string name = cane::utf8(w.dir.filename());
            if (FUsaIds(JsonOf(w.dir / "language.json"))) { afinish.push_back(w.dir); continue; }
            const bool f = FUpgradeFolder(w.dir, w.fText, w.fAudio) && FFinishFolder(w.dir);
            std::printf("languages: %s: %s\n", name.c_str(), f ? "renumbered to the USA ids" : "could not be renumbered (it goes on the next time)");
        }
        for (const fs::path& dir : afinish) FFinishFolder(dir);
    }
    catch (const std::exception& e)
    {
        std::printf("languages: the folder %s is not renumbered now: %s\n", cane::utf8(root).c_str(), e.what());
    }
}

std::string RelOfOldManifest(const std::string& rel, const fs::path& root)
{
    constexpr std::string_view prefix = "@languages/";
    if (rel.rfind(prefix, 0) != 0) return rel;
    const auto slash = rel.find('/', prefix.size());
    if (slash == std::string::npos) return rel;
    static std::map<std::string, bool> s_mpUsaIds;   // (per folder: its language.json read once)
    const std::string key = cane::utf8(root) + "/" + rel.substr(prefix.size(), slash - prefix.size());
    auto it = s_mpUsaIds.find(key);
    if (it == s_mpUsaIds.end()) it = s_mpUsaIds.emplace(key, FUsaIds(JsonOf(cane::path(key) / "language.json"))).first;
    if (!it->second) return rel;
    const auto last = rel.rfind('/');
    const bool fMovie = rel.compare(slash + 1, 7, "Movies/") == 0;
    const std::string name = NameRenumbered(rel.substr(last + 1), fMovie);
    if (!fMovie && rel.compare(0, slash, "@languages/English") == 0 && FOwnTake(name))
        return std::string(prefix) + SZ_ENGLISH_UK + rel.substr(slash, last + 1 - slash) + name;
    return rel.substr(0, last + 1) + name;
}

void TranslateOldManifest(nlohmann::json& manifest, const fs::path& root)
{
    if (manifest.contains("languages_ids") || !manifest.contains("files") || manifest.value("region", "") != "Europe") return;
    auto translate = [&](nlohmann::json& e) {
        if (e.contains("path") && e["path"].is_string()) e["path"] = RelOfOldManifest(e["path"].get<std::string>(), root);
    };
    for (auto& f : manifest["files"])
    {
        translate(f);
        if (f.contains("audio"))
            for (auto& a : f["audio"]) translate(a);
    }
}
