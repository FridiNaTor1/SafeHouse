#include "sly_paint.h"

#include "sly_trophies.h"
#include "trophy_fonts.h"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
// (private copies: the games have their own stb_image and stb_truetype, which these must not clash with)
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace cane::trophies::paint {
namespace {
struct Fonts {
    stbtt_fontinfo latin{}, cjk{};
    bool ok = false;
    Fonts() {
        ok = stbtt_InitFont(&latin, cane_trophies_names_latin, 0) && stbtt_InitFont(&cjk, cane_trophies_names_cjk, 0);
    }
    const stbtt_fontinfo* of(int cp, int* glyph) const {
        for (const stbtt_fontinfo* f : {&latin, &cjk})
            if ((*glyph = stbtt_FindGlyphIndex(f, cp)) != 0) return f;
        return nullptr;
    }
};
const Fonts& fonts() {
    static const Fonts f;
    return f;
}
}  // namespace

bool fontsReady() { return fonts().ok; }
bool haveLetter(int cp) {
    int g = 0;
    return fonts().of(cp, &g) != nullptr;
}
std::vector<int> codepoints(const std::string& s) {
    std::vector<int> out;
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = uint8_t(s[i]);
        const int n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        int cp = n == 1 ? c : c & (0xFF >> (n + 1));
        for (int k = 1; k < n && i + size_t(k) < s.size(); ++k) cp = (cp << 6) | (uint8_t(s[i + size_t(k)]) & 0x3F);
        out.push_back(cp);
        i += size_t(n);
    }
    return out;
}
float widthOf(const std::vector<int>& text, float size) {
    float w = 0;
    for (int cp : text) {
        int g = 0, advance = 0, left = 0;
        const stbtt_fontinfo* f = fonts().of(cp, &g);
        if (!f) continue;
        stbtt_GetGlyphHMetrics(f, g, &advance, &left);
        w += float(advance) * stbtt_ScaleForMappingEmToPixels(f, size);
    }
    return w;
}
void draw(Canvas& canvas, const std::vector<int>& text, float x, float baseline, float size, const Colour& colour) {
    for (int cp : text) {
        int g = 0, advance = 0, left = 0;
        const stbtt_fontinfo* f = fonts().of(cp, &g);
        if (!f) continue;
        const float scale = stbtt_ScaleForMappingEmToPixels(f, size), x0 = std::floor(x);
        int w = 0, h = 0, ox = 0, oy = 0;
        if (uint8_t* bits = stbtt_GetGlyphBitmapSubpixel(f, scale, scale, x - x0, 0, g, &w, &h, &ox, &oy)) {
            for (int j = 0; j < h; ++j)
                for (int i = 0; i < w; ++i) canvas.put(int(x0) + ox + i, int(std::lround(baseline)) + oy + j, colour, bits[j * w + i] / 255.f);
            stbtt_FreeBitmap(bits, nullptr);
        }
        stbtt_GetGlyphHMetrics(f, g, &advance, &left);
        x += float(advance) * scale;
    }
}

Picture decode(const uint8_t* png, size_t size) {
    int w = 0, h = 0, n = 0;
    stbi_uc* px = png ? stbi_load_from_memory(png, int(size), &w, &h, &n, 4) : nullptr;
    if (!px) return {};
    Picture out{w, h, std::vector<uint8_t>(px, px + size_t(w) * size_t(h) * 4)};
    stbi_image_free(px);
    return out;
}
void copy(Canvas& canvas, const Picture& from, int sx, int sy, int sw, int sh, float x, float y, float w, float h) {
    if (sx < 0 || sy < 0 || sw <= 0 || sh <= 0 || sx + sw > from.w || sy + sh > from.h) return;
    constexpr int kSub = 4;   // (samples a side in a pixel)
    const float stepX = float(sw) / w, stepY = float(sh) / h;
    for (int j = 0; j < int(std::ceil(h)); ++j)
        for (int i = 0; i < int(std::ceil(w)); ++i) {
            float sum[4] = {};
            for (int k = 0; k < kSub * kSub; ++k) {
                const int px = std::min(int((float(i) + (float(k % kSub) + 0.5f) / kSub) * stepX), sw - 1);
                const int py = std::min(int((float(j) + (float(k / kSub) + 0.5f) / kSub) * stepY), sh - 1);
                const uint8_t* s = &from.rgba[(size_t(sy + py) * size_t(from.w) + size_t(sx + px)) * 4];
                const float a = s[3] / 255.f;
                for (int c = 0; c < 3; ++c) sum[c] += s[c] / 255.f * a;
                sum[3] += a;
            }
            if (sum[3] <= 0) continue;
            canvas.put(int(x) + i, int(y) + j, {sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3], sum[3] / (kSub * kSub)}, 1);
        }
}
void icon(Canvas& canvas, const Picture& sheet, int id, float x, float y, float size) {
    if (id >= 0) copy(canvas, sheet, id % kSheetRow * kSheetCell, id / kSheetRow * kSheetCell, kSheetCell, kSheetCell, x, y, size, size);
}

}  // namespace cane::trophies::paint
