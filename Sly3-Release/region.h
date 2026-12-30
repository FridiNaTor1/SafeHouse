#pragma once

// The disc's region and the game's language.
//
// One code base for every disc. What differs by region:
// - the executable's addresses (CDisc translates the USA addresses the port uses: disc.h);
// - the world files' block order (LoadSwFromBrx: the European and Japanese builds read the sound block after the
//   world records, so that a memory card's language is known before the world's text and dialog are chosen);
// - the languages on the disc (the executable's region table 0x2BFBD0: the USA disc English only, the European
//   discs 11, the Japanese disc Japanese only), and with two or more of them the title's language menu (the European
//   build's 0x1DDB68 / 0x1DDFB8 / 0x1DDCA8).
// The world files hold every language's text and dialog lines; the movies hold every language's sound track.

#include <cstddef>
#include <cstdint>
#include <string>

// The game's language ids (the order of the executable's names "english", "french", ...).
enum LANGUAGE : int
{
    LANG_English, LANG_French, LANG_Italian, LANG_German, LANG_Spanish, LANG_Dutch, LANG_Portuguese, LANG_Danish,
    LANG_Finnish, LANG_Norwegian, LANG_Swedish, LANG_Japanese, LANG_Korean, LANG_Chinese, LANG_Max
};

// orig 0x2E1E54 (USA): the language of the text, the dialog and the movies' sound.
extern int g_nLang;
// orig (Europe) 0x2CA958: the language chosen on the title's menu this session, or -1. It wins over a save's.
extern int g_nLangChosen;
// Set only by a standalone sea launch. Package speech can be localized
// even when the disc lacks the matching native movie or dialogue track.
inline std::string g_seaLocale;

// orig 0x1A2C48: the disc's languages (its region's list in the executable); orig 0x1A2C98: their count.
int CLanguagesDisc();
int LanguageOfDiscIndex(int i);
int LanguageFromDiscId(int id);
int MovieAudioStream(int lang);  // the authored stream number for a language on a multilingual disc
int MovieAudioStream();
bool FLanguageOnDisc(int lang);
// (PC) The languages the player can choose: the disc's, then the ones the shared languages folder and the mods
// folder add (langstore.h: other regions' languages, imports, user-made dubs and subtitles). With two or more, the
// title offers the language menu on every disc, as the European build does with its own. Custom languages (not one
// of the game's 14) have ids from LANG_Max on.
int CLanguages();
int LanguageOfIndex(int i);
bool FLanguageAvailable(int lang);
// The language whose world-file data is read (the text block's strings, the dialog lines' keys): g_nLang when the
// disc has it, else the disc's language that the chosen one falls back to (English, else the disc's first).
int LangWorld();
// The language the text is shown in (the port's own text's column, porttext.h): g_nLang, or LangWorld() when the
// chosen language's text cannot be shown with this disc's fonts (Japanese text on the USA / European discs).
int LangText();

// The starting language, after the disc is open (orig: the European / Japanese builds' boot 0x1613D0: the region
// set, then 0x1A2DA0 with the console's language). The PC's language stands in for the console's.
void InitLanguage();
// (PC, Settings.ini "Language") a language set in the settings: chosen for the session (no language menu at the
// title, it wins over a save's); "" or one not installed: nothing changes.
void ApplyLanguageSetting(const std::string& key);
// orig 0x1A2BD0: the language set (-1: the region's first).
void SetLanguage(int lang);
const char* SzLanguage(int lang);

// The world files' later block order (the European and Japanese builds' 0x13DA18).
bool FLaterWorldBlockOrder();

// The PS3 collection's world files: read only by the PS3 HD-asset tools, never by the game. Their
// layout is the European builds' with PS3 changes; every reader that differs checks this flag. Off by default.
extern bool g_fPs3World;

// The Japanese build (SCPS-15090): its text is 16-bit characters (orig JP 0x1184C8) and its fonts are kept by
// character (the screen objects' sets: orig JP 0x215DF8). The port keeps a 16-bit character c >= 0x80 in its
// std::string text as the UTF-8 encoding of c (Utf8Encode / ChDecode), so the text code stays byte based.
bool FWideText();
void AppendCh16(std::string& str, uint32_t ch);
// Text ids. The European build's text lacks a few of the USA build's strings, so its ids are the USA ids moved by 2..5
// (textids.h: the ranges, found and checked from both discs' world files); the dialog lines' ids are their subtitles'.
// The port's own constants are USA ids: IdText gives the disc's id for one (-1: the disc has no such string); ids that
// come from the disc's data (world files, the executable's tables, the scripts) are the disc's already. IdTextUsa is
// the inverse (-1: the disc's string has no USA id).
int IdText(int idUsa);
int IdTextUsa(int id);
// A movie's name ("Movie 343") -> the same movie's on the USA disc ("Movie 303"; "": the USA disc lacks it).
std::string StrMovieUsa(const std::string& name);

// The character at str[ib] (a byte, or a UTF-8 sequence on the Japanese disc); *pcb its length.
uint32_t ChDecode(const std::string& str, std::size_t ib, std::size_t* pcb = nullptr);
// The menus' buttons (the pad's bits). The Japanese build confirms with Circle and goes back with Cross (the menus
// 0x1AEEE0, the episode select 0x15CF30, the shops 0x1DB870 / 0x1DAA90 / 0x1DCD30, the scripts' button wait
// 0x1E1560), and a slot is erased with Square; gameplay keeps Cross. The Korean build does the same. USA / Europe:
// Cross, Triangle, Circle.
uint32_t BtnMenuConfirm();
uint32_t BtnMenuBack();
uint32_t BtnMenuErase();
// the back button's glyph in the menus' own lines ("&2T&." / the Japanese and Korean builds' "&2X&.")
const char* SzMenuBackGlyph();
// the confirm button's glyph ("&2X&." / the Japanese and Korean builds' "&2O&.")
const char* SzMenuConfirmGlyph();
// Those builds: Circle confirms. The port's own screens (the players' and the hackers' select) go by it:
// StrConfirmGlyphs is a line of theirs, written for Cross confirming, with the two buttons' glyphs exchanged there.
bool FCircleConfirms();
std::string StrConfirmGlyphs(std::string str);

// The European build's title: the language menu needed (orig 0x1DDB68: two or more languages, none chosen yet this
// session, no game on the card to continue, the title's input not yet taken).
bool FTitleNeedsLanguage(bool fTitleInputTaken, bool fContinueSlot);
// The text shown is Korean: the Korean disc's own, or the language of the languages folder where a font has the jamo.
bool FKoreanTextShown();
// The European title's help line: the "Triangle: Language" label in each language, cycling (orig 0x1DE1F8's end,
// the table at 0x2CAA08); empty without one.
std::string StrLanguageHelpLabel(float tSinceShown);

// The text layout's line breaks (orig3 0x265000): a line that passes the box breaks after its last such character. White
// space and '-'; the European build's program also '/', ':' and U+2026.
bool FTextSpace(uint32_t ch);
bool FTextBreakAfter(uint32_t ch);
// a word wider than the box is broken (USA 0x2651F4); the European build's program leaves it whole
bool FTextBreakInWord();

// The Korean build's fonts have no Hangul syllables: they hold the conjoining jamo (U+1100..11C2), each drawn over a
// syllable's cell (KR 0x11BDF8 splits a syllable, 0x11BF40 / 0x11C058 lay it out, 0x2663B0 draws it, 0x266D18 measures
// it), as the Sly 2 one's. CHangulJamo: the jamo of a syllable (0: not one); FHangulHorizontalVowel: the vowel is drawn
// under the leading consonant (KR 0x11BE88: o, yo, u, yu, eu).
int CHangulJamo(uint32_t ch, uint32_t ajamo[3]);
bool FHangulHorizontalVowel(uint32_t vowel);
