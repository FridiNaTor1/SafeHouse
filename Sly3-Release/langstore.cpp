// See langstore.h.
#include "langstore.h"
#include "cls.h"
#include "langfont.h"
#include "langids.h"
#include "sw.h"
#include "game/sly3.h"

#include "convert.h"
#include "fmv.h"
#include "flacfile.h"
#include "region.h"
#include "sound.h"
#include "textids.h"
#include "textmod.h"
#include "wavfile.h"

#include "../platform/platform.h"
#include "../platform/safe_paths.h"
#include "../platform/sha256.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

namespace fs = std::filesystem;
using json = nlohmann::ordered_json;

LANGCAPTURE* g_plangcapture = nullptr;

namespace
{
const char* const s_aszGameName[LANG_Max] = {"English", "French", "Italian", "German", "Spanish", "Dutch", "Portuguese",
                                             "Danish", "Finnish", "Norwegian", "Swedish", "Japanese", "Korean", "Chinese"};
const char* const s_aszIso[LANG_Max] = {"en", "fr", "it", "de", "es", "nl", "pt", "da", "fi", "no", "sv", "ja", "ko", "zh"};
// (the languages' own names, as the disc's text 0x58.. has them; Japanese / Korean / Chinese in theirs)
const char* const s_aszNative[LANG_Max] = {"English", "Français", "Italiano", "Deutsch", "Español", "Nederlands",
                                           "Português", "Dansk", "Suomi", "Norsk", "Svenska", "日本語", "한국어", "中文"};

struct LANGPACK
{
    std::string key;                    // the folder's name
    int lang = -1;                      // the game's id, or LANG_Max + n
    std::string name;                   // UTF-8 display name
    std::string code;
    std::string source;                 // "USA", "Europe v2.01", "Japan", "PS3", "" (user-made)
    std::string textFrom, voiceFrom;    // fallbacks (folder names)
    bool fTextFromExplicit = false;
    int script = SCRIPT_Latin;          // what its text needs of a font (langstore.h)
    std::vector<fs::path> adir;         // the store's folder, then the mods' (later ones win)
    bool fText = false;                 // has Text.json
    std::map<int, uint32_t> mpline;     // USA line id -> external sector
    std::map<int, float> mplength;      // USA line id -> seconds (lengths.json)
    std::map<std::string, std::string> mpmovie;   // movie name -> sound file
    // the mods folder's own (Mods/Languages/<key>/): over a disc language too
    std::map<int, uint32_t> mplineMod;
    std::map<std::string, std::string> mpmovieMod;
    std::vector<fs::path> adirMod;
    bool fTextModLoaded = false;
    std::unordered_map<int, std::string> mptextMod;
    // the strings, loaded at first use
    bool fTextLoaded = false;
    std::unordered_map<int, std::string> mptext;  // USA id -> UTF-8
    bool FWide() const { return script != SCRIPT_Latin; }
};

// the script of a language.json "script" ("" / unknown: latin), of a game language without one, and its name
int ScriptOfName(const std::string& name) { return name == "japanese" ? SCRIPT_Japanese : name == "korean" ? SCRIPT_Korean : SCRIPT_Latin; }
int ScriptOfLang(int lang) { return lang == LANG_Korean ? SCRIPT_Korean : lang == LANG_Japanese || lang == LANG_Chinese ? SCRIPT_Japanese : SCRIPT_Latin; }
const char* SzScript(int script) { return script == SCRIPT_Korean ? "korean" : script == SCRIPT_Japanese ? "japanese" : "latin"; }

std::vector<LANGPACK> s_apack;
std::vector<int> s_alangOffered;
std::vector<std::shared_ptr<const LANGFONT>> s_afont;   // the folder's fonts (LoadStoreFonts)
std::mutex s_mtx;

LANGPACK* PpackOfLang(int lang)
{
    for (LANGPACK& p : s_apack)
        if (p.lang == lang) return &p;
    return nullptr;
}
LANGPACK* PpackOfKey(const std::string& key)
{
    for (LANGPACK& p : s_apack)
        if (p.key == key) return &p;
    return nullptr;
}

std::string StrLower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

json JsonRead(const fs::path& path)
{
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return json();
    try
    {
        std::ifstream in(path);
        return json::parse(in, nullptr, true, true);
    }
    catch (const std::exception& e)
    {
        std::printf("languages: %s: %s (ignored)\n", cane::utf8(path).c_str(), e.what());
        return json();
    }
}

bool FAudioExt(const fs::path& p)
{
    const std::string ext = StrLower(cane::utf8(p.extension()));
    return ext == ".wav" || ext == ".flac" || ext == ".vag";
}

bool FParseLine(const std::string& stem, int& id)
{
    if (stem.empty() || stem.size() > 6) return false;
    for (char c : stem)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    id = std::atoi(stem.c_str());
    return true;
}

// a WAV's or FLAC's length in seconds (0: unknown)
float TAudioFile(const std::string& path)
{
    std::ifstream in(cane::path(path), std::ios::binary);
    uint8_t h[64] = {};
    in.read(reinterpret_cast<char*>(h), sizeof(h));
    if (in.gcount() < 42) return 0.0f;
    if (FIsFlac(h, 4) && (h[4] & 0x7F) == 0)   // STREAMINFO first
    {
        const uint8_t* si = h + 8;
        const uint32_t rate = uint32_t(si[10]) << 12 | uint32_t(si[11]) << 4 | si[12] >> 4;
        const uint64_t c = uint64_t(si[13] & 0x0F) << 32 | uint64_t(si[14]) << 24 | uint64_t(si[15]) << 16 | uint64_t(si[16]) << 8 | si[17];
        return rate ? float(double(c) / rate) : 0.0f;
    }
    std::error_code ec;
    const uint64_t cb = fs::file_size(cane::path(path), ec);
    WAVINFO wi;
    if (!ec && FParseWav(PfnReadFile(path), cb, wi) && wi.rate) return float(double(wi.cframe) / wi.rate);
    return 0.0f;
}

// (langfont.h) a font of the languages folder has the character
bool FStoreFontHas(uint32_t cp)
{
    for (const auto& pfont : s_afont)
        if (pfont->FHas(cp)) return true;
    return false;
}

// a character beyond ASCII the played disc's text font has (its element 0, the same in every world; SLY2N_FONTLIST)
bool FDiscFontHas(uint32_t cp)
{
    static constexpr char16_t s_achUsa[] = u"©®çéêñ‘’“”…";
    static constexpr char16_t s_achEurope[] = u"¡©®°´¿ÀÁÂÃÄÅÆÇÈÉÌÍÎÑÓÔÕÖØÚÜßàáâãäåæçèéêëìíîïñòóôõöøùúûüŒœ ‘’“”„…";
    const char16_t* pch = g_disc.Region() == DISCREGION::Europe ? s_achEurope : g_disc.Region() == DISCREGION::Usa ? s_achUsa : u"";
    for (; *pch; ++pch)
        if (*pch == cp) return true;
    return false;
}

// UTF-8 Latin text for the fonts there are (the disc's and the languages folder's): the letters neither has lose
// their accents, in the language's own way where it has one (German ae / oe / ue, Danish / Norwegian ae / oe / aa)
std::string StrFoldLatin(const std::string& utf8, int lang = -1, bool fFontGlyphs = true)
{
    std::string out;
    for (std::size_t i = 0; i < utf8.size();)
    {
        const unsigned char c = utf8[i];
        uint32_t cp = c;
        int n = 0;
        if (c >= 0xF0) { cp = c & 0x07; n = 3; }
        else if (c >= 0xE0) { cp = c & 0x0F; n = 2; }
        else if (c >= 0xC0) { cp = c & 0x1F; n = 1; }
        ++i;
        for (int k = 0; k < n && i < utf8.size(); ++k, ++i) cp = (cp << 6) | (static_cast<unsigned char>(utf8[i]) & 0x3F);
        if (cp < 0x80) { out += char(cp); continue; }
        // (a glyph there is: the UTF-8 sequence kept, ChDecode reads it back)
        // (a no-break space has none on any disc: it draws and breaks here as on the text's own)
        if (fFontGlyphs && (cp == 0xA0 || FDiscFontHas(cp) || FStoreFontHas(cp))) { AppendCh16(out, cp); continue; }
        const char* szLang = nullptr;
        if (lang == LANG_German)
            switch (cp)
            {
            case 0xE4: szLang = "ae"; break; case 0xF6: szLang = "oe"; break; case 0xFC: szLang = "ue"; break;
            case 0xC4: szLang = "Ae"; break; case 0xD6: szLang = "Oe"; break; case 0xDC: szLang = "Ue"; break;
            default: break;
            }
        else if (lang == LANG_Danish || lang == LANG_Norwegian)
            switch (cp)
            {
            case 0xE6: szLang = "ae"; break; case 0xF8: szLang = "oe"; break; case 0xE5: szLang = "aa"; break;
            case 0xC6: szLang = "Ae"; break; case 0xD8: szLang = "Oe"; break; case 0xC5: szLang = "Aa"; break;
            default: break;
            }
        if (szLang) { out += szLang; continue; }
        static const struct { uint32_t lo, hi; const char* sz; } s_afold[] = {
            {0x85, 0x85, "..."}, {0x2026, 0x2026, "..."}, {0x91, 0x92, "'"}, {0x2018, 0x2019, "'"}, {0x93, 0x94, "\""},
            {0x201C, 0x201D, "\""}, {0x96, 0x97, "-"}, {0x2013, 0x2014, "-"}, {0xA0, 0xA0, " "}, {0xA1, 0xA1, "!"},
            {0xBF, 0xBF, "?"}, {0xAB, 0xAB, "\""}, {0xBB, 0xBB, "\""}, {0xAE, 0xAE, ""}, {0xA9, 0xA9, "(C)"}, {0xB0, 0xB0, "o"},
            {0xC0, 0xC5, "A"}, {0xC6, 0xC6, "AE"}, {0xC7, 0xC7, "C"}, {0xC8, 0xCB, "E"}, {0xCC, 0xCF, "I"}, {0xD0, 0xD0, "D"},
            {0xD1, 0xD1, "N"}, {0xD2, 0xD6, "O"}, {0xD8, 0xD8, "O"}, {0xD9, 0xDC, "U"}, {0xDD, 0xDD, "Y"}, {0xDF, 0xDF, "ss"},
            {0xE0, 0xE5, "a"}, {0xE6, 0xE6, "ae"}, {0xE7, 0xE7, "c"}, {0xE8, 0xEB, "e"}, {0xEC, 0xEF, "i"}, {0xF0, 0xF0, "d"},
            {0xF1, 0xF1, "n"}, {0xF2, 0xF6, "o"}, {0xF8, 0xF8, "o"}, {0xF9, 0xFC, "u"}, {0xFD, 0xFD, "y"}, {0xFF, 0xFF, "y"},
            {0x152, 0x152, "OE"}, {0x153, 0x153, "oe"}};
        const char* sz = "?";
        for (const auto& f : s_afold)
            if (cp >= f.lo && cp <= f.hi) sz = f.sz;
        if (cp >= 0x3000) { AppendCh16(out, cp); continue; }   // (kana / kanji / full-width forms the font may have)
        out += sz;
    }
    return out;
}

}  // namespace

std::string StrFoldLatinForWideFont(const std::string& utf8, int lang) { return StrFoldLatin(utf8, lang); }
std::string StrFoldLatinPlain(const std::string& utf8) { return StrFoldLatin(utf8, -1, false); }

namespace
{
// a store string in this disc's text encoding
std::string StrToDisc(const std::string& utf8, bool fWidePack)
{
    if (fWidePack) return utf8;
    return StrFoldLatin(utf8, LangStoreTextLanguage());
}

}  // namespace

// The menus' button lines (USA ids). The Korean build confirms with Circle, goes back with Cross and erases a slot with
// Square; the other builds with Cross, Triangle and Circle (region.h BtnMenuConfirm). A language taken from a disc of the
// other convention names the buttons of the disc that is played. (Found by comparing the button glyphs of every European
// and Korean string: these are the ones that differ by the convention. Not the title's 0x66, screen3.cpp: TRIANGLE opens
// the language menu in every build.)
constexpr int s_aidMenuButtons[] = {0x32, 0x33, 0x34, 0x35, 0x36, 0x3A, 0x40, 0x43, 0x85, 0x12F, 0x130, 0x137, 0x293,
                                    0x14E1, 0x14E2, 0x14E3, 0x14E4, 0x14E5, 0x14E6, 0x14E7};
void MenuButtonGlyphs(int idUsa, std::string& str, bool fToCircle)
{
    if (std::find(std::begin(s_aidMenuButtons), std::end(s_aidMenuButtons), idUsa) == std::end(s_aidMenuButtons)) return;
    bool fIcons = false;
    for (std::size_t i = 0; i < str.size(); ++i)
    {
        if (str[i] == '&' && i + 1 < str.size())
        {
            if (str[i + 1] != '&') fIcons = str[i + 1] != '.';
            ++i;
            continue;
        }
        if (!fIcons) continue;
        char& ch = str[i];
        // (0x35, the overwrite page: every build erases with Square there)
        if (fToCircle) ch = ch == 'X' ? 'O' : ch == 'T' ? 'X' : ch == 'O' ? 'S' : ch;
        else ch = ch == 'O' ? 'X' : ch == 'X' ? 'T' : ch == 'S' && idUsa != 0x35 ? 'O' : ch;
    }
}

namespace
{
void LoadPackText(LANGPACK& p)
{
    if (p.fTextLoaded) return;
    p.fTextLoaded = true;
    for (const fs::path& dir : p.adir)
    {
        const json j = JsonRead(dir / "Text.json");
        if (!j.is_object() || !j.contains("strings")) continue;
        for (const auto& [k, v] : j.at("strings").items())
        {
            char* end = nullptr;
            const long id = std::strtol(k.c_str(), &end, 0);
            if (k.empty() || *end || !v.is_string()) continue;
            p.mptext[int(id)] = v.get<std::string>();
        }
    }
}

// The pack a language's text / voice comes from, following the fallbacks (nullptr: the disc's own)
LANGPACK* PpackText(LANGPACK* p)
{
    for (int i = 0; p && i < 8; ++i)
    {
        if (FLanguageOnDisc(p->lang)) return nullptr;
        if (p->fText) return p;
        p = PpackOfKey(p->textFrom.empty() ? std::string("English") : p->textFrom);
    }
    return nullptr;
}

std::string RegionFamily(const std::string& disc)
{
    return disc.substr(0, disc.find(' '));
}

// The fonts of the languages folder (langfont.h): the mods' languages' own, then every folder's by its script (one disc's
// languages have the same file: once). Every language's text and the port's own use the glyphs the disc's font lacks,
// each from the first font that has it.
void LoadStoreFonts()
{
    s_afont.clear();
    std::set<std::vector<uint8_t>> setab;
    auto add = [&](const fs::path& dir) {
        std::error_code ec;
        if (!fs::is_regular_file(dir / "Font.bin", ec)) return;
        std::ifstream in(dir / "Font.bin", std::ios::binary);
        std::vector<uint8_t> ab((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (setab.count(ab)) return;
        auto pfont = PlangfontFromBytes(ab);
        if (!pfont) std::printf("languages: %s is not a font file (ignored)\n", cane::utf8(dir / "Font.bin").c_str());
        else s_afont.push_back(std::move(pfont));
        setab.insert(std::move(ab));
    };
    for (const LANGPACK& p : s_apack)
        for (const fs::path& dir : p.adirMod) add(dir);
    for (const int script : {SCRIPT_Latin, SCRIPT_Korean, SCRIPT_Japanese})
        for (const LANGPACK& p : s_apack)
            if (p.script == script && !p.adir.empty()) add(p.adir.front());
}
}  // namespace

int LangOfGameName(const std::string& name)
{
    for (int i = 0; i < LANG_Max; ++i)
        if (name == s_aszGameName[i]) return i;
    return -1;
}

void InitLanguageStore()
{
    std::lock_guard<std::mutex> lock(s_mtx);
    s_apack.clear();
    s_alangOffered.clear();
    // the folders: the store's, then the mods folder's Languages/ (a mod adds to a language or makes a new one)
    std::map<std::string, std::vector<fs::path>> mpkeydir;
    auto scan = [&](const fs::path& root) {
        std::error_code ec;
        if (root.empty() || !fs::is_directory(root, ec)) return;
        for (const auto& e : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec))
            if (e.is_directory(ec) && cane::utf8(e.path().filename())[0] != '.') mpkeydir[cane::utf8(e.path().filename())].push_back(e.path());
    };
    if (!g_disc.DirLanguages().empty()) scan(cane::path(g_disc.DirLanguages()));
    // (every mod folder: the packages' files/, the loose folder; lowest priority first, so later ones win)
    for (const std::string& root : g_disc.AdirModRoots()) scan(cane::path(root) / "Languages");
    int langCustom = LANG_Max;
    for (const auto& [key, adir] : mpkeydir)
    {
        LANGPACK p;
        p.key = key;
        p.adir = adir;
        p.lang = LangOfGameName(key);
        if (p.lang < 0) p.lang = langCustom++;
        if (p.lang < LANG_Max) { p.name = s_aszNative[p.lang]; p.code = s_aszIso[p.lang]; }
        else p.name = key;
        for (const fs::path& dir : adir)
        {
            const json j = JsonRead(dir / "language.json");
            if (j.is_object())
            {
                p.name = j.value("name", p.name);
                p.code = j.value("code", p.code);
                p.source = j.value("source", p.source);
                if (j.contains("text")) { p.textFrom = j.value("text", ""); p.fTextFromExplicit = true; }
                p.voiceFrom = j.value("voice", p.voiceFrom);
                if (j.contains("script")) p.script = ScriptOfName(j.value("script", ""));
                else p.script = ScriptOfLang(p.lang);
            }
            else p.script = ScriptOfLang(p.lang);
            std::error_code ec;
            if (fs::is_regular_file(dir / "Text.json", ec)) p.fText = true;
            // the dialog lines: any file named by its line id under Dialog/ (later folders win)
            bool fMod = false;
            for (const std::string& root : g_disc.AdirModRoots())
                if (cane::utf8(dir.parent_path().parent_path()) == cane::utf8(cane::path(root))) fMod = true;
            if (fMod) p.adirMod.push_back(dir);
            if (fs::is_directory(dir / "Dialog", ec))
                for (auto it = fs::recursive_directory_iterator(dir / "Dialog", fs::directory_options::skip_permission_denied, ec);
                     it != fs::recursive_directory_iterator(); it.increment(ec))
                {
                    int id = 0;
                    if (ec) break;
                    if (it->is_regular_file(ec) && FAudioExt(it->path()) && FParseLine(cane::utf8(it->path().stem()), id))
                    {
                        p.mpline[id] = g_disc.IsectorExternal(cane::utf8(it->path()));
                        if (fMod) p.mplineMod[id] = p.mpline[id];
                    }
                }
            const json jl = JsonRead(dir / "Dialog" / "lengths.json");
            if (jl.is_object())
                for (const auto& [k, v] : jl.items())
                    if (v.is_number()) p.mplength[std::atoi(k.c_str())] = v.get<float>();
            if (fs::is_directory(dir / "Movies", ec))
                for (const auto& e : fs::directory_iterator(dir / "Movies", fs::directory_options::skip_permission_denied, ec))
                    if (e.is_regular_file(ec) && FAudioExt(e.path()))
                    {
                        p.mpmovie[cane::utf8(e.path().stem())] = cane::utf8(e.path());
                        if (fMod) p.mpmovieMod[cane::utf8(e.path().stem())] = cane::utf8(e.path());
                    }
        }
        s_apack.push_back(std::move(p));
    }
    // (a disc's language in another disc's wording: "English (USA)" on the European disc, as "English (UK)" on the USA
    // one. Its text only; the lines are the same)
    if (LANGPACK* pown = PpackOfKey("English"); pown && pown->fText && FLanguageOnDisc(LANG_English) && !pown->source.empty() &&
                                                RegionFamily(pown->source) != RegionFamily(g_disc.SzDisc()))
    {
        LANGPACK p;
        p.key = "English (" + RegionFamily(pown->source) + ")";
        p.name = p.key;
        p.code = pown->code;
        p.source = pown->source;
        p.voiceFrom = "English";
        p.lang = langCustom++;
        p.fText = true;
        for (const fs::path& dir : pown->adir)
            if (std::find(pown->adirMod.begin(), pown->adirMod.end(), dir) == pown->adirMod.end()) p.adir.push_back(dir);
        if (!PpackOfKey(p.key)) s_apack.push_back(std::move(p));
    }
    LoadStoreFonts();
    // offered: not the disc's own, not taken from this disc's region, with text of its own (or a dub that names its
    // text); the game's languages in their order, then the custom ones by name
    const std::string family = RegionFamily(g_disc.SzDisc());
    for (const LANGPACK& p : s_apack)
    {
        if (FLanguageOnDisc(p.lang)) continue;
        if (!p.source.empty() && RegionFamily(p.source) == family) continue;
        if (!p.fText && !(p.fTextFromExplicit && !p.mpline.empty())) continue;
        s_alangOffered.push_back(p.lang);
    }
    // (a variant beside its language: "English (UK)" after English; other custom ones last, by name)
    auto order = [](int lang) {
        if (lang < LANG_Max) return lang * 1000;
        const LANGPACK* p = PpackOfLang(lang);
        int base = LangOfGameName(p->key.substr(0, p->key.find(" (")));
        if (base < 0) base = LangOfGameName(p->voiceFrom);
        return (base >= 0 ? base : 100) * 1000 + 1 + (lang - LANG_Max);
    };
    std::sort(s_alangOffered.begin(), s_alangOffered.end(), [&](int a, int b) { return order(a) < order(b); });
    if (!s_apack.empty())
    {
        std::printf("languages: %zu in %s", s_apack.size(), g_disc.DirLanguages().empty() ? "(none)" : g_disc.DirLanguages().c_str());
        for (int lang : s_alangOffered) std::printf(" +%s", PpackOfLang(lang)->key.c_str());
        std::printf("\n");
    }
}

const std::vector<int>& AlangStoreOffered() { return s_alangOffered; }

const char* SzLangStoreKey(int lang)
{
    const LANGPACK* p = PpackOfLang(lang);
    return p ? p->key.c_str() : nullptr;
}

const char* SzLangStoreCode(int lang)
{
    const LANGPACK* p = PpackOfLang(lang);
    return p && !p->code.empty() ? p->code.c_str() : nullptr;
}

int LangStoreOfKey(const char* key)
{
    const LANGPACK* p = key ? PpackOfKey(key) : nullptr;
    return p ? p->lang : -1;
}

int LangOfSetting(const std::string& key)
{
    const int lang = LangStoreOfKey(key.c_str());
    if (lang >= 0 && FLanguageAvailable(lang)) return lang;
    // ("English (UK)" on the European disc, "English (USA)" on the USA one: the disc's own)
    const int langBase = LangOfGameName(key.substr(0, key.find(" (")));
    return langBase >= 0 && FLanguageAvailable(langBase) ? langBase : -1;
}

std::string StrLangStoreDisplayName(int lang)
{
    if (lang >= 0 && lang < LANG_Max) return StrToDisc(s_aszNative[lang], FScriptShown(ScriptOfLang(lang)));
    const LANGPACK* p = PpackOfLang(lang);
    if (!p) return "";
    return StrToDisc(p->name, p->FWide() && FScriptShown(p->script));
}

int LangStoreTextFallback(int lang)
{
    LANGPACK* p = PpackOfLang(lang);
    if (!p || p->fText) return -1;
    for (int i = 0; p && i < 8; ++i)
    {
        if (FLanguageOnDisc(p->lang)) return p->lang;
        if (p->fText) return -1;
        p = PpackOfKey(p->textFrom.empty() ? std::string("English") : p->textFrom);
    }
    return -1;
}

int DiscScript() { return g_disc.Region() == DISCREGION::Korea ? SCRIPT_Korean : SCRIPT_Latin; }

bool FScriptShown(int script)
{
    return script == SCRIPT_Latin || script == DiscScript() || FStoreFontHas(script == SCRIPT_Korean ? 0x1100 : 0x3042);
}

namespace
{
// g_nLang's store text pack when its text can be shown on this disc (nullptr: the disc's text)
LANGPACK* PpackTextShown()
{
    if (FLanguageOnDisc(g_nLang)) return nullptr;
    LANGPACK* p = PpackText(PpackOfLang(g_nLang));
    if (!p) return nullptr;
    if (!FScriptShown(p->script)) return nullptr;   // (its glyphs are in neither the disc's fonts nor the folder's)
    return p;
}
}  // namespace

bool FStoreTextShown() { return PpackTextShown() != nullptr; }
int LangStoreTextLanguage()
{
    const LANGPACK* p = PpackTextShown();
    return p ? p->lang : LangWorld();
}
bool FStoreTextWide()
{
    const LANGPACK* p = PpackTextShown();
    return p && p->FWide();
}

std::string StrIsoLanguageText()
{
    const int lang = LangText();
    if (lang == LANG_Norwegian) return "nb";
    if (lang >= 0 && lang < LANG_Max) return s_aszIso[lang];
    const LANGPACK* p = PpackOfLang(lang);
    return p && !p->code.empty() ? p->code : s_aszIso[LANG_English];
}

void ApplyLanguageStoreText(std::vector<std::pair<int, std::string>>& atext, bool fDiscMods)
{
    if (s_apack.empty() || fDiscMods != FLanguageOnDisc(g_nLang)) return;
    std::lock_guard<std::mutex> lock(s_mtx);
    if (fDiscMods)
    {
        // (a disc language: only the mods folder's Mods/Languages/<key>/Text.json over the disc's own)
        LANGPACK* pm = PpackOfLang(g_nLang);
        if (!pm || pm->adirMod.empty()) return;
        if (!pm->fTextModLoaded)
        {
            pm->fTextModLoaded = true;
            for (const fs::path& dir : pm->adirMod)
            {
                const json j = JsonRead(dir / "Text.json");
                if (!j.is_object() || !j.contains("strings")) continue;
                for (const auto& [k, v] : j.at("strings").items())
                {
                    char* end = nullptr;
                    const long id = std::strtol(k.c_str(), &end, 0);
                    if (!k.empty() && !*end && v.is_string()) pm->mptextMod[int(id)] = v.get<std::string>();
                }
            }
        }
        const bool fWide = ScriptOfLang(g_nLang) != SCRIPT_Latin;
        for (auto& [id, str] : atext)
            if (const auto it = pm->mptextMod.find(IdTextUsa(id)); IdTextUsa(id) >= 0 && it != pm->mptextMod.end()) str = StrToDisc(it->second, fWide);
        return;
    }
    LANGPACK* p = PpackTextShown();
    if (!p) return;
    LoadPackText(*p);
    const bool fWide = p->FWide();
    // (the menus' button lines of a language from a disc of the other button convention)
    const std::string familyPack = RegionFamily(p->source);
    const bool fCirclePack = familyPack == "Korea" || familyPack == "Japan";
    const bool fButtons = !familyPack.empty() && fCirclePack != FCircleConfirms();
    for (auto& [id, str] : atext)
    {
        const int idUsa = IdTextUsa(id);
        if (idUsa < 0) continue;
        if (const auto it = p->mptext.find(idUsa); it != p->mptext.end())
        {
            str = StrToDisc(it->second, fWide);
            if (fButtons) MenuButtonGlyphs(idUsa, str, FCircleConfirms());
        }
    }
}

bool FLanguageStoreDialog(int idLineDisc, FK& fk, float& tLength)
{
    if (s_apack.empty()) return false;
    const int idUsa = IdTextUsa(idLineDisc);
    if (idUsa < 0) return false;
    LANGPACK* p = PpackOfLang(g_nLang);
    float tOwn = 0.0f;   // (a length of the language's own for a line it has in the fallback voice)
    for (int i = 0; p && i < 8; ++i)
    {
        // (the disc's own lines; only a mod's Mods/Languages/<key>/Dialog line over one)
        const bool fDisc = FLanguageOnDisc(p->lang);
        const auto& mp = fDisc ? p->mplineMod : p->mpline;
        if (const auto it = mp.find(idUsa); it != mp.end())
        {
            fk = FK{};
            fk.isector = it->second;
            fk.id = uint32_t(idUsa);
            const std::string path = g_disc.PathOf(fk.isector);
            std::error_code ec;
            fk.cb = uint32_t(std::min<uint64_t>(fs::file_size(cane::path(path), ec), 0x7FFFFFFF));
            if (ec || fk.cb == 0) return false;
            const auto itl = p->mplength.find(idUsa);
            tLength = tOwn > 0.0f ? tOwn : itl != p->mplength.end() ? itl->second : TAudioFile(path);
            return tLength > 0.0f;
        }
        if (fDisc) break;
        if (const auto itl = p->mplength.find(idUsa); tOwn <= 0.0f && itl != p->mplength.end()) tOwn = itl->second;
        p = PpackOfKey(p->voiceFrom.empty() ? std::string("English") : p->voiceFrom);
    }
    if (tOwn <= 0.0f) return false;
    tLength = tOwn;   // (the disc's line, this long)
    return true;
}

std::string PathLanguageStoreMovieAudio(const FK& fk)
{
    if (s_apack.empty()) return "";
    std::string name = g_disc.SzFileName(fk.isector);
    if (const auto sp = name.find(' '); sp != std::string::npos) name = name.substr(sp + 1);
    if (name.empty() && fk.id) name = "Movie " + std::to_string(fk.id);   // (a disc image has no file names)
    name = StrMovieUsa(name);
    if (name.empty()) return "";
    LANGPACK* p = PpackOfLang(g_nLang);
    for (int i = 0; p && i < 8; ++i)
    {
        if (FLanguageOnDisc(p->lang))
        {
            const auto it = p->mpmovieMod.find(name);   // (a mod's sound over the disc's own)
            return it != p->mpmovieMod.end() ? it->second : "";
        }
        if (const auto it = p->mpmovie.find(name); it != p->mpmovie.end()) return it->second;
        p = PpackOfKey(p->voiceFrom.empty() ? std::string("English") : p->voiceFrom);
    }
    return "";
}

int ListLanguagesCommand()
{
    for (int i = 0; i < CLanguages(); ++i)
    {
        const int lang = LanguageOfIndex(i);
        const LANGPACK* p = PpackOfLang(lang);
        json j = {{"id", lang}, {"key", lang < LANG_Max ? s_aszGameName[lang] : p ? p->key : "?"},
                  {"name", p ? p->name : lang < LANG_Max ? s_aszNative[lang] : "?"}, {"disc", FLanguageOnDisc(lang)}};
        if (p)
        {
            j["text"] = p->fText;
            j["voice"] = !p->mpline.empty();
            j["movies"] = !p->mpmovie.empty();
            // (false: only its voices can be played here, the Font.bin of its script is missing)
            if (p->FWide()) j["text_shown"] = FScriptShown(p->script);
            if (!p->source.empty()) j["source"] = p->source;
        }
        std::printf("%s\n", j.dump().c_str());
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------------------
// --import-languages

namespace
{
struct CAPTURE : LANGCAPTURE
{
    // lang -> USA id -> string (the disc's encoding)
    std::map<int, std::map<int, std::string>> mptext;
    // lang -> disc line id -> seconds
    std::map<int, std::map<int, float>> mplength;
    void Text(int lang, int id, const std::string& str) override
    {
        const int idUsa = IdTextUsa(id);
        if (idUsa >= 0) mptext[lang].emplace(idUsa, str);
    }
    void Dialog(int lang, int id, const FK&, float tLength) override { mplength[lang].emplace(id, tLength); }
    FONTCAPTURE font;   // the disc's text fonts (langfont.h)
    void Font(const SELEM& set) override { font.Add(set); }
};

bool FWriteBytes(const fs::path& p, const std::vector<uint8_t>& ab)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.parent_path() / (cane::utf8(p.filename()) + ".partial");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(ab.data()), std::streamsize(ab.size()));
        if (!out) return false;
    }
    fs::rename(tmp, p, ec);
    return !ec;
}

bool FWriteJson(const fs::path& p, const json& j)
{
    const std::string s = j.dump(1) + "\n";
    return FWriteBytes(p, std::vector<uint8_t>(s.begin(), s.end()));
}

// a file that exists in the folder under any audio extension
fs::path PathExistingAudio(const fs::path& base)
{
    std::error_code ec;
    for (const char* ext : {".flac", ".wav", ".vag"})
    {
        fs::path p = base;
        p += ext;
        if (fs::is_regular_file(p, ec)) return p;
    }
    return {};
}

// move src to dst (another file system: copy, then delete)
bool FMoveFile(const fs::path& src, const fs::path& dst)
{
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    fs::rename(src, dst, ec);
    if (!ec) return true;
    ec.clear();
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
    fs::remove(src, ec);
    return true;
}

bool FCopyFile(const fs::path& src, const fs::path& dst)
{
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    return !ec;
}

// A line's rate and length from its file's header (WAV, FLAC, VAG). cb: the whole file's bytes, for a head of it.
struct LINESOUND { int rate = 0; double dt = 0.0; };
LINESOUND LineSound(const PFNWAVREAD& pfnRead, uint64_t cb)
{
    uint8_t h[0x30] = {};
    if (cb < sizeof(h) || !pfnRead(0, h, sizeof(h))) return {};
    auto be32 = [&](int ib) { return uint32_t(h[ib]) << 24 | uint32_t(h[ib + 1]) << 16 | uint32_t(h[ib + 2]) << 8 | h[ib + 3]; };
    LINESOUND ls;
    double cframe = 0.0;
    if (WAVINFO wi; FIsWav(h, sizeof(h)) && FParseWav(pfnRead, cb, wi)) { ls.rate = wi.rate; cframe = double(wi.cframe); }
    else if (FIsFlac(h, sizeof(h)))   // (STREAMINFO: 20 bits of rate at byte 18, 36 bits of frames at 21.5)
    {
        ls.rate = int(be32(18) >> 12);
        cframe = double(uint64_t(h[21] & 0xF) << 32 | be32(22));
    }
    else if (!std::memcmp(h, "VAGp", 4)) { ls.rate = int(be32(0x10)); cframe = double(be32(0xC) / 16) * 28.0; }
    if (ls.rate > 0) ls.dt = cframe / ls.rate;
    return ls;
}

LINESOUND LineSound(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::error_code ec;
    const auto cb = fs::file_size(path, ec);
    if (!in || ec) return {};
    return LineSound([&](uint64_t ib, void* pv, std::size_t c) {
        in.clear();
        in.seekg(std::streamoff(ib));
        return bool(in.read(static_cast<char*>(pv), std::streamsize(c)));
    }, cb);
}

// The same recording at a higher rate: the European disc has 1,012 English lines at 8 kHz and 16 movies' sound at 16 kHz
// that the USA disc has at 22 kHz (the ends differ by a few frames).
bool FBetterLine(const LINESOUND& lsNew, const LINESOUND& lsHave)
{
    return lsHave.rate > 0 && lsNew.rate > lsHave.rate && std::abs(lsNew.dt - lsHave.dt) < 0.1;
}

// A WAV or FLAC file's samples
bool FDecodeSound(const std::vector<uint8_t>& ab, int& rate, int& cch, std::vector<int16_t>& as)
{
    if (FIsFlac(ab.data(), ab.size())) return FDecodeFlac(ab, rate, cch, as) && cch > 0;
    const PFNWAVREAD pfn = [&](uint64_t ib, void* pv, std::size_t c) {
        if (ib + c > ab.size()) return false;
        std::memcpy(pv, ab.data() + ib, c);
        return true;
    };
    WAVINFO wi;
    if (!FIsWav(ab.data(), ab.size()) || !FParseWav(pfn, ab.size(), wi) || wi.cch <= 0) return false;
    rate = wi.rate, cch = wi.cch;
    as.resize(std::size_t(wi.cframe) * std::size_t(wi.cch));
    return FReadWavFrames(pfn, wi, 0, std::size_t(wi.cframe), as.data());
}

std::vector<uint8_t> AbReadFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), {});
}

// path's sound replaced by ab's (a WAV or FLAC file), in path's own format: other installations' manifests name it
bool FReplaceSound(const fs::path& path, const std::vector<uint8_t>& ab)
{
    const std::string ext = cane::utf8(path.extension());
    if (ext != ".flac" && ext != ".wav") return false;
    if (FIsFlac(ab.data(), ab.size()) == (ext == ".flac")) return FWriteBytes(path, ab);
    int rate = 0, cch = 0;
    std::vector<int16_t> as;
    if (!FDecodeSound(ab, rate, cch, as)) return false;
    const std::size_t cframe = as.size() / std::size_t(cch);
    const std::vector<uint8_t> abOut = ext == ".flac" ? AbFlac(rate, cch, as.data(), cframe) : AbWav(rate, cch, as.data(), cframe);
    return !abOut.empty() && FWriteBytes(path, abOut);
}

// p is inside root
bool FUnder(const fs::path& p, const fs::path& root)
{
    const std::string rel = cane::utf8(p.lexically_normal().lexically_relative(root.lexically_normal()).generic_u8string());
    return !rel.empty() && rel.rfind("..", 0) != 0;
}

std::string RelOf(const fs::path& p, const fs::path& root) { return cane::utf8(fs::relative(p, root).generic_u8string()); }
}  // namespace

int ImportLanguagesCommand(const LANGIMPORT& o)
{
    const fs::path out = cane::path(o.dirOut);
    const fs::path install = o.dirInstall.empty() ? fs::path() : cane::path(o.dirInstall);
    const bool fMove = o.fMove && !install.empty();
    std::error_code ec;
    fs::create_directories(out, ec);
    const std::string disc = g_disc.SzDisc();
    const std::string family = RegionFamily(disc);
    const bool fFlac = true;   // (the store's lines from a disc image: FLAC, as the European installations')
    // the source's languages and their folders: English from another disc than the USA one is "English (UK)" for its
    // text (the European discs' British spelling and fixes: notes/LANG_2026-11-10.md); its lines and movies' sound
    // are the USA's (the same samples), kept in "English"
    struct DEST { int lang; std::string key, keyText; };
    std::vector<DEST> adest;
    for (int i = 0; i < CLanguagesDisc(); ++i)
    {
        const int lang = LanguageOfDiscIndex(i);
        DEST d{lang, s_aszGameName[lang], s_aszGameName[lang]};
        if (lang == LANG_English && family != "USA") d.keyText = family == "Europe" ? "English (UK)" : "English (" + family + ")";
        if (!o.alangOnly.empty() && std::find(o.alangOnly.begin(), o.alangOnly.end(), d.key) == o.alangOnly.end() &&
            std::find(o.alangOnly.begin(), o.alangOnly.end(), d.keyText) == o.alangOnly.end())
            continue;
        adest.push_back(d);
    }
    if (adest.empty()) { std::fprintf(stderr, "import-languages: nothing to import from %s\n", disc.c_str()); return 1; }
    // the crawl: every world loads (the text and dialog tables of every language captured on the way)
    CAPTURE cap;
    g_plangcapture = &cap;
    std::vector<CONVLANGFILE> afile;
    std::string error;
    const int langSave = g_nLang;
    g_nLang = LanguageOfDiscIndex(0);   // (the crawl reads the disc's own data)
    std::printf("%s 0 1 worlds\n", o.szProgress);
    std::fflush(stdout);
    const bool fCrawl = FConvertLanguageFiles(afile, error);
    g_plangcapture = nullptr;
    g_nLang = langSave;
    if (!fCrawl) { std::fprintf(stderr, "import-languages: %s\n", error.c_str()); return 1; }
    // (a converted installation: its movies from its manifest, the crawl knows PSS files only)
    if (g_disc.FConverted())
    {
        afile.erase(std::remove_if(afile.begin(), afile.end(), [](const CONVLANGFILE& f) { return f.kind == "movie"; }), afile.end());
        const json m = JsonRead(cane::path(g_disc.Path()) / "extraction_manifest.json");
        if (m.is_object() && m.contains("files"))
            for (const auto& f : m.at("files"))
            {
                if (f.value("kind", "") != "movie") continue;
                CONVLANGFILE c;
                c.kind = "movie";
                c.isector = f.value("sector", 0u);
                c.cb = f.value("disc_size", 0u);
                const std::string name = f.value("name", "");
                const auto sp = name.find(' ');
                c.name = sp == std::string::npos ? std::string() : name.substr(sp + 1);
                afile.push_back(std::move(c));
            }
    }
    // the world records' names (a line one world lists: that world's folder, as the converter does)
    auto worldFolder = [](const CONVLANGFILE& f) -> std::string {
        if (f.aiwrec.size() != 1) return "Shared";
        const char* sz = SzConvertWorldName(f.aiwrec[0]);
        std::string s = sz ? sz : "World " + std::to_string(f.aiwrec[0]);
        for (char& c : s)
            if (std::strchr("<>:\"/\\|?*", c)) c = '_';
        return s;
    };
    // the manifest of the installation the files move from: sector -> its entry
    json manifest;
    std::map<uint32_t, json*> mpsector;
    if (fMove)
    {
        manifest = JsonRead(install / "extraction_manifest.json");
        if (!manifest.is_object() || !manifest.contains("files")) { std::fprintf(stderr, "import-languages: %s has no manifest\n", o.dirInstall.c_str()); return 1; }
        for (auto& f : manifest["files"]) mpsector[f.value("sector", 0u)] = &f;
        // (moved before the folder was renumbered: langids.h)
        if (!manifest.contains("languages_ids") && manifest.value("region", "") == "Europe")
            for (auto& f : manifest["files"])
            {
                if (f.contains("path")) f["path"] = RelOfOldManifest(f["path"].get<std::string>(), out);
                if (f.contains("audio"))
                    for (auto& a : f["audio"])
                        if (a.contains("path")) a["path"] = RelOfOldManifest(a["path"].get<std::string>(), out);
            }
    }
    std::set<std::string> asetMoved;   // installation paths now in the store (installation.json drops them)
    size_t cwork = 0, idone = 0;
    for (const CONVLANGFILE& f : afile) cwork += f.kind == "dialog" ? 1 : 0;
    cwork += afile.size() - cwork;
    int cwritten = 0, ckept = 0, cbetter = 0;
    for (const DEST& d : adest)
    {
        const fs::path dirLang = out / cane::path(d.key);
        const fs::path dirText = out / cane::path(d.keyText);
        // Text.json (USA ids, UTF-8)
        if (const auto it = cap.mptext.find(d.lang); it != cap.mptext.end())
        {
            // (a renumbered folder's text lacks a few strings: langids.cpp)
            const json jHave = JsonRead(dirText / "Text.json");
            const bool fIncomplete = jHave.is_object() && jHave.value("incomplete", false) && RegionFamily(jHave.value("source", "")) == family;
            if (o.fReplace || fIncomplete || !fs::is_regular_file(dirText / "Text.json", ec))
            {
                json strings = json::object();
                for (const auto& [id, s] : it->second) strings[std::to_string(id)] = Utf8OfGameText(s);
                const json j = {{"language", d.keyText}, {"source", disc}, {"ids", SZ_LANGUAGE_IDS}, {"strings", strings}};
                if (!FWriteJson(dirText / "Text.json", j)) { std::fprintf(stderr, "import-languages: cannot write %s\n", cane::utf8(dirText).c_str()); return 1; }
            }
            // language.json: its name, its script, where it came from (a text variant: its voice is the language's)
            json lj = JsonRead(dirText / "language.json");
            if (!lj.is_object() || !lj.contains("source") || o.fReplace)
            {
                lj = json::object();
                lj["name"] = d.keyText == d.key ? s_aszNative[d.lang] : d.keyText;
                lj["code"] = s_aszIso[d.lang];
                lj["script"] = SzScript(ScriptOfLang(d.lang));
                lj["source"] = disc;
                lj["ids"] = SZ_LANGUAGE_IDS;
                if (d.keyText != d.key) lj["voice"] = d.key;
                FWriteJson(dirText / "language.json", lj);
            }
        }
        // (the lines' and movies' folder says whose numbers it has, also without a text of its own: "English")
        if (json lj = JsonRead(dirLang / "language.json"); !lj.is_object() || !lj.contains("ids"))
        {
            if (!lj.is_object()) lj = {{"name", s_aszNative[d.lang]}, {"code", s_aszIso[d.lang]}};
            lj["ids"] = SZ_LANGUAGE_IDS;
            FWriteJson(dirLang / "language.json", lj);
        }
        // the disc's text fonts: another disc shows the language's letters with them
        if (!cap.font.mpfont.empty() && (o.fReplace || !fs::is_regular_file(dirText / "Font.bin", ec)))
            if (!FWriteBytes(dirText / "Font.bin", AbLanguageFont(cap.font)))
            {
                std::fprintf(stderr, "import-languages: cannot write %s\n", cane::utf8(dirText / "Font.bin").c_str());
                return 1;
            }
        // the dialog lines (by USA id) and their lengths
        for (const CONVLANGFILE& f : afile)
        {
            if (f.kind != "dialog" || f.lang != d.lang) continue;
            const int idUsa = IdTextUsa(f.id);
            if (idUsa < 0) continue;
            if (++idone % 50 == 0) { std::printf("%s %zu %zu %s\n", o.szProgress, std::min(idone, cwork), cwork, d.key.c_str()); std::fflush(stdout); }
            // (22 English lines of the European disc are other recordings than the USA disc's: the variant's own)
            const bool fOtherTake = d.keyText != d.key && sly3ids::FLineRecordedAgain(idUsa);
            const fs::path base = (fOtherTake ? dirText : dirLang) / "Dialog" / cane::path(worldFolder(f)) / std::to_string(idUsa);
            fs::path have = o.fReplace ? fs::path() : PathExistingAudio(base);
            const std::string pathInstalled = g_disc.FConverted() ? g_disc.PathInstalled(f.isector) : std::string();
            if (have.empty())
            {
                if (!pathInstalled.empty())
                {
                    // a converted installation's line: its file as it is (WAV / FLAC / VAG), moved when it is the
                    // installation's own
                    fs::path dst = base;
                    dst += cane::path(pathInstalled).extension();
                    const bool fOwn = fMove && FUnder(cane::path(pathInstalled), install);
                    if (!(fOwn ? FMoveFile(cane::path(pathInstalled), dst) : FCopyFile(cane::path(pathInstalled), dst)))
                    {
                        std::fprintf(stderr, "import-languages: cannot write %s\n", cane::utf8(dst).c_str());
                        return 1;
                    }
                    have = dst;
                }
                else
                {
                    std::vector<uint8_t> ab(f.cb);
                    if (!g_disc.FReadFileBytes(f.isector, 0, ab.data(), ab.size())) { std::fprintf(stderr, "import-languages: cannot read sector 0x%X\n", f.isector); return 1; }
                    std::size_t cframe = 0;
                    const std::vector<uint8_t> abOut = AbConvertDialogVag(ab, fFlac, &cframe, error);
                    if (abOut.empty()) { std::fprintf(stderr, "import-languages: line %d: %s\n", f.id, error.c_str()); return 1; }
                    have = base;
                    have += fFlac ? ".flac" : ".wav";
                    if (!FWriteBytes(have, abOut)) { std::fprintf(stderr, "import-languages: cannot write %s\n", cane::utf8(have).c_str()); return 1; }
                }
                ++cwritten;
            }
            else
            {
                // the store has it (the same line from another region's disc), but this disc's may sound better
                const LINESOUND lsNew = pathInstalled.empty()
                    ? LineSound([&](uint64_t ib, void* pv, std::size_t c) { return g_disc.FReadFileBytes(f.isector, ib, pv, c); }, f.cb)
                    : LineSound(cane::path(pathInstalled));
                const bool fReplace = (pathInstalled.empty() || cane::path(pathInstalled) != have) && FBetterLine(lsNew, LineSound(have));
                if (fReplace)
                {
                    std::vector<uint8_t> ab;
                    if (!pathInstalled.empty()) ab = AbReadFile(cane::path(pathInstalled));
                    else
                    {
                        std::vector<uint8_t> abVag(f.cb);
                        if (g_disc.FReadFileBytes(f.isector, 0, abVag.data(), abVag.size())) ab = AbConvertDialogVag(abVag, fFlac, nullptr, error);
                    }
                    if (!FReplaceSound(have, ab)) { std::fprintf(stderr, "import-languages: cannot replace %s\n", cane::utf8(have).c_str()); return 1; }
                    ++cbetter;
                }
                else ++ckept;
                // this installation's copy goes
                if (fMove && !pathInstalled.empty() && FUnder(cane::path(pathInstalled), install) && cane::path(pathInstalled) != have)
                    fs::remove(cane::path(pathInstalled), ec);
            }
            if (fMove)
                if (const auto it = mpsector.find(f.isector); it != mpsector.end())
                {
                    asetMoved.insert((*it->second)["path"].get<std::string>());
                    (*it->second)["path"] = "@languages/" + RelOf(have, out);
                }
        }
        // the lines' lengths as this disc's worlds have them, also of the lines that are the same file in every language
        // (they play the fallback voice's); a text variant has its own
        auto writeLengths = [&](const fs::path& dir, bool fOver) {
            json lengths = JsonRead(dir / "Dialog" / "lengths.json");
            if (!lengths.is_object()) lengths = json::object();
            if (const auto itl = cap.mplength.find(d.lang); itl != cap.mplength.end())
                for (const auto& [id, dt] : itl->second)
                    if (const int idUsa = IdTextUsa(id); idUsa >= 0)
                        if (const std::string k = std::to_string(idUsa); fOver || !lengths.contains(k)) lengths[k] = std::round(double(dt) * 1000.0) / 1000.0;
            if (!lengths.empty()) FWriteJson(dir / "Dialog" / "lengths.json", lengths);
        };
        writeLengths(dirText, true);
        if (dirText != dirLang) writeLengths(dirLang, false);
        // the movies' sound in this language, by the movie's name (not the logos, credits and extras: no speech, or
        // other edits on other discs)
        for (const CONVLANGFILE& f : afile)
        {
            if (f.kind != "movie" || f.name.empty()) continue;
            if (f.name.rfind("Logo", 0) == 0 || f.name.rfind("Extra", 0) == 0 || f.name == "Credits") continue;
            const std::string name = StrMovieUsa(f.name);
            if (name.empty()) continue;   // (a movie the USA disc does not have)
            // (a movie without speech has only the stream 0: every disc plays its own)
            const int track = CLanguagesDisc() > 1 || g_disc.Region() == DISCREGION::Korea ? MovieAudioStream(d.lang) : 0;
            const fs::path base = dirLang / "Movies" / cane::path(name);
            fs::path have = o.fReplace ? fs::path() : PathExistingAudio(base);
            const std::string part = g_disc.FConverted() ? g_disc.PathPart(f.isector, "audio" + std::to_string(track)) : std::string();
            // (the installation's part: its own file, not a mod's)
            std::string partInstalled;
            json* pent = nullptr;
            json* ppart = nullptr;
            if (fMove)
                if (const auto it = mpsector.find(f.isector); it != mpsector.end() && it->second->contains("audio"))
                {
                    pent = it->second;
                    for (auto& a : (*pent)["audio"])
                        if (a.value("track", -1) == track) { ppart = &a; partInstalled = cane::utf8(install / cane::path(a.value("path", ""))); }
                }
            if (have.empty())
            {
                if (!part.empty())
                {
                    fs::path dst = base;
                    dst += cane::path(part).extension();
                    if (ppart && !partInstalled.empty() && fs::is_regular_file(cane::path(partInstalled), ec))
                    {
                        if (!FMoveFile(cane::path(partInstalled), dst)) { std::fprintf(stderr, "import-languages: cannot move %s\n", partInstalled.c_str()); return 1; }
                    }
                    else if (!FCopyFile(cane::path(part), dst))
                    {
                        std::fprintf(stderr, "import-languages: cannot write %s\n", cane::utf8(dst).c_str());
                        return 1;
                    }
                    have = dst;
                }
                else if (!g_disc.FConverted())
                {
                    std::vector<uint8_t> abVideo;
                    std::map<int, MOVIEAUDIOTRACK> mpaudio;
                    FK fk;
                    fk.isector = f.isector;
                    fk.cb = f.cb;
                    if (!FDemuxMovie(fk, abVideo, mpaudio)) continue;
                    const auto it = mpaudio.find(track);
                    if (it == mpaudio.end()) continue;
                    const std::vector<uint8_t> abOut = AbFlac(it->second.rate, 2, it->second.asample.data(), it->second.asample.size() / 2, &error);
                    if (abOut.empty()) continue;
                    have = base;
                    have += ".flac";
                    if (!FWriteBytes(have, abOut)) { std::fprintf(stderr, "import-languages: cannot write %s\n", cane::utf8(have).c_str()); return 1; }
                }
                else continue;
                ++cwritten;
            }
            else
            {
                std::vector<uint8_t> ab;
                if (!part.empty())
                {
                    if (cane::path(part) != have && FBetterLine(LineSound(cane::path(part)), LineSound(have))) ab = AbReadFile(cane::path(part));
                }
                else if (!g_disc.FConverted() && LineSound(have).rate < 32000)   // (the discs' lower rates: 16 and 22 kHz)
                {
                    std::vector<uint8_t> abVideo;
                    std::map<int, MOVIEAUDIOTRACK> mpaudio;
                    FK fk;
                    fk.isector = f.isector;
                    fk.cb = f.cb;
                    if (FDemuxMovie(fk, abVideo, mpaudio))
                        if (const auto it = mpaudio.find(track); it != mpaudio.end() && it->second.rate > 0 &&
                            FBetterLine({it->second.rate, double(it->second.asample.size() / 2) / it->second.rate}, LineSound(have)))
                            ab = AbFlac(it->second.rate, 2, it->second.asample.data(), it->second.asample.size() / 2, &error);
                }
                if (!ab.empty())
                {
                    if (!FReplaceSound(have, ab)) { std::fprintf(stderr, "import-languages: cannot replace %s\n", cane::utf8(have).c_str()); return 1; }
                    ++cbetter;
                }
                if (ppart && !partInstalled.empty() && cane::path(partInstalled) != have) fs::remove(cane::path(partInstalled), ec);
            }
            if (ppart)
            {
                asetMoved.insert(ppart->value("path", ""));
                (*ppart)["path"] = "@languages/" + RelOf(have, out);
            }
            if (++idone % 10 == 0) { std::printf("%s %zu %zu %s\n", o.szProgress, std::min(idone, cwork), cwork, d.key.c_str()); std::fflush(stdout); }
        }
    }
    // the installation's manifests: the moved files' new paths (extraction_manifest.json), and the inventory without
    // them (installation.json: "Verify files" checks the installation's own files)
    if (fMove)
    {
        manifest["languages_ids"] = SZ_LANGUAGE_IDS;
        if (!FWriteJson(install / "extraction_manifest.json", manifest)) { std::fprintf(stderr, "import-languages: cannot write the manifest\n"); return 1; }
        json inv = JsonRead(install / "installation.json");
        if (inv.is_object() && inv.contains("files") && inv["files"].is_array())
        {
            json files = json::array();
            for (const auto& f : inv["files"])
                if (!asetMoved.count(f.value("path", ""))) files.push_back(f);
            // (the manifest itself is one of the inventory's files)
            std::ifstream in(cane::paths::ioPath(install / "extraction_manifest.json"), std::ios::binary);
            const std::string abManifest((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            for (auto& f : files)
                if (f.value("path", "") == "extraction_manifest.json")
                {
                    f["size"] = abManifest.size();
                    f["sha256"] = cane::sha256Hex(abManifest.data(), abManifest.size());
                }
            inv["files"] = files;
            inv["languages_dir"] = cane::utf8(out);
            FWriteJson(install / "installation.json", inv);
        }
        // the emptied language folders
        for (const char* sub : {"Dialog", "Movies"})
        {
            const fs::path root = install / sub;
            if (!fs::is_directory(root, ec)) continue;
            std::vector<fs::path> adir;
            for (auto it = fs::recursive_directory_iterator(root, ec); it != fs::recursive_directory_iterator(); it.increment(ec))
                if (it->is_directory(ec)) adir.push_back(it->path());
            std::sort(adir.rbegin(), adir.rend());
            for (const fs::path& p : adir) fs::remove(p, ec);   // (only empty ones go)
            fs::remove(root, ec);
        }
    }
    std::printf("%s %zu %zu done\n", o.szProgress, cwork, cwork);
    std::printf("import-languages: %s: %zu languages, %d files written, %d already there, %d replaced by the better recording%s\n", disc.c_str(), adest.size(),
                cwritten, ckept, cbetter, fMove ? " (the installation's own moved into the folder)" : "");
    return 0;
}

// (ps3lang.cpp) every language's text of the open disc by USA id (the disc's encoding): the crawl's capture
bool FConvertLanguageTexts(std::map<int, std::map<int, std::string>>& mptext, std::string& error)
{
    CAPTURE cap;
    g_plangcapture = &cap;
    std::vector<CONVLANGFILE> afile;
    const int langSave = g_nLang;
    g_nLang = LanguageOfDiscIndex(0);
    // (Sly 3: every world of the disc loaded once, its text captured as it loads; Sly 2's converter crawl reads Sly 2's
    // boot world table)
    bool f = true;
    InitClasses();
    for (int iworld = 0; iworld < sly3::CWORLD && f; ++iworld)
    {
        const FK fk = g_disc.FkWorld(iworld);
        if (fk.cb == 0) continue;
        auto psw = std::make_unique<SW>();
        psw->filter = iworld;
        std::size_t cbRead = 0, cbFile = 0;
        if (!FLoadWorldBytes(psw.get(), fk, g_disc.ReadWorld(fk), "", &cbRead, &cbFile))
        {
            error = "world " + std::to_string(iworld) + " did not load";
            f = false;
        }
    }
    (void)afile;
    g_plangcapture = nullptr;
    g_nLang = langSave;
    mptext = std::move(cap.mptext);
    return f;
}

const std::vector<std::shared_ptr<const LANGFONT>>& ApfontLanguageStore() { return s_afont; }

int DumpWorldIdsCommand(const std::string& pathOut)
{
    InitClasses();
    std::ofstream out(cane::path(pathOut), std::ios::trunc | std::ios::binary);
    const char* szKey = g_nLang < LANG_Max ? s_aszGameName[g_nLang] : SzLangStoreKey(g_nLang);
    int cworld = 0;
    for (int iworld = 0; iworld < sly3::CWORLD; ++iworld)
    {
        const FK fk = g_disc.FkWorld(iworld);
        if (fk.cb == 0) continue;
        auto psw = std::make_unique<SW>();
        psw->filter = iworld;
        g_sound.adialog.clear();
        std::size_t cbRead = 0, cbFile = 0;
        if (!FLoadWorldBytes(psw.get(), fk, g_disc.ReadWorld(fk), "", &cbRead, &cbFile))
        {
            std::fprintf(stderr, "dump-world-ids: world %d did not load\n", iworld);
            return 1;
        }
        json text = json::array(), lines = json::array();
        for (const auto& [id, str] : psw->atext) text.push_back({id, IdTextUsa(id), Utf8OfGameText(str)});
        for (const SNDSTREAM& e : g_sound.adialog)
        {
            const std::string file = e.fk.isector >= CDisc::ISECTOR_EXTERNAL ? g_disc.PathOf(e.fk.isector) : std::string();
            lines.push_back({e.id, IdTextUsa(e.id), e.oidSpeaker, std::round(double(e.tLength) * 1000.0) / 1000.0, file, e.fk.isector, e.fk.cb});
        }
        out << json{{"disc", g_disc.SzDisc()}, {"language", szKey ? szKey : "?"}, {"world", iworld}, {"text", text}, {"lines", lines}}.dump() << '\n';
        ++cworld;
    }
    out.flush();
    if (!out) { std::fprintf(stderr, "dump-world-ids: cannot write %s\n", pathOut.c_str()); return 1; }
    std::printf("dump-world-ids: %s: %d worlds in %s\n", pathOut.c_str(), cworld, szKey ? szKey : "?");
    return 0;
}
