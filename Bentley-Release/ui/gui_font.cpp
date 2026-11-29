// Fonts: FontPage (FUN_003a05cc, the glyph map parser C8e36d8::vf0c 0x3a0d18), Font (FUN_003a1780: pages with a
// scale and a tracking each), and the text strings' tokens. See gui_widget.h.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../ape/ape.h"
#include "../ape/apefs.h"
#include "../game/gui.h"
#include "gui_widget.h"

namespace gui {

namespace {
std::map<std::string, std::unique_ptr<FontPage>> g_pages;
std::map<std::string, std::unique_ptr<Font>> g_fonts;

std::string lower(std::string s) {
    for (char& c : s) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
}

// "က" / "A" / a Latin-1 byte
uint32_t parseChar(const char* s) {
    if (!s || !*s) return 0x20;
    if (s[0] == '\\' && (s[1] == 'u' || s[1] == 'U')) return uint32_t(std::strtoul(s + 2, nullptr, 16));
    return uint8_t(s[0]);
}

// the <map> text: "Ŵ, ŵ, ..." (commas / spaces / tabs between)
std::vector<uint32_t> parseMap(const char* s) {
    std::vector<uint32_t> out;
    while (s && *s) {
        if (*s == '\\' && (s[1] == 'u' || s[1] == 'U')) {
            char* end = nullptr;
            out.push_back(uint32_t(std::strtoul(s + 2, &end, 16)));
            s = end;
        } else if (*s == ',' || *s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') {
            ++s;
        } else {
            out.push_back(uint8_t(*s++));
        }
    }
    return out;
}

// the glyph map: an 8-bit BMP the size of the texture. Its palette marks the cells' outlines (green) and the
// baselines (blue, a full row). Cells are rectangles drawn as 1-pixel outlines; they are read in reading order (by
// baseline, then left to right), one per character from the page's first character (or its <map> list).
bool parseGlyphMap(const uint8_t* d, size_t n, FontPage& page) {
    if (n < 54 || d[0] != 'B' || d[1] != 'M') return false;
    auto le32 = [&](size_t o) { return uint32_t(d[o]) | uint32_t(d[o + 1]) << 8 | uint32_t(d[o + 2]) << 16 | uint32_t(d[o + 3]) << 24; };
    const uint32_t dataOff = le32(10), headerSize = le32(14);
    const int32_t w = int32_t(le32(18)), hRaw = int32_t(le32(22));
    const int bpp = d[28] | d[29] << 8;
    if ((bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) || w <= 0 || hRaw == 0) return false;
    const int h = hRaw < 0 ? -hRaw : hRaw;
    const size_t stride = ((size_t(w) * size_t(bpp) + 31) / 32) * 4;
    if (dataOff + stride * size_t(h) > n) return false;
    // each pixel's role: 1 a cell's outline (green), 2 a baseline (blue), 0 nothing; palettes (4 / 8 bit) or RGB
    // (3: red, an animated glyph's further frame: C8e36d8::vf0c counts the red cells right after a green one)
    auto role = [](uint8_t r, uint8_t g, uint8_t b) {
        return g >= 0xc0 && r < 0x80 && b < 0x80 ? 1 : b >= 0xc0 && r < 0x80 && g < 0x80 ? 2 : r >= 0xc0 && g < 0x80 && b < 0x80 ? 3 : 0;
    };
    uint8_t palRole[256] = {};
    if (bpp <= 8) {
        const size_t palOff = 14 + headerSize;
        uint32_t colours = le32(46);
        if (!colours) colours = 1u << bpp;
        for (uint32_t i = 0; i < colours && i < 256 && palOff + 4 * i + 3 < dataOff; ++i)
            palRole[i] = uint8_t(role(d[palOff + 4 * i + 2], d[palOff + 4 * i + 1], d[palOff + 4 * i]));
    }
    const int cellIndex = 1, baseIndex = 2;
    auto px = [&](int x, int y) -> int {
        if (x < 0 || y < 0 || x >= w || y >= h) return -1;
        const int row = hRaw > 0 ? h - 1 - y : y;
        const uint8_t* r = d + dataOff + stride * size_t(row);
        switch (bpp) {
        case 4: return palRole[(r[size_t(x) / 2] >> ((x & 1) ? 0 : 4)) & 15];
        case 8: return palRole[r[size_t(x)]];
        case 24: return role(r[size_t(x) * 3 + 2], r[size_t(x) * 3 + 1], r[size_t(x) * 3]);
        default: return role(r[size_t(x) * 4 + 2], r[size_t(x) * 4 + 1], r[size_t(x) * 4]);
        }
    };
    // baselines: rows that are mostly blue
    std::vector<int> baselines;
    if (baseIndex >= 0)
        for (int y = 0; y < h; ++y) {
            int count = 0;
            for (int x = 0; x < w; ++x) count += px(x, y) == baseIndex;
            if (count > w / 2) baselines.push_back(y);
        }
    // cells: top-left corners of green outlines
    struct Cell { int x, y, w, h, base; };
    std::vector<Cell> cells;
    std::vector<uint8_t> used(size_t(w) * size_t(h), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (px(x, y) != cellIndex || used[size_t(y) * size_t(w) + size_t(x)]) continue;
            if (px(x - 1, y) == cellIndex || px(x, y - 1) == cellIndex) continue;
            int cw = 1, ch = 1;
            while (px(x + cw, y) == cellIndex) ++cw;
            while (px(x, y + ch) == cellIndex) ++ch;
            for (int k = 0; k < cw; ++k) {
                used[size_t(y) * size_t(w) + size_t(x + k)] = 1;
                if (y + ch - 1 < h) used[size_t(y + ch - 1) * size_t(w) + size_t(x + k)] = 1;
            }
            for (int k = 0; k < ch; ++k) {
                used[size_t(y + k) * size_t(w) + size_t(x)] = 1;
                if (x + cw - 1 < w) used[size_t(y + k) * size_t(w) + size_t(x + cw - 1)] = 1;
            }
            int base = y + ch;
            for (int b : baselines)
                if (b >= y) { base = b; break; }
            cells.push_back({x, y, cw, ch, base});
        }
    std::stable_sort(cells.begin(), cells.end(), [](const Cell& a, const Cell& b) {
        return a.base != b.base ? a.base < b.base : a.x < b.x;
    });
    page.glyphs.clear();
    for (const Cell& c : cells) {
        if (page.glyphs.size() >= 256) break;
        Glyph g;
        g.x = uint16_t(c.x), g.y = uint16_t(c.y), g.w = uint8_t(std::min(c.w, 255)), g.h = uint8_t(std::min(c.h, 255));
        g.above = int16_t(c.base - c.y);
        // the frames: red cells of the same size side by side after it
        while (c.w > 2 && g.frames < 15 && px(c.x + c.w * g.frames, c.y) == 3 && px(c.x + c.w * g.frames + 1, c.y + 1) != 3) ++g.frames;
        page.glyphs.push_back(g);
    }
    page.lineHeight = h;
    for (size_t i = 1; i < baselines.size(); ++i)
        if (baselines[i] - baselines[i - 1] > 1) page.lineHeight = std::min(page.lineHeight, baselines[i] - baselines[i - 1]);
    if (baselines.size() < 2) page.lineHeight = cells.empty() ? 64 : cells[0].base + 8;
    return !page.glyphs.empty();
}

void appendUtf8(std::u32string& out, const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = uint8_t(s[i]);
        uint32_t cp = c;
        int extra = 0;
        if (c >= 0xF0) cp = c & 7, extra = 3;
        else if (c >= 0xE0) cp = c & 15, extra = 2;
        else if (c >= 0xC0) cp = c & 31, extra = 1;
        else if (c >= 0x80) extra = 0;   // a stray Latin-1 byte: as is
        if (i + size_t(extra) >= s.size() + (extra ? 0 : 1)) extra = 0;
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            if (i + size_t(k) >= s.size() || (uint8_t(s[i + size_t(k)]) & 0xC0) != 0x80) { ok = false; break; }
            cp = cp << 6 | (uint8_t(s[i + size_t(k)]) & 0x3F);
        }
        if (!ok) cp = c, extra = 0;
        out.push_back(cp);
        i += size_t(extra) + 1;
    }
}

void resolveInto(std::u32string& out, const std::string& text, int depth) {
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '$' && depth < 8) {
            size_t e = i + 1;
            while (e < text.size() && (std::isalnum(uint8_t(text[e])) || text[e] == '_')) ++e;
            if (e > i + 1) {
                const std::string key = text.substr(i + 1, e - i - 1);
                // "$h_XXXXXXXX": a string table key by its hash (keys whose names are not known)
                const uint32_t hash = key.size() == 10 && key[0] == 'h' && key[1] == '_'
                                          ? uint32_t(std::strtoul(key.c_str() + 2, nullptr, 16)) : ape::HashName(key);
                if (const char* s = Strings_Get(hash)) {
                    resolveInto(out, s, depth + 1);
                    i = e;
                    continue;
                }
            }
        }
        if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == 'n') {
            out.push_back('\n');
            i += 2;
            continue;
        }
        if (text[i] == '%' && i + 1 < text.size() && text[i + 1] == '%') {   // printf-escaped '%'
            out.push_back('%');
            i += 2;
            continue;
        }
        // one UTF-8 sequence
        size_t e = i + 1;
        while (e < text.size() && (uint8_t(text[e]) & 0xC0) == 0x80) ++e;
        appendUtf8(out, text.substr(i, e - i));
        i = e;
    }
}
} // namespace

const Glyph* FontPage::Find(uint32_t ch) const {
    if (!map.empty()) {
        for (size_t i = 0; i < map.size() && i < glyphs.size(); ++i)
            if (map[i] == ch) return &glyphs[i];
        return nullptr;
    }
    if (ch < firstChar || ch - firstChar >= glyphs.size()) return nullptr;
    const Glyph& g = glyphs[ch - firstChar];
    return g.w > 2 || g.h > 2 || ch == 0x20 ? &g : nullptr;   // (a 2x2 cell: no glyph)
}

const FontPageRef* Font::PageFor(uint32_t ch, const Glyph** glyph) const {
    for (const FontPageRef& r : pages)
        if (r.page)
            if (const Glyph* g = r.page->Find(ch)) {
                *glyph = g;
                return &r;
            }
    return nullptr;
}

FontPage* Font_LoadPage(const ape::XmbNode& node, std::map<std::string, GuiTexture*>& sceneTextures) {
    const char* name = node.GetString("Name");
    const char* tex = node.GetString("Texture");
    const char* mapFile = node.GetString("mapfilename");
    if (!name || !tex || !mapFile) return nullptr;
    if (FontPage* p = FontPage_Find(name)) return p;
    auto page = std::make_unique<FontPage>();
    page->name = name;
    page->firstChar = parseChar(node.GetString("firstchar"));
    bool noRgb = false;
    node.GetBool(ape::HashName("NoRGB"), &noRgb, false);
    page->noRgb = noRgb;
    if (const ape::XmbNode m = node.FirstChild("map")) page->map = parseMap(m.Text());
    const auto t = sceneTextures.find(lower(tex));
    page->texture = t != sceneTextures.end() ? t->second : nullptr;
    // the glyph map (read again here, untraced: the boot's trace has the original's one load, game/gui.cpp)
    if (auto f = ape::Fs().Open(mapFile, "rb")) {
        if (!parseGlyphMap(f->Data().data(), f->Size(), *page)) ape::Log("gui: glyph map %s not parsed", mapFile);
        // (debug: BENTLEY_FONT_DUMPDIR=DIR writes each page's glyph map BMP and its decoded texture (PAM) there)
        if (const char* dd = std::getenv("BENTLEY_FONT_DUMPDIR")) {
            std::FILE* o = std::fopen((std::string(dd) + "/" + name + ".bmp").c_str(), "wb");
            if (o) std::fwrite(f->Data().data(), 1, f->Size(), o), std::fclose(o);
            if (page->texture && !page->texture->rgba.empty()) {
                std::FILE* t = std::fopen((std::string(dd) + "/" + name + ".pam").c_str(), "wb");
                if (t) {
                    std::fprintf(t, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", page->texture->width, page->texture->height);
                    std::fwrite(page->texture->rgba.data(), 1, page->texture->rgba.size(), t), std::fclose(t);
                }
            }
        }
    }
    return FontPage_Add(std::move(page));
}

FontPage* FontPage_Find(const std::string& name) {
    const auto it = g_pages.find(lower(name));
    return it == g_pages.end() ? nullptr : it->second.get();
}
FontPage* FontPage_Add(std::unique_ptr<FontPage> p) {
    FontPage* r = p.get();
    g_pages[lower(p->name)] = std::move(p);
    return r;
}
Font* Font_Find(const std::string& name) {
    const auto it = g_fonts.find(lower(name));
    return it == g_fonts.end() ? nullptr : it->second.get();
}
Font* Font_Add(std::unique_ptr<Font> f) {
    Font* r = f.get();
    g_fonts[lower(f->name)] = std::move(f);
    return r;
}

bool detail_ParseGlyphMap(const uint8_t* d, size_t n, FontPage& page) { return parseGlyphMap(d, n, page); }
std::vector<uint32_t> detail_ParseMap(const char* s) { return parseMap(s); }

std::u32string ResolveText(const std::string& text) {
    std::u32string out;
    resolveInto(out, text, 0);
    return out;
}

} // namespace gui
