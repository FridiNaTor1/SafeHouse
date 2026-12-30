#pragma once
// Pictures made on the CPU for the trophies of Sly 1, 2 and 3 (between sly_trophies.cpp, the message, and sly_page.cpp,
// the Trophies page): boxes, text with the letters of assets/trophies/names-latin.ttf and names-cjk.otf, the sets' icons.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace cane::trophies::paint {

struct Picture {   // straight alpha, top row first
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};
struct Colour {
    float r, g, b, a;
};

// (pixels as floats, alpha multiplied in, until the picture is finished)
struct Canvas {
    int w, h;
    std::vector<float> p;
    Canvas(int width, int height) : w(width), h(height), p(size_t(width) * size_t(height) * 4, 0.f) {}
    void put(int x, int y, const Colour& c, float cover) {
        if (x < 0 || y < 0 || x >= w || y >= h || cover <= 0) return;
        float* d = &p[(size_t(y) * size_t(w) + size_t(x)) * 4];
        const float a = c.a * std::min(cover, 1.f), k = 1 - a;
        d[0] = c.r * a + d[0] * k, d[1] = c.g * a + d[1] * k, d[2] = c.b * a + d[2] * k, d[3] = a + d[3] * k;
    }
    void box(float x0, float y0, float x1, float y1, float radius, const Colour& c) {
        const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2 - radius, hy = (y1 - y0) / 2 - radius;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float qx = std::fabs(float(x) + 0.5f - cx) - hx, qy = std::fabs(float(y) + 0.5f - cy) - hy;
                const float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
                const float d = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - radius;
                put(x, y, c, 0.5f - d);
            }
    }
    Picture finish() const {
        Picture out{w, h, std::vector<uint8_t>(p.size())};
        for (size_t i = 0; i < p.size(); i += 4) {
            const float a = p[i + 3];
            for (int c = 0; c < 3; ++c) out.rgba[i + size_t(c)] = uint8_t(std::lround(std::clamp(a > 0 ? p[i + size_t(c)] / a : 0.f, 0.f, 1.f) * 255));
            out.rgba[i + 3] = uint8_t(std::lround(std::clamp(a, 0.f, 1.f) * 255));
        }
        return out;
    }
};

Picture decode(const uint8_t* png, size_t size);   // empty when it cannot be read
// the box (sx, sy, sw, sh) of a picture into the canvas at (x, y), w x h pixels (every pixel the mean of its samples)
void copy(Canvas& canvas, const Picture& from, int sx, int sy, int sw, int sh, float x, float y, float w, float h);
// the picture of trophy `id` out of the sheet, `size` pixels wide
void icon(Canvas& canvas, const Picture& sheet, int id, float x, float y, float size);

bool fontsReady();
std::vector<int> codepoints(const std::string& utf8);
bool haveLetter(int codepoint);
float widthOf(const std::vector<int>& text, float size);   // size: pixels an em
void draw(Canvas& canvas, const std::vector<int>& text, float x, float baseline, float size, const Colour& colour);

}  // namespace cane::trophies::paint
