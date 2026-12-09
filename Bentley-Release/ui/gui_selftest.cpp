// The GUI system's parsers on synthetic data (part of --engine-selftest, ctest bentley-engine): a glyph map, a <map>
// list, align / anchor letters, the text escapes, a DXT1 GTF, the affine transforms.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ui/gui_widget.h"
#include "../../ape-common/gui/string_table.h"

namespace gui {

namespace {
int g_fail = 0;
void check(bool ok, const char* what) {
    if (!ok) std::fprintf(stderr, "gui selftest: %s\n", what), ++g_fail;
}

// an 8-bit BMP (bottom-up rows): palette 0 blue (baselines), 1 green (cells), 2 black
std::vector<uint8_t> glyphMap(int w, int h, const std::vector<std::vector<uint8_t>>& rowsTopDown) {
    std::vector<uint8_t> b(54 + 12, 0);
    auto put32 = [&](size_t o, uint32_t v) { for (int i = 0; i < 4; ++i) b[o + size_t(i)] = uint8_t(v >> (8 * i)); };
    b[0] = 'B', b[1] = 'M';
    put32(10, 66), put32(14, 40), put32(18, uint32_t(w)), put32(22, uint32_t(h));
    b[26] = 1, b[28] = 8, put32(46, 3);
    const uint8_t pal[12] = {255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0, 0};   // B, G, R, 0
    std::memcpy(&b[54], pal, 12);
    const size_t stride = (size_t(w) + 3) & ~size_t(3);
    for (int y = h - 1; y >= 0; --y) {
        std::vector<uint8_t> row(stride, 2);
        std::memcpy(row.data(), rowsTopDown[size_t(y)].data(), size_t(w));
        b.insert(b.end(), row.begin(), row.end());
    }
    return b;
}

void testStringTable() {
    std::vector<uint8_t> bytes(80, 0);
    std::memcpy(bytes.data(), "SSTRPS3 ", 8);
    const auto put32 = [&](size_t offset, uint32_t word) {
        for (int i = 0; i < 4; ++i) bytes[offset + i] = uint8_t(word >> (24 - 8 * i));
    };
    put32(0x14, 2);
    put32(0x18, 48);
    put32(0x1c, 64);
    put32(0x20, 72);
    put32(48, 10);
    put32(52, 1);
    put32(56, 20);
    put32(68, 4);
    std::memcpy(bytes.data() + 72, "One\0Two", 8);

    StringTable table;
    check(table.Load(bytes), "SSTR table parsed");
    check(table.Find(10) && std::strcmp(table.Find(10), "Two") == 0 &&
          table.Find(20) && std::strcmp(table.Find(20), "One") == 0, "SSTR indirection");
    bytes.pop_back();
    check(!table.Load(bytes) && table.Find(10), "SSTR rejects an unterminated string and retains the loaded table");
    bytes.push_back(0);
    put32(60, 0x40000000);
    check(!table.Load(bytes), "SSTR rejects an overflowing string index");
}
} // namespace

int GuiSelftest() {
    g_fail = 0;
    testStringTable();
    // a 12x8 map: two cells (3x3 at (1,1), 4x4 at (6,0)), the baseline on row 5
    std::vector<std::vector<uint8_t>> rows(8, std::vector<uint8_t>(12, 2));
    auto rect = [&](int x, int y, int w, int h) {
        for (int k = 0; k < w; ++k) rows[size_t(y)][size_t(x + k)] = 1, rows[size_t(y + h - 1)][size_t(x + k)] = 1;
        for (int k = 0; k < h; ++k) rows[size_t(y + k)][size_t(x)] = 1, rows[size_t(y + k)][size_t(x + w - 1)] = 1;
    };
    rect(1, 1, 3, 3), rect(6, 0, 4, 4);
    for (int x = 0; x < 12; ++x) rows[5][size_t(x)] = 0;
    const std::vector<uint8_t> bmp = glyphMap(12, 8, rows);
    FontPage page;
    page.firstChar = 'A';
    check(detail_ParseGlyphMap(bmp.data(), bmp.size(), page), "glyph map parsed");
    check(page.glyphs.size() == 2, "two cells");
    if (page.glyphs.size() == 2) {
        check(page.glyphs[0].x == 1 && page.glyphs[0].y == 1 && page.glyphs[0].w == 3 && page.glyphs[0].h == 3, "cell 1");
        check(page.glyphs[1].x == 6 && page.glyphs[1].y == 0 && page.glyphs[1].w == 4 && page.glyphs[0].above == 4, "cell 2 / baseline");
        check(page.Find('B') == &page.glyphs[1] && !page.Find('C'), "characters from firstchar");
    }
    const std::vector<uint32_t> m = detail_ParseMap("\\u0174, \\u0175,\\u201C,\t\\u00A0");
    check(m.size() == 4 && m[0] == 0x174 && m[2] == 0x201C && m[3] == 0xA0, "<map> list");
    check(detail_ParseAlign("MC") == 0x11 && detail_ParseAlign("TL") == 0 && detail_ParseAlign("BR") == 0x22 &&
              detail_ParseAlign("lm") == 0x10 && detail_ParseAlign("CM") == 0x11, "align letters");
    const std::u32string t = ResolveText("a\\nb %% \xC3\xA9\xE2\x84\xA2");
    check(t == std::u32string(U"a\nb % é™"), "text escapes / UTF-8");
    // a 4x4 DXT1 GTF: colour 0 red, colour 1 blue, all texels index 1
    std::vector<uint8_t> g(12 + 36, 0);
    g[11] = 1;                              // count
    g[12 + 7] = 48;                         // the data's offset
    g[12 + 12] = 0x86;                      // DXT1
    g[12 + 21] = 4, g[12 + 23] = 4;         // 4 x 4
    const uint8_t block[8] = {0x00, 0xF8, 0x1F, 0x00, 0x55, 0x55, 0x55, 0x55};
    g.insert(g.end(), block, block + 8);
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    check(DecodeGtf(g.data(), g.size(), &w, &h, rgba) && w == 4 && h == 4, "DXT1 GTF");
    check(rgba.size() == 64 && rgba[0] == 0 && rgba[2] == 255 && rgba[3] == 255, "DXT1 texel");
    const Affine a = Affine::Translate(10, 20) * Affine::Scale(2, 3);
    float x, y;
    a.Apply(1, 1, &x, &y);
    check(std::fabs(x - 12) < 1e-5f && std::fabs(y - 23) < 1e-5f, "affine");
    std::printf("gui selftest: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail;
}

} // namespace gui
