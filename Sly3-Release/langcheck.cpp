// --language-selftest DIR (no disc): the id mapping (textids.h), the Font.bin format (langfont.h) and the renumbering of
// languages folders older versions made from a European disc (langids.h), in a temporary folder.
#include "langfont.h"
#include "langids.h"
#include "langstore.h"
#include "region.h"
#include "textids.h"

#include "../platform/platform.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>

namespace fs = std::filesystem;

namespace
{
int s_ccheck, s_cfail;
void Check(bool f, const char* sz)
{
    ++s_ccheck;
    if (f) return;
    ++s_cfail;
    std::printf("language selftest: FAILED: %s\n", sz);
}

void Write(const fs::path& path, const std::string& str)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << str;
}

std::map<std::string, std::string> MpFiles(const fs::path& root)
{
    std::map<std::string, std::string> mp;
    for (const auto& e : fs::recursive_directory_iterator(root))
        if (e.is_regular_file() && e.path().filename() != ".renumber.lock")
        {
            std::ifstream in(e.path(), std::ios::binary);
            mp[cane::utf8(e.path().lexically_relative(root).generic_u8string())] = std::string(std::istreambuf_iterator<char>(in), {});
        }
    return mp;
}

SELEM Font(std::initializer_list<uint32_t> ach, float dx)
{
    SELEM set;
    set.kind = SELEMK_Set;
    set.asub.assign(1, SELEM{});
    for (uint32_t ch : ach)
    {
        SELEM glyph;
        glyph.kind = SELEMK_Sprite;
        glyph.idx = uint32_t(set.asub.size());
        SPOLY poly{};
        poly.rgba = ch;
        poly.axy = {{int16_t(ch), -5}, {7, int16_t(-int(ch))}, {0, 1}};
        poly.ab = {1, 0, 1};
        glyph.apoly.push_back(poly);
        set.aul.push_back(ch);
        set.ag.push_back(dx);
        set.asub.push_back(glyph);
    }
    return set;
}

// The European import of an older version, one language: the file names and Text.json keys were the numbers below.
void MakeOldFolder(const fs::path& root)
{
    const std::string source = "Europe v1.00 (SCES-53409)";
    Write(root / "French/Text.json", nlohmann::json{{"language", "French"}, {"source", source},
        {"strings", {{"10", "disc 8"}, {"200", "disc 200"}, {"5000", "disc 5000"}}}}.dump());
    Write(root / "French/language.json", nlohmann::json{{"name", "Fran\xC3\xA7" "ais"}, {"source", source}}.dump());
    Write(root / "French/Dialog/Venice/2057.flac", "line 2057");
    Write(root / "French/Dialog/Venice/2059.flac", "line 2059");
    Write(root / "French/Dialog/lengths.json", "{\"2057\": 1.5}");
    Write(root / "French/Movies/Movie 343.flac", "movie 343");
    // (its English text and its English lines, the USA disc's recordings and its own)
    Write(root / "English (UK)/Text.json", nlohmann::json{{"language", "English (UK)"}, {"source", source}, {"strings", {{"200", "disc 200"}}}}.dump());
    Write(root / "English (UK)/language.json", nlohmann::json{{"voice", "English"}, {"source", source}}.dump());
    Write(root / "English/Dialog/Shared/2057.wav", "line 2057");
    Write(root / "English/Dialog/Shared" / (std::to_string(sly3ids::IdEuropeOfUsa(sly3ids::c_aidLineRecordedAgain[0])) + ".wav"), "own take");
    Write(root / "English/Dialog/lengths.json", "{\"2057\": 1.5}");
    Write(root / "Klingon/Text.json", "{\"strings\": {\"10\": \"own\"}}");
    Write(root / "Klingon/Dialog/2057.wav", "own");
}
}  // namespace

int LanguageSelftestCommand(const std::string& dirTmp)
{
    const fs::path tmp = cane::path(dirTmp);
    std::error_code ec;
    if (fs::exists(tmp / "languages", ec)) { std::printf("language selftest: %s/languages exists already\n", dirTmp.c_str()); return 1; }
    // the ids
    int ceurope = 0;
    for (int id = 0; id < sly3ids::c_idUsaMax; ++id)
        if (const int idEurope = sly3ids::IdEuropeOfUsa(id); idEurope >= 0) ceurope += sly3ids::IdUsaOfEurope(idEurope) == id;
    Check(ceurope > 5000, "the ids there and back");
    Check(sly3ids::IdMovieUsaOfEurope(343) == 303 && sly3ids::IdMovieUsaOfEurope(342) == 338, "the movies' ids");
    // Font.bin
    FONTCAPTURE capture;
    SELEM font = Font({'A', 0xE9, 0x1112}, 9.5f);
    capture.Add(font);
    font.idx = 2;
    capture.Add(font);
    font.idx = IELEM_FONT_ICONS;
    capture.Add(font);
    std::vector<uint8_t> ab = AbLanguageFont(capture);
    const auto pfont = PlangfontFromBytes(ab);
    Check(pfont && pfont->mpfont.size() == 2 && pfont->FHas(0xE9) && pfont->FHas(0x1112, 2) && !pfont->FHas('B') && !pfont->FHas('A', 1), "Font.bin there and back");
    if (pfont)
    {
        const auto pset = PsetWithLanguageGlyphs(Font({'A', 'B'}, 3.0f), 0, *pfont);
        Check(pset && pset->aul == std::vector<uint32_t>({'A', 'B', 0xE9, 0x1112}) && pset->ag == std::vector<float>({3.0f, 3.0f, 9.5f, 9.5f}) &&
              pset->asub.size() == 5 && pset->asub[3].apoly.size() == 1 && pset->asub[3].apoly[0].axy == font.asub[2].apoly[0].axy,
              "the glyphs a font lacks come from Font.bin, its own stay");
        Check(!PsetWithLanguageGlyphs(Font({'A', 0xE9, 0x1112}, 3.0f), 0, *pfont), "a font that has them all stays");
    }
    {
        FONTCAPTURE jamo;
        SELEM korean = Font({'A', 0x1100, 0x2009}, 9.5f);
        jamo.Add(korean);
        if (const auto pjamo = PlangfontFromBytes(AbLanguageFont(jamo)))
        {
            const auto pset = PsetWithLanguageGlyphs(Font({'A', 0x2009, 0x201C}, 3.0f), 0, *pjamo);
            Check(pset && pset->aul == std::vector<uint32_t>({'A', 0x1100, 0x2009, 0x201C}) && pset->ag == std::vector<float>({3.0f, 9.5f, 9.5f, 3.0f}),
                  "a Hangul font's jamo come with their widths");
        }
    }
    ab.pop_back();
    Check(!PlangfontFromBytes(ab), "a cut Font.bin is refused");
    // a folder of an older version
    const fs::path root = tmp / "languages";
    MakeOldFolder(root);
    auto usa = [](int idEurope) { return std::to_string(sly3ids::IdUsaOfEurope(idEurope)); };
    auto check = [&](const char* sz) {
        const auto mp = MpFiles(root);
        auto str = [&](const std::string& name) { const auto it = mp.find(name); return it == mp.end() ? std::string("?") : it->second; };
        const auto j = nlohmann::json::parse(str("French/Text.json"), nullptr, false);
        Check(j.is_object() && j.value("ids", "") == "USA" && j["strings"].size() == 3 && j["strings"].value(usa(8), "") == "disc 8" &&
              j["strings"].value(usa(200), "") == "disc 200" && j["strings"].value(usa(5000), "") == "disc 5000", sz);
        Check(str("French/Dialog/Venice/" + usa(2057) + ".flac") == "line 2057" && str("French/Dialog/Venice/" + usa(2059) + ".flac") == "line 2059" &&
              str("French/Movies/Movie 303.flac") == "movie 343" && mp.size() == 15, sz);
        const auto jl = nlohmann::json::parse(str("French/Dialog/lengths.json"), nullptr, false);
        Check(jl.is_object() && jl.size() == 1 && jl.value(usa(2057), 0.0) == 1.5, sz);
        const std::string own = std::to_string(sly3ids::c_aidLineRecordedAgain[0]) + ".wav";
        Check(str("English/Dialog/Shared/" + usa(2057) + ".wav") == "line 2057" && str("English (UK)/Dialog/Shared/" + own) == "own take" &&
              str("English/Dialog/lengths.json") == str("English (UK)/Dialog/lengths.json"), sz);
        Check(RelOfOldManifest("@languages/English/Dialog/Shared/" + std::to_string(sly3ids::IdEuropeOfUsa(sly3ids::c_aidLineRecordedAgain[0])) + ".wav", root) ==
              "@languages/English (UK)/Dialog/Shared/" + own, "an old installation's path to its own recording");
        Check(str("Klingon/Text.json") == "{\"strings\": {\"10\": \"own\"}}" && str("Klingon/Dialog/2057.wav") == "own", "a player's own folder stays");
        Check(RelOfOldManifest("@languages/French/Dialog/Venice/2057.flac", root) == "@languages/French/Dialog/Venice/" + usa(2057) + ".flac",
              "an old installation's path");
    };
    UpgradeLanguageFolders(root);
    check("an old European folder renumbered");
    const auto mpDone = MpFiles(root);
    UpgradeLanguageFolders(root);
    Check(MpFiles(root) == mpDone, "a renumbered folder stays");
    // interrupted half way: the text done, one line moved
    fs::remove_all(root, ec);
    MakeOldFolder(root);
    const auto mpOld = MpFiles(root);
    UpgradeLanguageFolders(root);
    Write(root / "French/language.json", mpOld.at("French/language.json"));
    fs::rename(root / "French/Dialog", root / "French/Dialog.renumbered", ec);
    fs::create_directories(root / "French/Dialog/Venice", ec);
    fs::rename(root / ("French/Dialog.renumbered/Venice/" + usa(2059) + ".flac"), root / "French/Dialog/Venice/2059.flac", ec);
    UpgradeLanguageFolders(root);
    check("an interrupted renumbering goes on");
    fs::remove_all(root, ec);
    // the menus' button lines between the two conventions
    std::string sz = "&2X&.: cancel\n&2+&. : move\n&2O&. : accept";
    MenuButtonGlyphs(0x3A, sz, false);
    Check(sz == "&2T&.: cancel\n&2+&. : move\n&2X&. : accept", "Circle / Cross lines as Cross / Triangle");
    MenuButtonGlyphs(0x3A, sz, true);
    Check(sz == "&2X&.: cancel\n&2+&. : move\n&2O&. : accept", "and back");
    sz = "&2O&. : overwrite\n&2S&. : erase";
    MenuButtonGlyphs(0x35, sz, false);
    Check(sz == "&2X&. : overwrite\n&2S&. : erase", "Square stays on the overwrite page");
    sz = "&2S&. : erase";
    MenuButtonGlyphs(0x32, sz, false);
    Check(sz == "&2O&. : erase", "the Korean build's erase button");
    sz = "Jump: &2X&.";
    MenuButtonGlyphs(0x200, sz, true);
    Check(sz == "Jump: &2X&.", "a game control's button stays");
    std::printf("language selftest: %d checks, %d failed\n", s_ccheck, s_cfail);
    return s_cfail ? 1 : 0;
}
