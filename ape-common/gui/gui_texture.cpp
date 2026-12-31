// GUI textures: the .san packs' GTF textures (TEXR: TXRH name + TGTF) and loose TGAs, decoded to RGBA and uploaded
// through the GUI renderer on first use. See gui_widget.h (Texture_*).
#include <cstring>
#include <map>

#include "../diagnostics.h"
#include "gui_host.h"
#include "gui_render.h"
#include "gui_widget.h"

namespace gui {

namespace {
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }

struct PackTex {
    std::shared_ptr<const std::vector<uint8_t>> pack;
    size_t offset = 0, size = 0;   // the TGTF payload
};
std::map<std::string, PackTex> g_packTex;                    // lower-case file name (31 characters at most) -> GTF
std::map<std::string, std::unique_ptr<GuiTexture>> g_tex;    // lower-case path -> decoded texture

std::string lower(std::string s) {
    for (char& c : s) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
}
std::string fileName(const std::string& path) {
    const size_t s = path.find_last_of("/\\");
    return s == std::string::npos ? path : path.substr(s + 1);
}

void scan(const std::shared_ptr<const std::vector<uint8_t>>& pack, size_t base, size_t n, std::string& lastName, int depth) {
    const uint8_t* p = pack->data() + base;
    size_t o = 0;
    while (o + 8 <= n) {
        const uint32_t size = uint32_t(p[o + 4]) | uint32_t(p[o + 5]) << 8 | uint32_t(p[o + 6]) << 16 | uint32_t(p[o + 7]) << 24;
        if (size < 4 || o + 4 + size > n) return;
        const size_t payload = base + o + 8, len = size - 4;
        if (!std::memcmp(p + o, "TXRH", 4) && len > 12) {
            size_t k = 12;
            const uint8_t* d = pack->data() + payload;
            while (k < len && k < 44 && d[k] >= 0x20) ++k;
            lastName = lower(std::string(reinterpret_cast<const char*>(d + 12), k - 12));
        } else if (!std::memcmp(p + o, "TGTF", 4)) {
            if (!lastName.empty()) g_packTex[lastName] = PackTex{pack, payload, len};
        } else if (depth < 8 && (!std::memcmp(p + o, "FORM", 4) || !std::memcmp(p + o, "PROF", 4) || !std::memcmp(p + o, "TEXR", 4))) {
            scan(pack, payload, len, lastName, depth + 1);
        }
        o += 4 + size;
    }
}

// DXT colour block -> 16 RGBA pixels
void dxtColour(const uint8_t* b, uint8_t out[16][4], bool dxt1) {
    const uint16_t c0 = uint16_t(b[0] | b[1] << 8), c1 = uint16_t(b[2] | b[3] << 8);
    uint8_t pal[4][4];
    auto expand = [](uint16_t c, uint8_t* o) {
        o[0] = uint8_t((c >> 11 & 31) * 255 / 31), o[1] = uint8_t((c >> 5 & 63) * 255 / 63), o[2] = uint8_t((c & 31) * 255 / 31), o[3] = 255;
    };
    expand(c0, pal[0]), expand(c1, pal[1]);
    if (c0 > c1 || !dxt1) {
        for (int k = 0; k < 3; ++k) pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k]) / 3), pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k]) / 3);
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; ++k) pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2), pal[3][k] = 0;
        pal[2][3] = 255, pal[3][3] = 0;
    }
    const uint32_t idx = uint32_t(b[4]) | uint32_t(b[5]) << 8 | uint32_t(b[6]) << 16 | uint32_t(b[7]) << 24;
    for (int i = 0; i < 16; ++i) std::memcpy(out[i], pal[idx >> (2 * i) & 3], 4);
}

// the swizzled (Morton) offset of (x, y) in a power-of-two w x h level
size_t morton(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    size_t off = 0;
    int bit = 0;
    for (uint32_t m = 1; m < w || m < h; m <<= 1) {
        if (m < w) off |= size_t((x & m) ? 1 : 0) << bit++;
        if (m < h) off |= size_t((y & m) ? 1 : 0) << bit++;
    }
    return off;
}
} // namespace

bool DecodeGtf(const uint8_t* g, size_t n, int* width, int* height, std::vector<uint8_t>& rgba) {
    if (n < 12 + 36) return false;
    const uint32_t count = be32(g + 8);
    if (!count) return false;
    const uint8_t* t = g + 12;
    const uint32_t off = be32(t + 4);
    const uint8_t format = t[12];
    const uint32_t w = be16(t + 20), h = be16(t + 22), pitch = be32(t + 28);
    if (!w || !h || off >= n) return false;
    const uint8_t* d = g + off;
    const size_t avail = n - off;
    *width = int(w), *height = int(h);
    rgba.assign(size_t(w) * h * 4, 0);
    const uint8_t base = format & 0x9F;
    if (base == 0x86 || base == 0x87 || base == 0x88) {
        const bool dxt1 = base == 0x86;
        const size_t blockBytes = dxt1 ? 8 : 16, bw = (w + 3) / 4, bh = (h + 3) / 4;
        if (bw * bh * blockBytes > avail) return false;
        for (size_t by = 0; by < bh; ++by)
            for (size_t bx = 0; bx < bw; ++bx) {
                const uint8_t* b = d + (by * bw + bx) * blockBytes;
                uint8_t px[16][4];
                dxtColour(dxt1 ? b : b + 8, px, dxt1);
                if (base == 0x87) {
                    for (int i = 0; i < 16; ++i) px[i][3] = uint8_t(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
                } else if (base == 0x88) {
                    uint8_t a[8] = {b[0], b[1]};
                    if (a[0] > a[1]) for (int k = 1; k < 7; ++k) a[k + 1] = uint8_t(((7 - k) * a[0] + k * a[1]) / 7);
                    else {
                        for (int k = 1; k < 5; ++k) a[k + 1] = uint8_t(((5 - k) * a[0] + k * a[1]) / 5);
                        a[6] = 0, a[7] = 255;
                    }
                    uint64_t bits = 0;
                    for (int k = 0; k < 6; ++k) bits |= uint64_t(b[2 + k]) << (8 * k);
                    for (int i = 0; i < 16; ++i) px[i][3] = a[bits >> (3 * i) & 7];
                }
                for (int i = 0; i < 16; ++i) {
                    const size_t x = bx * 4 + size_t(i & 3), y = by * 4 + size_t(i >> 2);
                    if (x < w && y < h) std::memcpy(&rgba[(y * w + x) * 4], px[i], 4);
                }
            }
        return true;
    }
    if (base == 0x85 || base == 0x81) {   // A8R8G8B8 (big-endian words) / B8
        const size_t bpp = base == 0x85 ? 4 : 1;
        const bool linear = (format & 0x20) != 0;
        const size_t row = linear && pitch ? pitch : w * bpp;
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x) {
                const size_t o = linear ? y * row + x * bpp : morton(x, y, w, h) * bpp;
                if (o + bpp > avail) return false;
                uint8_t* p = &rgba[(size_t(y) * w + x) * 4];
                if (bpp == 4) p[0] = d[o + 1], p[1] = d[o + 2], p[2] = d[o + 3], p[3] = d[o];
                else p[0] = p[1] = p[2] = p[3] = d[o];
            }
        return true;
    }
    return false;
}

bool DecodeTga(const uint8_t* d, size_t n, int* w, int* h, std::vector<uint8_t>& rgba) {
    if (n < 18) return false;
    const int idLen = d[0], type = d[2], bpp = d[16], desc = d[17];
    *w = d[12] | d[13] << 8, *h = d[14] | d[15] << 8;
    if ((type != 2 && type != 10) || (bpp != 24 && bpp != 32) || d[1] != 0) return false;
    const size_t px = size_t(*w) * size_t(*h), bytes = size_t(bpp / 8);
    rgba.assign(px * 4, 255);
    size_t o = 18 + size_t(idLen), i = 0;
    auto put = [&](const uint8_t* s) {
        rgba[4 * i + 0] = s[2], rgba[4 * i + 1] = s[1], rgba[4 * i + 2] = s[0];
        if (bytes == 4) rgba[4 * i + 3] = s[3];
        ++i;
    };
    while (i < px) {
        if (type == 2) {
            if (o + bytes > n) return false;
            put(d + o), o += bytes;
        } else {
            if (o >= n) return false;
            const int c = d[o++];
            const int run = (c & 0x7f) + 1;
            if (c & 0x80) {
                if (o + bytes > n) return false;
                for (int k = 0; k < run && i < px; ++k) put(d + o);
                o += bytes;
            } else {
                for (int k = 0; k < run && i < px; ++k) {
                    if (o + bytes > n) return false;
                    put(d + o), o += bytes;
                }
            }
        }
    }
    if (!(desc & 0x20)) {   // bottom-up rows: flip
        const size_t row = size_t(*w) * 4;
        std::vector<uint8_t> tmp(row);
        for (int y = 0; y < *h / 2; ++y) {
            uint8_t* a = rgba.data() + row * size_t(y);
            uint8_t* b = rgba.data() + row * size_t(*h - 1 - y);
            std::memcpy(tmp.data(), a, row), std::memcpy(a, b, row), std::memcpy(b, tmp.data(), row);
        }
    }
    return true;
}

void Texture_AddPack(std::shared_ptr<const std::vector<uint8_t>> pack) {
    if (!pack) return;
    std::string last;
    scan(pack, 0, pack->size(), last, 0);
}

bool Texture_InPack(const std::string& path) { return g_packTex.count(lower(fileName(path)).substr(0, 31)) != 0; }

GuiTexture* Texture_Get(const std::string& path) {
    const std::string key = lower(path);
    if (auto it = g_tex.find(key); it != g_tex.end()) return it->second.get();
    auto t = std::make_unique<GuiTexture>();
    t->file = path;
    const auto pt = g_packTex.find(lower(fileName(path)).substr(0, 31));
    bool ok = false;
    if (pt != g_packTex.end()) {
        ok = DecodeGtf(pt->second.pack->data() + pt->second.offset, pt->second.size, &t->width, &t->height, t->rgba);
    } else if (const auto bytes = ReadResource(path); !bytes.empty()) {
        // (a texture outside the packs: a loose TGA, read without tracing: the original's whole-file loads of these
        // happen at the scene's load, ui/gui.cpp)
        ok = DecodeTga(bytes.data(), bytes.size(), &t->width, &t->height, t->rgba);
    }
    if (!ok) {
        ape::Log("gui: texture %s not decoded", path.c_str());
        t->width = t->height = 0;
    }
    GuiTexture* p = t.get();
    g_tex[key] = std::move(t);
    return p;
}

TexHandle Texture_Handle(GuiTexture* t) {
    if (!t || !t->width) return 0;
    if (!t->id) t->id = Renderer().CreateTexture(t->width, t->height, t->rgba.data());
    return t->id;
}

size_t Texture_Count(size_t* uploaded) {
    if (uploaded) {
        *uploaded = 0;
        for (const auto& [k, t] : g_tex)
            if (t->id) ++*uploaded;
    }
    return g_tex.size();
}
void Texture_ReleaseAll() {
    for (auto& [k, t] : g_tex)
        if (t->id) Renderer().DestroyTexture(t->id), t->id = 0;
}

} // namespace gui
