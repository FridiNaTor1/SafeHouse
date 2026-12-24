// See region.h.
#include "region.h"
#include "game/sly3.h"

#include "disc.h"
#include "langstore.h"
#include "textmod.h"

#include <algorithm>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>

int g_nLang = LANG_English;
int g_nLangChosen = -1;

namespace
{
uint32_t Le32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }

// orig 0x1A2C48: the region's {count, list} (the executable's table 0x2BFBD0, read at the disc's own addresses:
// the European build's table has another entry, "america3")
bool FRegionLanguages(int& c, uint32_t& vaList)
{
    if (!g_disc.FIsOpen()) return false;
    const uint32_t va = g_disc.VaRegion(S3VA(0x2BFBD0)) + 8u * uint32_t(g_disc.IregionLanguages());
    c = int(Le32(g_disc.PbElfOwn(va, 4)));
    vaList = Le32(g_disc.PbElfOwn(va + 4, 4));
    return c > 0 && c <= LANG_Max;
}

const char* const s_aszLang[LANG_Max] = {"english", "french", "italian", "german", "spanish", "dutch", "portuguese",
                                        "danish", "finnish", "norwegian", "swedish", "japanese", "korean", "chinese"};
// The European build's language ids (the Korean disc's text, dialog and movie sound: 13), in the order of the port's
// LANGUAGE enum.
constexpr int s_aPalLanguageId[] = {1, 2, 3, 4, 5, 7, 6, 8, 11, 9, 10, 12, 13, 14};

int DiscLanguageId(int lang)
{
    if (!g_disc.FEuropeanBuild()) return lang;
    return lang >= 0 && lang < int(std::size(s_aPalLanguageId)) ? s_aPalLanguageId[lang] : -1;
}

// The PC's language (the system locale: LANG / LC_ALL / LC_MESSAGES on Linux, the user locale on Windows) as the
// console's would be: its ISO 639 code.
std::string SzSystemLanguage()
{
    for (const char* var : {"LC_ALL", "LC_MESSAGES", "LANG", "LANGUAGE"})
    {
        const char* sz = std::getenv(var);
        if (!sz || !*sz) continue;
        const std::string code(sz, std::strcspn(sz, "_.@:-"));
        if (!code.empty() && code != "C" && code != "POSIX") return code;
    }
#ifdef _WIN32
    // (setlocale(LC_ALL, "") only to read the user's locale name: the process stays in the "C" locale, or every
    // later printf / strtod / sscanf of a number uses the user's decimal comma, e.g. Swedish or German Windows)
    const std::string old = std::setlocale(LC_ALL, nullptr) ? std::setlocale(LC_ALL, nullptr) : "C";
    const char* sz = std::setlocale(LC_ALL, "");
    const std::string name = sz ? std::string(sz, std::strcspn(sz, "_.@:-")) : std::string();
    std::setlocale(LC_ALL, old.c_str());
    if (!name.empty()) return name;
#endif
    return "";
}

int LanguageOfIso(const std::string& code)
{
    static const struct { const char* iso; int lang; } s_a[] = {
        {"en", LANG_English}, {"fr", LANG_French}, {"it", LANG_Italian}, {"de", LANG_German}, {"es", LANG_Spanish},
        {"nl", LANG_Dutch}, {"pt", LANG_Portuguese}, {"da", LANG_Danish}, {"fi", LANG_Finnish}, {"no", LANG_Norwegian},
        {"nb", LANG_Norwegian}, {"nn", LANG_Norwegian}, {"sv", LANG_Swedish}, {"ja", LANG_Japanese},
        {"ko", LANG_Korean}, {"zh", LANG_Chinese},
        // (Windows locale names)
        {"English", LANG_English}, {"French", LANG_French}, {"Italian", LANG_Italian}, {"German", LANG_German},
        {"Spanish", LANG_Spanish}, {"Dutch", LANG_Dutch}, {"Portuguese", LANG_Portuguese}, {"Danish", LANG_Danish},
        {"Finnish", LANG_Finnish}, {"Norwegian", LANG_Norwegian}, {"Swedish", LANG_Swedish}, {"Japanese", LANG_Japanese}};
    for (const auto& e : s_a)
        if (code == e.iso) return e.lang;
    return -1;
}
}

int CLanguagesDisc()
{
    int c = 0;
    uint32_t va = 0;
    return FRegionLanguages(c, va) ? c : 1;
}

int LanguageFromDiscId(int id)
{
    if (!g_disc.FEuropeanBuild() || g_fPs3World) return id;
    const auto* found = std::find(std::begin(s_aPalLanguageId), std::end(s_aPalLanguageId), id);
    return found == std::end(s_aPalLanguageId) ? -1 : int(found - std::begin(s_aPalLanguageId));
}

int MovieAudioStream(int lang)
{
    return g_disc.FEuropeanBuild() ? DiscLanguageId(lang) : lang + 1;
}

int MovieAudioStream() { return MovieAudioStream(LangWorld()); }

int LanguageOfDiscIndex(int i)
{
    int c = 0;
    uint32_t va = 0;
    if (!FRegionLanguages(c, va) || i < 0 || i >= c) return LANG_English;
    return LanguageFromDiscId(int(Le32(g_disc.PbElfOwn(va + 4u * uint32_t(i), 4))));
}

bool FLanguageOnDisc(int lang)
{
    for (int i = 0, c = CLanguagesDisc(); i < c; ++i)
        if (LanguageOfDiscIndex(i) == lang) return true;
    return false;
}

int CLanguages() { return CLanguagesDisc() + int(AlangStoreOffered().size()); }

int LanguageOfIndex(int i)
{
    const int cDisc = CLanguagesDisc();
    if (i < cDisc) return LanguageOfDiscIndex(i);
    const std::vector<int>& a = AlangStoreOffered();
    return i - cDisc < int(a.size()) ? a[size_t(i - cDisc)] : LANG_English;
}

bool FLanguageAvailable(int lang)
{
    if (FLanguageOnDisc(lang)) return true;
    for (int l : AlangStoreOffered())
        if (l == lang) return true;
    return false;
}

int LangWorld()
{
    if (FLanguageOnDisc(g_nLang)) return g_nLang;
    // (a store language's text taken from one of the disc's own: a dub with the disc's subtitles)
    const int langText = LangStoreTextFallback(g_nLang);
    if (langText >= 0 && FLanguageOnDisc(langText)) return langText;
    return FLanguageOnDisc(LANG_English) ? LANG_English : LanguageOfDiscIndex(0);
}

int LangText() { return FLanguageOnDisc(g_nLang) ? g_nLang : FStoreTextShown() ? LangStoreTextLanguage() : LangWorld(); }


bool FKoreanTextShown() { return g_disc.Region() == DISCREGION::Korea && !FStoreTextShown(); }

const char* SzLanguage(int lang) { return lang >= 0 && lang < LANG_Max ? s_aszLang[lang] : SzLangStoreKey(lang); }

// orig 0x1A2BD0
void SetLanguage(int lang) { g_nLang = lang == -1 ? LanguageOfDiscIndex(0) : lang; }

void InitLanguage()
{
    g_nLangChosen = -1;
    // orig 0x1A2DA0(sceScfGetLanguage()): the console's language when the disc has it, else the region's first.
    int lang = LanguageOfIso(SzSystemLanguage());
    // (testing: SLY2_LANGUAGE=<name or id> picks a language the way the console's setting would)
    const char* sz = std::getenv("SLY2_LANGUAGE");
    if (sz && *sz)
    {
        lang = -1;
        for (int i = 0; i < LANG_Max; ++i)
            if (std::strcmp(sz, s_aszLang[i]) == 0) lang = i;
        if (lang < 0 && sz[0] >= '0' && sz[0] <= '9') lang = std::atoi(sz);
    }
    if (lang < 0 && sz && *sz) lang = LangStoreOfKey(sz);   // (a store language by its folder name)
    const bool available = lang >= 0 && FLanguageAvailable(lang);
    SetLanguage(available ? lang : -1);
    // An explicit choice also lets input replays bypass the first-use menu.
    // The detected system locale only determines the highlighted row.
    if (available && sz && *sz) g_nLangChosen = lang;
    if (CLanguages() > 1)
        std::printf("language: %s (%d on the disc, %d in all)\n", SzLanguage(g_nLang), CLanguagesDisc(), CLanguages());
}

void ApplyLanguageSetting(const std::string& key)
{
    if (key.empty()) return;
    int lang = LangStoreOfKey(key.c_str());
    for (int i = 0; i < LANG_Max && lang < 0; ++i)
        if (key == SzLanguageModName(i)) lang = i;
    if (lang < 0 || !FLanguageAvailable(lang))
    {
        std::printf("language: %s (Settings.ini) is not installed: ignored\n", key.c_str());
        return;
    }
    SetLanguage(lang);
    g_nLangChosen = lang;
    std::printf("language: %s (Settings.ini)\n", key.c_str());
}

bool g_fPs3World = false;

bool FLaterWorldBlockOrder() { return g_fPs3World || g_disc.Region() != DISCREGION::Usa; }

bool FWideText() { return true; }   // orig3 0x119868: Sly 3's text is UTF-16 (Sly 2: the Japanese build's)

namespace
{
// USA id ranges -> the Japanese id (each runs to the next one's start)
struct TEXTIDRANGE { int idUsa, did; };
constexpr TEXTIDRANGE s_aidrJapan[] = {
    {0x000, 0},   // the title's lines; (0..4 are unused debug strings)
    {0x012, 2},   // the memory card messages (the Japanese build has two more before them: 0x12, 0x13)
    {0x019, 3},   // the menus
    {0x06D, 4},   // ("。" 0x70 added) the episode names, the gadgets, ...
    {0x135, 0x282 - 0x135},   // "WE'LL BE RIGHT BACK!" (the Japanese build's 0x282)
    {0x136, 3},   // the jobs' names and goals
    {0x27F, 4},   // (0x282 added) the rest
};
// IDs compared between the retail startup and front-end worlds. Other ranges have different offsets.
int PalTextOffset(int idUsa)
{
    // Both editions store the shop messages in the same order, at different IDs.
    if (idUsa >= 0x12E && idUsa <= 0x137) return -5;
    if ((idUsa >= 3 && idUsa <= 25) || (idUsa >= 0x40 && idUsa <= 0x44) || idUsa == 86) return -2;
    return 0;
}

// the disc's text id ranges (none: the USA ids)
const TEXTIDRANGE* PidrDisc(size_t& c)
{
    c = 0;
    switch (g_disc.Region())
    {
    case DISCREGION::Japan: c = std::size(s_aidrJapan); return s_aidrJapan;
    default: return nullptr;
    }
}
}

// The Japanese and Korean builds' menu buttons (KR: the menus' 0x20 / 0x40 / 0x80 for the European 0x40 / 0x10 / 0x20)
bool FCircleConfirms() { return g_disc.Region() == DISCREGION::Japan || g_disc.Region() == DISCREGION::Korea; }
std::string StrConfirmGlyphs(std::string str)
{
    if (FCircleConfirms())
        for (std::size_t i = 0; i + 2 < str.size(); ++i)
            if (str[i] == '&' && str[i + 1] == '2' && (str[i + 2] == 'X' || str[i + 2] == 'O')) str[i + 2] = str[i + 2] == 'X' ? 'O' : 'X';
    return str;
}
uint32_t BtnMenuConfirm() { return FCircleConfirms() ? 0x20 : 0x40; }
uint32_t BtnMenuBack() { return FCircleConfirms() ? 0x40 : 0x10; }
uint32_t BtnMenuErase() { return FCircleConfirms() ? 0x80 : 0x20; }
const char* SzMenuBackGlyph() { return FCircleConfirms() ? "&2X&." : "&2T&."; }
const char* SzMenuConfirmGlyph() { return FCircleConfirms() ? "&2O&." : "&2X&."; }

int IdText(int idUsa)
{
    if (g_disc.FEuropeanBuild())
        return idUsa + PalTextOffset(idUsa);
    size_t c = 0;
    const TEXTIDRANGE* aidr = PidrDisc(c);
    if (!aidr || idUsa < 0) return idUsa;
    int did = 0;
    for (size_t i = 0; i < c; ++i)
        if (idUsa >= aidr[i].idUsa) did = aidr[i].did;
    return idUsa + did;
}

int IdTextUsa(int id)
{
    if (g_disc.FEuropeanBuild())
    {
        if (id >= 0x129 && id <= 0x132) return id + 5;
        return id >= 0 && id <= 84 && PalTextOffset(id + 2) == -2 ? id + 2 : id;
    }
    size_t c = 0;
    const TEXTIDRANGE* aidr = PidrDisc(c);
    if (!aidr || id < 0) return id;
    for (int i = int(c) - 1; i >= 0; --i)
    {
        const TEXTIDRANGE& r = aidr[i];
        const int idUsa = id - r.did;
        const int idUsaEnd = i + 1 < int(c) ? aidr[i + 1].idUsa : 0x7FFFFFFF;
        if (idUsa >= r.idUsa && idUsa < idUsaEnd) return idUsa;
    }
    return -1;
}

void AppendCh16(std::string& str, uint32_t ch)
{
    if (ch < 0x80) str += char(ch);
    else if (ch < 0x800)
    {
        str += char(0xC0 | (ch >> 6));
        str += char(0x80 | (ch & 0x3F));
    }
    else
    {
        str += char(0xE0 | (ch >> 12));
        str += char(0x80 | ((ch >> 6) & 0x3F));
        str += char(0x80 | (ch & 0x3F));
    }
}

uint32_t ChDecode(const std::string& str, std::size_t ib, std::size_t* pcb)
{
    const auto b = [&](std::size_t i) { return i < str.size() ? uint32_t(uint8_t(str[i])) : 0u; };
    uint32_t ch = b(ib);
    std::size_t cb = 1;
    if (FWideText() && ch >= 0xC0)
    {
        if (ch < 0xE0 && (b(ib + 1) & 0xC0) == 0x80) { ch = ((ch & 0x1F) << 6) | (b(ib + 1) & 0x3F); cb = 2; }
        else if (ch >= 0xE0 && (b(ib + 1) & 0xC0) == 0x80 && (b(ib + 2) & 0xC0) == 0x80)
        {
            ch = ((ch & 0x0F) << 12) | ((b(ib + 1) & 0x3F) << 6) | (b(ib + 2) & 0x3F);
            cb = 3;
        }
    }
    if (pcb) *pcb = cb;
    return ch;
}

bool FTitleNeedsLanguage(bool fTitleInputTaken, bool fContinueSlot)
{
    return !fTitleInputTaken && CLanguages() >= 2 && !fContinueSlot && g_nLangChosen == -1;
}

std::string StrLanguageHelpLabel(float t)
{
    // orig (Europe) 0x1DE1F8's end: the labels of the disc's languages that have one, from the current language on,
    // each 1.75 s
    const uint32_t vaLabels = g_disc.VaLanguageLabels();
    const int c = CLanguages();
    if (!vaLabels || c < 2) return "";
    int icur = 0;
    for (int i = 0; i < c; ++i)
        if (LanguageOfIndex(i) == g_nLang) icur = i;
    int alang[LANG_Max];
    int n = 0;
    for (int i = 0; i < c; ++i)
    {
        const int id = DiscLanguageId(LanguageOfIndex((i + icur) % c));
        if (id >= 0 && id < LANG_Max && Le32(g_disc.PbElfOwn(vaLabels + 4u * uint32_t(id), 4))) alang[n++] = id;
    }
    if (n == 0) return "";
    const int k = int(std::max(0.0f, t) / 1.75f) % n;
    const uint32_t va = Le32(g_disc.PbElfOwn(vaLabels + 4u * uint32_t(alang[k]), 4));
    // The PAL executable stores these labels as Latin-1 (e.g. Norwegian
    // "Språk"), unlike the UTF-16 world strings decoded for the renderer.
    const uint8_t* p = g_disc.PbElfOwn(va, 64);
    std::string label;
    for (int i = 0; i < 64 && p[i]; ++i) AppendCh16(label, p[i]);
    return label;
}

// orig3 0x271928 (with 0x2718D8, the white space), PAL 0x271FB0, KR 0x272898
bool FTextSpace(uint32_t ch) { return ch == ' ' || (ch >= 9 && ch <= 13) || ch == 0xA0 || ch == 0x3000; }
bool FTextBreakAfter(uint32_t ch)
{
    if (FTextSpace(ch) || ch == '-') return true;
    return g_disc.FEuropeanBuild() && (ch == '/' || ch == ':' || ch == 0x2026);
}

int CHangulJamo(uint32_t ch, uint32_t ajamo[3])
{
    if (ch < 0xAC00 || ch > 0xD7A3) return 0;
    const uint32_t s = ch - 0xAC00;
    ajamo[0] = 0x1100 + s / 588;
    ajamo[1] = 0x1161 + (s % 588) / 28;
    ajamo[2] = s % 28 ? 0x11A7 + s % 28 : 0;
    return ajamo[2] ? 3 : 2;
}

bool FHangulHorizontalVowel(uint32_t v) { return v == 0x1169 || v == 0x116D || v == 0x116E || v == 0x1172 || v == 0x1173; }
