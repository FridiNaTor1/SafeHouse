#pragma once

// The languages beyond the disc's own (PC QoL, lang 2026-11-10; notes/LANG_2026-11-10.md, MODDING.md "Languages").
//
// Every Sly 3 installation (USA, Europe, Korea) shares one languages folder, `sly3-languages` beside the installations
// (the launcher's --languages-dir; default: the installation's parent folder). Each language is a folder there, and
// the mods folder's `Languages/<folder>/` adds to it or overrides single files:
//
//   <Folder>/                   "French", "Korean", "English (UK)", "Klingon": the folder name is the key; the game's
//                               14 language names ("English" .. "Chinese") are those languages
//     language.json             optional: {"name": "Français", "code": "fr", "script": "latin" | "korean",
//                               "text": "<folder>", "voice": "<folder>" (what is missing comes from there; default
//                               English), "source": "Europe v1.00 (SCES-53409)" (the disc it came from), "ids": "USA"}
//     Text.json                 the strings by USA text id (the Mods/Text format: textmod.h)
//     Font.bin                  the source disc's text fonts (langfont.h): the letters the played disc's fonts lack
//     Dialog/**/<line>.flac|wav|vag   dialog lines by USA line id (= the subtitle's text id); any subfolders
//     Dialog/lengths.json       optional: {"<line>": seconds} (the world files' line lengths; default: the audio's); also
//                               for a line without a file here: how long the fallback voice's line lasts
// "English (UK)" has only the lines the European disc recorded again (lineids.inc); the others are "English"'s, in the
// better of both discs' sound.
//     Movies/<Name>.flac|wav    a movie's sound by its name on the USA disc ("Movie 303", ...: region.h StrMovieUsa)
//
// Every number is a USA id (region.h IdText / IdTextUsa; folders made before the whole mapping existed: langids.h). The
// disc's own languages play from the world files as before. A language the disc lacks is offered on the title's language
// menu (region.h CLanguages) and, chosen, plays the world files' text and dialog of LangWorld() with the folder's
// strings, lines and movie sound over them. Text no font here can show falls back to the disc's; single letters without
// a glyph lose their accent.

#include "disc.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

struct LANGFONT;
struct SELEM;

// What a text's font needs to have (language.json "script"; "latin" the default): Latin letters, the Japanese kana, the
// Korean build's Hangul jamo.
enum LANGSCRIPT : int { SCRIPT_Latin, SCRIPT_Japanese, SCRIPT_Korean };
int DiscScript();                 // the played disc's
bool FScriptShown(int script);    // the disc's fonts or the languages folder's have its glyphs

// Scans the languages folder (g_disc.DirLanguages()) and the mods folder's Languages/ (after g_disc.FOpen, before
// InitLanguage; registers every dialog line as an external file: disc.h IsectorExternal).
void InitLanguageStore();
// The store languages offered on this disc (not the disc's own, not ones taken from this very disc), in menu order.
const std::vector<int>& AlangStoreOffered();
// A store language's folder name (custom languages; nullptr: none).
const char* SzLangStoreKey(int lang);
const char* SzLangStoreCode(int lang);
// The language of a folder name (-1: none).
int LangStoreOfKey(const char* key);
// The language a Settings.ini "Language" stands for on this disc (-1: none): a folder's name, or the disc's own language
// for its variant from this disc ("English (UK)" on the European one).
int LangOfSetting(const std::string& key);
// The fonts of the languages folder (langfont.h; screenrt.cpp adds their glyphs to the disc's).
const std::vector<std::shared_ptr<const LANGFONT>>& ApfontLanguageStore();
// A custom language's display name in the game's text encoding ("" for the game's 14: the disc's text names them).
std::string StrLangStoreDisplayName(int lang);
// The disc language a store language's text comes from when it has none of its own (-1: none / its own).
int LangStoreTextFallback(int lang);

// g_nLang's text comes from the store (it is not the disc's, and its text can be shown), and that text's language
// / script.
bool FStoreTextShown();
int LangStoreTextLanguage();
bool FStoreTextWide();
// The text's language as a code ("en", "fr", "nb", "ja", a custom language's own): the names of the trophies.
std::string StrIsoLanguageText();

// (LoadTextFromBrx) g_nLang's store strings over the world's (USA ids mapped to the disc's: region.h IdText): a
// language the disc lacks (fDiscMods false), or the mods folder's Mods/Languages/<key>/Text.json over a disc language
// (fDiscMods true: counted as a text mod).
void ApplyLanguageStoreText(std::vector<std::pair<int, std::string>>& atext, bool fDiscMods);
// (LoadMusicFromBrx) g_nLang's store dialog line for the disc's line id: its key (an external sector) and length; or only
// its length, for a line the language has in the fallback voice (fk and tLength come in as the disc's).
bool FLanguageStoreDialog(int idLineDisc, FK& fk, float& tLength);
// (the movie player) g_nLang's store sound for a movie ("": none: the disc's own track).
std::string PathLanguageStoreMovieAudio(const FK& fk);

// UTF-8 Latin text for the disc's font and the languages folder's: the accents neither has dropped, typographic marks
// they lack plain; lang (region.h LANGUAGE, -1 none) folds German / Danish / Norwegian letters their own way (ae, oe, aa).
std::string StrFoldLatinForWideFont(const std::string& utf8, int lang = -1);
// ASCII only (every accent and typographic mark plain: text comparisons).
std::string StrFoldLatinPlain(const std::string& utf8);
// The game's language names as folders ("English", "French", ...: textmod.h SzLanguageModName).
int LangOfGameName(const std::string& name);

// (--import-languages) the world loaders report every language's strings and dialog lines while this is set.
struct LANGCAPTURE
{
    virtual ~LANGCAPTURE() = default;
    virtual void Text(int lang, int id, const std::string& str) = 0;          // the disc's id and encoding
    virtual void Dialog(int lang, int id, const FK& fk, float tLength) = 0;   // the disc's line id
    virtual void Font(const SELEM& set) { (void)set; }                        // a font of a screen object
};
extern LANGCAPTURE* g_plangcapture;

// --import-languages: the source opened as g_disc (a disc image, a converted installation) into the languages folder
// `dirOut`. Writes Text.json, the dialog lines, the movies' sound and language.json of every language of the source
// the folder lacks (or all with fReplace). fMove (an installation): the installation's own language files are moved
// into the folder (or deleted, when the folder has the same already) and its manifests point there ("@languages/":
// the converter's install, and the launcher's "share this installation's languages"). Prints "progress N M item".
struct LANGIMPORT
{
    std::string dirOut;
    std::string dirInstall;          // the installation to move from (fMove), else ""
    bool fMove = false;
    bool fReplace = false;
    std::vector<std::string> alangOnly;   // only these (folder names), else every language of the source
    const char* szProgress = "progress";  // the progress lines' word (the converter's install: "languages")
};
int ImportLanguagesCommand(const LANGIMPORT& opts);
// The menus' button glyphs of a text (USA id) from a disc with the other confirm button, as the played disc has them
void MenuButtonGlyphs(int idUsa, std::string& str, bool fToCircle);
// --language-selftest DIR: the parts that need no disc, in a temporary folder (langcheck.cpp).
int LanguageSelftestCommand(const std::string& dirTmp);
// --list-languages: the available languages as JSON lines (the launcher's languages list).
int ListLanguagesCommand();
// --dump-world-ids FILE: every world's strings and dialog lines as the chosen language shows and plays them, by the disc's
// id and the USA id, one JSON line per world (tools/sly3-lang/text-ids.py makes and checks the id ranges from it).
int DumpWorldIdsCommand(const std::string& pathOut);
