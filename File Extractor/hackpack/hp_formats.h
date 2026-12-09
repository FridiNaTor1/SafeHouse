#pragma once
// Bentley's Hackpack asset formats: GTF textures, SSTR string tables and XVAG stream headers. Layouts: Bentley-Release/notes/FORMATS.md.
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "../../ape-common/cooked.h"
#include "../../ape-common/string_table.h"
#include "../../ape-common/texture.h"
#include "../../platform/games.h"  // cane::Sha1
#include "hp_source.h"
#include "hp_xmb.h"
#include "hp_audio.h"

namespace hp {

inline std::string sha1(const Bytes& b) { return cane::sha1Hex(b.data(), b.size()); }

// an archive name as a safe relative path ('/' or '\\' separators, no '..')
inline fs::path safeRelative(std::string name) {
    for (auto& c : name)
        if (c == '\\') c = '/';
    fs::path out;
    size_t s = 0;
    while (s <= name.size()) {
        size_t e = name.find('/', s);
        if (e == std::string::npos) e = name.size();
        const std::string part = name.substr(s, e - s);
        if (part == "..") throw std::runtime_error("Unsafe path in the archive: " + name);
        if (!part.empty() && part != ".") out /= part;
        s = e + 1;
    }
    if (out.empty()) throw std::runtime_error("Empty path in the archive");
    return out;
}

// every printable run of the executable (and its parts split at '.', ':' and non-identifier characters) as XMB names
inline void addElfStrings(XmbNames& names, const Bytes& elf) {
    std::string cur;
    auto flush = [&] {
        if (cur.size() >= 2) {
            names.add(cur);
            std::string part;
            for (char c : cur + "\x01") {
                if (std::isalnum((unsigned char)c) || c == '_') part += c;
                else {
                    if (part.size() >= 2) names.add(part);
                    part.clear();
                }
            }
            size_t s = 0;
            while (true) {
                const size_t d = cur.find('.', s);
                if (d == std::string::npos) break;
                names.add(cur.substr(d + 1));
                s = d + 1;
            }
        }
        cur.clear();
    };
    for (uint8_t c : elf) {
        if (c >= 0x20 && c < 0x7F) cur += char(c);
        else flush();
    }
    flush();
}

// ---------------------------------------------------------------- HTEX (install codec 2)
// GTF -> HTEX: a 16-byte little-endian header ('HTEX', version, texture count, GTF size) + the GTF bytes with each
// texture's pixels converted in place: swizzled uncompressed levels are linearised and every pixel word becomes
// little-endian (A8R8G8B8 -> bytes B,G,R,A). DXT blocks stay as they are (the RSX stores them like a PC GPU). The
// GTF header (big-endian) stays: the runtime reads it at HTEX + 16 (htexConverted: which levels were converted).
inline bool gtfLevelRanges(const Bytes& g, std::vector<std::tuple<size_t, size_t, GtfTexture, int>>& ranges) {
    const auto gtf = Gtf::parse(g.data(), g.size());
    if (!gtf) return false;
    for (const auto& t : gtf->textures) {
        if (!htexConverted(t)) continue;
        size_t o = t.dataOffset;
        for (int f = 0; f < (t.cubemap ? 6 : 1); ++f) {
            for (int l = 0; l < t.mipmaps; ++l) {
                const size_t sz = t.levelSize(l);
                if (o + sz > g.size()) return false;
                ranges.emplace_back(o, sz, t, l);
                o += sz;
            }
            if (t.cubemap && o % 128) o += 128 - o % 128;
        }
    }
    return true;
}
inline void swizzle(const uint8_t* in, uint8_t* out, uint32_t w, uint32_t h, int bpp) {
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
            std::memcpy(out + size_t(idx) * bpp, in + (size_t(y) * w + x) * bpp, size_t(bpp));
        }
}
inline Bytes gtfToHtex(const Bytes& g) {
    std::vector<std::tuple<size_t, size_t, GtfTexture, int>> ranges;
    if (!gtfLevelRanges(g, ranges)) throw std::runtime_error("damaged GTF");
    Bytes out(HtexHeaderSize + g.size());
    std::memcpy(out.data(), "HTEX", 4);
    const auto gtf = Gtf::parse(g.data(), g.size());
    const uint32_t hdr[3] = {1, uint32_t(gtf->textures.size()), uint32_t(g.size())};
    for (int i = 0; i < 3; ++i)
        for (int b = 0; b < 4; ++b) out[4 + 4 * i + b] = uint8_t(hdr[i] >> (8 * b));
    std::memcpy(out.data() + HtexHeaderSize, g.data(), g.size());
    for (const auto& [o, sz, t, l] : ranges) {
        const uint32_t w = std::max(1, t.width >> l), h = std::max(1, t.height >> l);
        const int bpp = t.bytesPerPixel();
        uint8_t* dst = out.data() + HtexHeaderSize + o;
        if (!t.linear()) deswizzle(g.data() + o, dst, w, h, bpp);
        for (size_t p = 0; p + bpp <= sz; p += size_t(bpp)) std::reverse(dst + p, dst + p + bpp);
    }
    return out;
}
inline Bytes htexToGtf(const Bytes& h) {
    const auto payload = unwrapHtex(h);
    if (payload.empty()) throw std::runtime_error("not an HTEX blob");
    Bytes g(payload.begin(), payload.end());
    std::vector<std::tuple<size_t, size_t, GtfTexture, int>> ranges;
    if (!gtfLevelRanges(g, ranges)) throw std::runtime_error("damaged HTEX");
    Bytes conv = g;
    for (const auto& [o, sz, t, l] : ranges) {
        const uint32_t w = std::max(1, t.width >> l), hh = std::max(1, t.height >> l);
        const int bpp = t.bytesPerPixel();
        Bytes lin(conv.begin() + o, conv.begin() + o + sz);
        for (size_t p = 0; p + bpp <= sz; p += size_t(bpp)) std::reverse(lin.data() + p, lin.data() + p + bpp);
        if (!t.linear()) swizzle(lin.data(), g.data() + o, w, hh, bpp);
        else std::memcpy(g.data() + o, lin.data(), sz);
    }
    return g;
}

// one GTF texture as a .dds (DXT as it is; A8R8G8B8 linearised, as BGRA8; other formats: nullopt)
inline std::optional<Bytes> gtfToDds(const uint8_t* gtf, size_t n, const GtfTexture& t) {
    if (!(t.dxt() || t.base() == 0x85) || t.dimension != 2) return std::nullopt;
    const int faces = t.cubemap ? 6 : 1;
    Bytes out(128, 0);
    auto put = [&](size_t o, uint32_t v) { out[o] = uint8_t(v), out[o + 1] = uint8_t(v >> 8), out[o + 2] = uint8_t(v >> 16), out[o + 3] = uint8_t(v >> 24); };
    std::memcpy(out.data(), "DDS ", 4);
    put(4, 124), put(8, 0x1007 | 0x20000 | (t.dxt() ? 0x80000 : 0x8)), put(12, t.height), put(16, t.width);
    put(20, t.dxt() ? uint32_t(t.levelSize(0)) : uint32_t(t.width) * 4), put(28, t.mipmaps);
    put(76, 32);
    if (t.dxt()) put(80, 4), std::memcpy(&out[84], t.base() == 0x86 ? "DXT1" : t.base() == 0x87 ? "DXT3" : "DXT5", 4);
    else put(80, 0x41), put(88, 32), put(92, 0x00FF0000), put(96, 0x0000FF00), put(100, 0x000000FF), put(104, 0xFF000000);
    put(108, 0x1000 | (t.mipmaps > 1 ? 0x400008 : 0) | (t.cubemap ? 8 : 0));
    if (t.cubemap) put(112, 0xFE00);
    size_t o = t.dataOffset;
    for (int f = 0; f < faces; ++f)
        for (int l = 0; l < t.mipmaps; ++l) {
            const size_t sz = t.levelSize(l);
            if (o + sz > n) return std::nullopt;
            const size_t at = out.size();
            out.resize(at + sz);
            if (t.dxt()) {
                std::memcpy(&out[at], gtf + o, sz);
            } else {
                const uint32_t w = std::max(1, t.width >> l), h = std::max(1, t.height >> l);
                Bytes lin(sz);
                if (t.linear()) std::memcpy(lin.data(), gtf + o, sz);
                else deswizzle(gtf + o, lin.data(), w, h, 4);
                for (size_t p = 0; p < sz; p += 4)  // ARGB (big-endian words) -> BGRA bytes
                    out[at + p] = lin[p + 3], out[at + p + 1] = lin[p + 2], out[at + p + 2] = lin[p + 1], out[at + p + 3] = lin[p];
            }
            o += sz;
            if (t.cubemap && o % 128) o += 128 - o % 128;  // faces start 128-aligned
        }
    return out;
}

// ---------------------------------------------------------------- XVAG streams
// "XVAG" + u32 header size (big-endian), then chunks "fmat" (channels, codec: 6 HEVAG, 8 MPEG layer III, 9 ATRAC9,
// sample count, interleave, sample rate, layers), "cpan", "cues", "0000"... The data follows the header.
struct XvagInfo {
    uint32_t headerSize = 0, codec = 0, channels = 0, rate = 0, samples = 0, layers = 1;
    static std::optional<XvagInfo> parse(const Bytes& b) {
        if (b.size() < 0x20 || std::memcmp(b.data(), "XVAG", 4) != 0) return std::nullopt;
        XvagInfo x;
        x.headerSize = be32(&b[4]);
        for (size_t o = 0x20; o + 0x30 <= std::min<size_t>(b.size(), x.headerSize); ++o)
            if (std::memcmp(&b[o], "fmat", 4) == 0) {
                x.channels = be32(&b[o + 8]), x.codec = be32(&b[o + 12]), x.samples = be32(&b[o + 24]);
                x.rate = be32(&b[o + 0x28]);
                x.layers = std::max<uint32_t>(1, be32(&b[o + 0x2C]));
                break;
            }
        return x;
    }
};

inline std::string extOf(const std::string& name) {
    std::string l = lower(name);
    if (l.find(".san.cooked") != std::string::npos) return "san.cooked";
    const auto s = l.find_last_of("/\\"), d = l.find_last_of('.');
    if (d == std::string::npos || (s != std::string::npos && d < s)) return "";
    return l.substr(d + 1);
}
// textures (.dds) and resources (as they are) of one cooked level, for checking (meshes: the glTF export, hp_gltf.h)
inline size_t exportCooked(const Cooked& c, const fs::path& out) {
    size_t n = 0;
    fs::create_directories(out);
    std::map<std::string, int> used;
    for (const auto& [prof, it] : c.items()) {
        if (it->name() != "TEXR") continue;
        std::string name;
        for (const auto& k : it->children)
            if (k.name() == "TXRH") name = Cooked::headerPath(c.raw, k);
        for (const auto& k : it->children) {
            if (k.name() != "TGTF") continue;
            const uint8_t* g = &c.raw[k.payloadOffset()];
            const auto gtf = Gtf::parse(g, k.payloadSize());
            if (!gtf) continue;
            for (const auto& t : gtf->textures)
                if (auto dds = gtfToDds(g, k.payloadSize(), t)) {
                    std::string base = name.empty() ? "texture" : fs::path(name).stem().string();
                    if (used[base]++) base += "_" + std::to_string(used[base]);
                    std::ofstream(out / (base + ".dds"), std::ios::binary).write(reinterpret_cast<const char*>(dds->data()), std::streamsize(dds->size()));
                    ++n;
                }
        }
    }
    for (const auto& r : c.resources) {
        const fs::path dst = out / "resources" / safeRelative(r.path.empty() ? r.group : r.path);
        fs::create_directories(dst.parent_path());
        std::ofstream(dst, std::ios::binary).write(reinterpret_cast<const char*>(r.data.data()), std::streamsize(r.data.size()));
        ++n;
    }
    return n;
}

}  // namespace hp
