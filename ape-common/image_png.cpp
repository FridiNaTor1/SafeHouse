#include "image_png.h"

#include <algorithm>
#include <array>

namespace hp {

// ---------------------------------------------------------------- PNG (stored deflate: no compressor needed)
namespace {

uint32_t crc32(const uint8_t* p, size_t n, uint32_t c = 0) {
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int k = 0; k < 8; ++k) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
        return t;
    }();
    c = ~c;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}
}  // namespace

Bytes encodePng(const Image& im) {
    Bytes raw;
    raw.reserve(size_t(im.h) * (size_t(im.w) * 4 + 1));
    for (uint32_t y = 0; y < im.h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), im.rgba.begin() + long(size_t(y) * im.w * 4), im.rgba.begin() + long(size_t(y + 1) * im.w * 4));
    }
    Bytes z{0x78, 0x01};
    for (size_t o = 0; o < raw.size() || o == 0;) {
        const size_t k = std::min<size_t>(65535, raw.size() - o);
        z.push_back(o + k == raw.size() ? 1 : 0), z.push_back(uint8_t(k)), z.push_back(uint8_t(k >> 8)), z.push_back(uint8_t(~k)), z.push_back(uint8_t(~k >> 8));
        z.insert(z.end(), raw.begin() + long(o), raw.begin() + long(o + k));
        o += k;
        if (!k) break;
    }
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) a = (a + c) % 65521, b = (b + a) % 65521;
    for (int i = 3; i >= 0; --i) z.push_back(uint8_t((b << 16 | a) >> (8 * i)));
    Bytes png{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto chunk = [&](const char* tag, const Bytes& data) {
        for (int i = 3; i >= 0; --i) png.push_back(uint8_t(data.size() >> (8 * i)));
        const size_t at = png.size();
        png.insert(png.end(), tag, tag + 4);
        png.insert(png.end(), data.begin(), data.end());
        const uint32_t c = crc32(&png[at], png.size() - at);
        for (int i = 3; i >= 0; --i) png.push_back(uint8_t(c >> (8 * i)));
    };
    Bytes ihdr;
    for (uint32_t v : {im.w, im.h})
        for (int i = 3; i >= 0; --i) ihdr.push_back(uint8_t(v >> (8 * i)));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk("IHDR", ihdr), chunk("IDAT", z), chunk("IEND", {});
    return png;
}

}  // namespace hp
