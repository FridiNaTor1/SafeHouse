#pragma once

// A language's text fonts (langstore.h): a disc's fonts have the letters of that disc's languages only (the USA disc's
// neither "ä" nor "ø", the Korean disc's not every Latin letter, only the Korean one's the Hangul jamo). The import
// keeps the source disc's text fonts as the language's Font.bin; where the played disc's font lacks a character of the
// text, the glyph and its width come from there. The disc's own glyphs stay.
//
// Font.bin, little endian: "S3FONT1\0"; U32 fonts; each font: U32 its element (the text box's font number: 0 the
// text's, 2 the second one; 1 is the button icons', not kept), U32 glyphs, each by ascending character: U16 character
// (UTF-16), F32 advance width, U16 polygons, each: U8 primitive, U8 layer, U8 unused, U8 vertex flags, U32 colour
// (RGBA), U16 vertices, each S16 x, S16 y (12.4 fixed point), U8 vertex byte.

#include "screenobj.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

constexpr int IELEM_FONT_ICONS = 1;   // the button icons (screenrt.h PfontHudIcons)

// The fonts being collected from a disc's worlds: every text font's glyphs once.
struct FONTCAPTURE
{
    std::map<int, std::map<uint32_t, std::pair<float, SELEM>>> mpfont;
    void Add(const SELEM& set);   // a font as the world file has it (its element: set.idx)
};
std::vector<uint8_t> AbLanguageFont(const FONTCAPTURE& capture);   // Font.bin

struct LANGFONT
{
    std::map<int, SELEM> mpfont;   // element -> its glyphs
    bool FHas(uint32_t ch, int ielem = 0) const;
};
std::shared_ptr<const LANGFONT> PlangfontFromBytes(const std::vector<uint8_t>& ab);   // (nullptr: not a font file)

// The font with the language's glyphs for the characters it lacks (nullptr: it lacks none of them).
std::shared_ptr<const SELEM> PsetWithLanguageGlyphs(const SELEM& set, int ielem, const LANGFONT& font);
