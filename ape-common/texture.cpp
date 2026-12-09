#include "texture.h"

#include <cstring>

#include "bytes.h"

namespace hp {

std::optional<Gtf> Gtf::parse(const uint8_t* p, size_t n) {
    if (n < 12 || (be32(p) != 0x020101FF && be32(p) != 0x01040100)) return std::nullopt;  // two GTF versions, same layout
    Gtf g;
    const uint32_t count = be32(p + 8);
    if (count > 64 || 12 + uint64_t(count) * 36 > n) return std::nullopt;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* e = p + 12 + i * 36;
        GtfTexture t;
        t.dataOffset = be32(e + 4), t.dataSize = be32(e + 8);
        t.format = e[12], t.mipmaps = e[13], t.dimension = e[14], t.cubemap = e[15];
        t.remap = be32(e + 16), t.width = be16(e + 20), t.height = be16(e + 22), t.depth = be16(e + 24);
        t.pitch = be32(e + 28);
        if (uint64_t(t.dataOffset) + t.dataSize > n) return std::nullopt;
        g.textures.push_back(t);
    }
    return g;
}

void deswizzle(const uint8_t* in, uint8_t* out, uint32_t w, uint32_t h, int bpp) {
    uint32_t log2w = 0, log2h = 0;
    while ((1u << log2w) < w) ++log2w;
    while ((1u << log2h) < h) ++log2h;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            uint32_t idx = 0, bit = 0, xi = x, yi = y, lw = log2w, lh = log2h;
            while (lw || lh) {
                if (lw) idx |= (xi & 1) << bit++, xi >>= 1, --lw;
                if (lh) idx |= (yi & 1) << bit++, yi >>= 1, --lh;
            }
            std::memcpy(out + (size_t(y) * w + x) * bpp, in + size_t(idx) * bpp, size_t(bpp));
        }
}

std::span<const uint8_t> unwrapHtex(std::span<const uint8_t> htex) {
    if (htex.size() < HtexHeaderSize || std::memcmp(htex.data(), "HTEX", 4) != 0) return {};
    return htex.subspan(HtexHeaderSize);
}

bool htexConverted(const GtfTexture& t) {
    const bool pow2 = !(t.width & (t.width - 1)) && !(t.height & (t.height - 1));
    return !t.dxt() && t.bytesPerPixel() && t.dimension == 2 && (t.linear() || pow2);
}

namespace {

void dxtColorBlock(const uint8_t* b, uint8_t out[16][4], bool dxt1) {
    const uint16_t c0 = le16(b), c1 = le16(b + 2);
    uint8_t pal[4][4];
    auto expand = [](uint16_t c, uint8_t* o) {
        o[0] = uint8_t((c >> 11 & 31) * 255 / 31), o[1] = uint8_t((c >> 5 & 63) * 255 / 63), o[2] = uint8_t((c & 31) * 255 / 31), o[3] = 255;
    };
    expand(c0, pal[0]), expand(c1, pal[1]);
    for (int k = 0; k < 3; ++k) {
        if (!dxt1 || c0 > c1) pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k]) / 3), pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k]) / 3);
        else pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2), pal[3][k] = 0;
    }
    pal[2][3] = 255, pal[3][3] = (dxt1 && c0 <= c1) ? 0 : 255;
    const uint32_t bits = le32(b + 4);
    for (int i = 0; i < 16; ++i) std::memcpy(out[i], pal[bits >> (2 * i) & 3], 4);
}

}  // namespace

std::optional<Image> decodeTextureLevel(const uint8_t* src, size_t avail, const GtfTexture& t, uint32_t w, uint32_t h, bool installed) {
    Image im;
    im.w = w, im.h = h;
    if (!im.w || !im.h) return std::nullopt;
    im.rgba.assign(size_t(im.w) * im.h * 4, 255);
    if (t.dxt()) {
        const int bs = t.base() == 0x86 ? 8 : 16;
        const uint32_t bw = (im.w + 3) / 4, bh = (im.h + 3) / 4;
        if (size_t(bw) * bh * size_t(bs) > avail) return std::nullopt;
        for (uint32_t by = 0; by < bh; ++by)
            for (uint32_t bx = 0; bx < bw; ++bx) {
                const uint8_t* b = src + (size_t(by) * bw + bx) * size_t(bs);
                uint8_t px[16][4];
                dxtColorBlock(b + (bs == 16 ? 8 : 0), px, bs == 8);
                if (t.base() == 0x87)
                    for (int i = 0; i < 16; ++i) px[i][3] = uint8_t(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
                else if (t.base() == 0x88) {
                    uint8_t a[8] = {b[0], b[1]};
                    if (a[0] > a[1])
                        for (int k = 1; k < 7; ++k) a[k + 1] = uint8_t(((7 - k) * a[0] + k * a[1]) / 7);
                    else {
                        for (int k = 1; k < 5; ++k) a[k + 1] = uint8_t(((5 - k) * a[0] + k * a[1]) / 5);
                        a[6] = 0, a[7] = 255;
                    }
                    uint64_t bits = 0;
                    for (int k = 0; k < 6; ++k) bits |= uint64_t(b[2 + k]) << (8 * k);
                    for (int i = 0; i < 16; ++i) px[i][3] = a[bits >> (3 * i) & 7];
                }
                for (int i = 0; i < 16; ++i) {
                    const uint32_t x = bx * 4 + uint32_t(i & 3), y = by * 4 + uint32_t(i >> 2);
                    if (x < im.w && y < im.h) std::memcpy(&im.rgba[(size_t(y) * im.w + x) * 4], px[i], 4);
                }
            }
        return im;
    }
    const int bpp = t.bytesPerPixel();
    if (!bpp || size_t(im.w) * im.h * size_t(bpp) > avail) return std::nullopt;
    std::vector<uint8_t> lin(size_t(im.w) * im.h * size_t(bpp));
    const bool pow2 = !(im.w & (im.w - 1)) && !(im.h & (im.h - 1));
    const bool le = installed && htexConverted(t);   // (HTEX: linear rows already, pixels little-endian)
    if (t.linear() || !pow2 || le) {
        const size_t pitch = t.linear() && t.pitch ? t.pitch : size_t(im.w) * size_t(bpp);
        for (uint32_t y = 0; y < im.h; ++y)
            if (size_t(y) * pitch + size_t(im.w) * size_t(bpp) <= avail) std::memcpy(&lin[size_t(y) * im.w * size_t(bpp)], src + size_t(y) * pitch, size_t(im.w) * size_t(bpp));
    } else
        deswizzle(src, lin.data(), im.w, im.h, bpp);
    if (le)   // (back to the GTF's byte order: one pixel word reversed)
        for (size_t p = 0; p + size_t(bpp) <= lin.size(); p += size_t(bpp)) std::reverse(lin.data() + p, lin.data() + p + bpp);
    for (size_t i = 0; i < size_t(im.w) * im.h; ++i) {
        uint8_t* o = &im.rgba[i * 4];
        const uint8_t* p = &lin[i * size_t(bpp)];
        switch (t.base()) {
            case 0x81: o[0] = o[1] = o[2] = p[0]; break;
            case 0x85: o[0] = p[1], o[1] = p[2], o[2] = p[3], o[3] = p[0]; break;
            case 0x8B: o[0] = p[1], o[1] = p[0], o[2] = 0; break;
            default: {
                const uint16_t v = be16(p);
                if (t.base() == 0x84) o[0] = uint8_t((v >> 11 & 31) * 255 / 31), o[1] = uint8_t((v >> 5 & 63) * 255 / 63), o[2] = uint8_t((v & 31) * 255 / 31);
                else if (t.base() == 0x83) o[3] = uint8_t((v >> 12) * 17), o[0] = uint8_t((v >> 8 & 15) * 17), o[1] = uint8_t((v >> 4 & 15) * 17), o[2] = uint8_t((v & 15) * 17);
                else o[3] = (v & 0x8000) ? 255 : 0, o[0] = uint8_t((v >> 10 & 31) * 255 / 31), o[1] = uint8_t((v >> 5 & 31) * 255 / 31), o[2] = uint8_t((v & 31) * 255 / 31);
            }
        }
    }
    return im;
}

std::optional<Image> decodeGtfTexture(const uint8_t* g, size_t n, const GtfTexture& t) {
    if (t.dataOffset >= n) return std::nullopt;
    return decodeTextureLevel(g + t.dataOffset, n - t.dataOffset, t, t.width, t.height, false);
}

}  // namespace hp
