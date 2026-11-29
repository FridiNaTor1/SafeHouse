#pragma once
// Bentley's Hackpack asset formats: the cooked level container (.san.cooked chunk tree), GTF textures, SSTR string
// tables, XVAG stream headers. Layouts: Bentley-Release/notes/FORMATS.md.
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "../../platform/games.h"  // cane::Sha1
#include "hp_source.h"
#include "hp_xmb.h"
#include "hp_audio.h"
#include "hp_havok.h"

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

// ---------------------------------------------------------------- the cooked level container
// "FORM" chunk tree: tag[4] + u32 LITTLE-endian size counting the size field and the payload (a chunk is 4 + size
// bytes). FORM holds PLAT and PROF profiles (PRFN name, items, PRFE end). Items: TEXR (TXRH + TGTF), MATL (MTLH +
// MTLC), MESH (MSHH + SMSH (MHDR + MVTX/MIDX or MEDG) + OUTL), GEOB, LITB, EMIT, ..., and the resource groups
// XXXF = XXXH (header: the asset path) + XXXD (data: XMB, HKX, SBNK...). Payloads are big-endian.
struct CookedChunk {
    char tag[5]{};
    uint32_t offset = 0;  // of the tag in the file
    uint32_t size = 0;    // the size field (payload = size - 4)
    bool container = false;
    // (a level read from the install, Bentley-Release agl/ape_level.cpp) the leaf's install codec (hp_install.h Codec:
    // the payload is in that stored form), its node in the install's tree, and external: the payload is not in raw
    // (textures, mesh buffers: Cooked::fetch reads it when it is uploaded)
    uint16_t codec = 0;
    bool external = false;
    uint32_t node = 0xFFFFFFFF;
    std::vector<CookedChunk> children;
    uint32_t payloadOffset() const { return offset + 8; }
    uint32_t payloadSize() const { return size - 4; }
    uint32_t end() const { return offset + 4 + size; }
    std::string_view name() const { return std::string_view(tag, 4); }
};
struct CookedResource {
    std::string profile;  // PRFN
    std::string group;    // the XXXF tag
    std::string path;     // from the XXXH header
    Bytes data;           // the XXXD payload
};
struct Cooked {
    Bytes raw;
    std::vector<CookedChunk> roots;
    std::vector<CookedResource> resources;
    // (a level read from the install) reads an external leaf's stored payload; set while the level loads
    std::function<Bytes(const CookedChunk&)> fetch;
    // (a level read from the install) its native scene table (hp_scene.h sceneTableBuild): Level::fromTable reads it
    Bytes sceneTable;
    // a leaf's payload: in raw (a view, `hold` unused) or fetched into `hold`
    const uint8_t* payload(const CookedChunk& c, Bytes& hold) const {
        if (!c.external) return raw.data() + c.payloadOffset();
        if (!fetch) throw std::runtime_error("cooked: an external leaf without a reader");
        hold = fetch(c);
        return hold.data();
    }
    size_t payloadSize(const CookedChunk& c) const { return c.payloadSize(); }
    static bool tagChar(uint8_t c, bool last) {
        return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == ' ' || (last && c >= 'a' && c <= 'z');
    }
    // chunks whose payload is never parsed as more chunks
    static bool leafTag(std::string_view t) {
        static const std::set<std::string_view> leaves{"TGTF", "MVTX", "MIDX", "MEDG", "PRFN", "PRFE", "PLAT"};
        if (t == "MESH" || t == "SMSH" || t == "SBKD") return false;  // containers despite their last letter
        return leaves.count(t) || t[3] == 'H' || t[3] == 'D';
    }
    static std::optional<std::vector<CookedChunk>> chunks(const Bytes& d, uint32_t s, uint32_t e, int depth) {
        std::vector<CookedChunk> out;
        uint32_t o = s;
        while (o < e) {
            if (o + 8 > e) return std::nullopt;
            for (int i = 0; i < 4; ++i)
                if (!tagChar(d[o + i], i == 3)) return std::nullopt;
            const uint32_t z = le32(&d[o + 4]);
            if (z < 4 || uint64_t(o) + 4 + z > e) return std::nullopt;
            CookedChunk c;
            std::memcpy(c.tag, &d[o], 4);
            c.offset = o, c.size = z;
            out.push_back(c);
            o += 4 + z;
        }
        if (depth < 16)
            for (auto& c : out)
                if (!leafTag(c.name()) && c.payloadSize() >= 8)
                    if (auto sub = chunks(d, c.payloadOffset(), c.end(), depth + 1)) c.container = true, c.children = std::move(*sub);
        return out;
    }
    static std::string headerPath(const Bytes& d, const CookedChunk& h) {
        // the longest printable run of 3+ characters (the asset path, or the item's name; headers start with hashes)
        std::string cur, best;
        for (uint32_t i = h.payloadOffset(); i <= h.end(); ++i) {
            const uint8_t c = i < h.end() ? d[i] : 0;
            if (c >= 0x20 && c < 0x7F) cur += char(c);
            else {
                if (cur.size() >= 3 && cur.size() > best.size()) best = cur;
                cur.clear();
            }
        }
        return best;
    }
    static Cooked parse(Bytes b) {
        Cooked c;
        c.raw = std::move(b);
        if (c.raw.size() < 8 || std::memcmp(c.raw.data(), "FORM", 4) != 0) throw std::runtime_error("Not a cooked level (no FORM)");
        auto top = chunks(c.raw, 0, uint32_t(c.raw.size()), 0);
        if (!top || top->size() != 1) throw std::runtime_error("Cooked level: damaged chunk tree");
        c.roots = std::move(*top);
        for (const auto& prof : c.roots[0].children) {
            if (prof.name() != "PROF") continue;
            std::string profile;
            for (const auto& it : prof.children) {
                if (it.name() == "PRFN") {
                    profile = std::string(reinterpret_cast<const char*>(&c.raw[it.payloadOffset()]),
                                          strnlen(reinterpret_cast<const char*>(&c.raw[it.payloadOffset()]), it.payloadSize()));
                    continue;
                }
                // resource groups XXXF = XXXH + XXXD
                if (it.tag[3] == 'F' && it.children.size() == 2 && it.children[0].tag[3] == 'H' && it.children[1].tag[3] == 'D' &&
                    std::memcmp(it.tag, it.children[0].tag, 3) == 0) {
                    CookedResource r;
                    r.profile = profile, r.group = std::string(it.name());
                    r.path = headerPath(c.raw, it.children[0]);
                    const auto& dd = it.children[1];
                    r.data.assign(c.raw.begin() + dd.payloadOffset(), c.raw.begin() + dd.end());
                    c.resources.push_back(std::move(r));
                }
            }
        }
        return c;
    }
    // profiles: name -> item chunks
    std::vector<std::pair<std::string, const CookedChunk*>> items() const {
        std::vector<std::pair<std::string, const CookedChunk*>> out;
        for (const auto& prof : roots[0].children) {
            if (prof.name() != "PROF") continue;
            std::string profile;
            for (const auto& it : prof.children) {
                if (it.name() == "PRFN") profile = headerPath(raw, it);
                else if (it.name() != "PRFE") out.push_back({profile, &it});
            }
        }
        return out;
    }
};

inline std::string cookedTree(const Cooked& c) {
    std::ostringstream o;
    std::function<void(const CookedChunk&, int)> walk = [&](const CookedChunk& ch, int depth) {
        o << std::string(size_t(depth) * 2, ' ') << ch.name() << " @" << std::hex << ch.offset << std::dec << " " << ch.payloadSize();
        if (ch.name() == "PRFN" || (ch.tag[3] == 'H' && !ch.container)) {
            const std::string n = Cooked::headerPath(c.raw, ch);
            if (!n.empty()) o << "  \"" << n << "\"";
        }
        o << "\n";
        // runs of same-tag siblings are summarised after the first two
        std::map<std::string, int> seen;
        for (const auto& k : ch.children) {
            if (++seen[std::string(k.name())] <= 2 || depth < 1) walk(k, depth + 1);
        }
        for (auto& [t, n] : seen)
            if (n > 2 && depth >= 1) o << std::string(size_t(depth + 1) * 2, ' ') << "... " << n << " x " << t << "\n";
    };
    for (const auto& r : c.roots) walk(r, 0);
    o << c.resources.size() << " resources\n";
    for (const auto& r : c.resources) o << "  " << r.profile << " " << r.group << " " << r.data.size() << " " << r.path << "\n";
    return o.str();
}

// ---------------------------------------------------------------- GTF textures
// CellGtf (big-endian): u32 version (0x020101ff or 0x01040100), u32 size, u32 count; per texture u32 id, u32 offset, u32 size and
// a CellGcmTexture: u8 format, u8 mipmaps, u8 dimension, u8 cubemap, u32 remap, u16 width, u16 height, u16 depth,
// u8 location, u8 pad, u32 pitch, u32 offset. Format & 0x9F: 0x81 B8, 0x82 A1R5G5B5, 0x83 A4R4G4B4, 0x84 R5G6B5,
// 0x85 A8R8G8B8, 0x86 DXT1, 0x87 DXT3, 0x88 DXT5, 0x8B G8B8, ...; flag 0x20 = linear (else swizzled), 0x40 = unnormalised.
struct GtfTexture {
    uint8_t format = 0, mipmaps = 1, dimension = 2, cubemap = 0;
    uint32_t remap = 0;
    uint16_t width = 0, height = 0, depth = 1;
    uint32_t pitch = 0;
    uint32_t dataOffset = 0, dataSize = 0;
    uint8_t base() const { return format & 0x9F; }
    bool linear() const { return format & 0x20; }
    bool dxt() const { return base() >= 0x86 && base() <= 0x88; }
    int bytesPerPixel() const {
        switch (base()) {
            case 0x81: return 1;
            case 0x82: case 0x83: case 0x84: case 0x8B: return 2;
            case 0x85: return 4;
            default: return 0;
        }
    }
    const char* formatName() const {
        switch (base()) {
            case 0x81: return "B8";
            case 0x82: return "A1R5G5B5";
            case 0x83: return "A4R4G4B4";
            case 0x84: return "R5G6B5";
            case 0x85: return "A8R8G8B8";
            case 0x86: return "DXT1";
            case 0x87: return "DXT3";
            case 0x88: return "DXT5";
            case 0x8B: return "G8B8";
            default: return "?";
        }
    }
    // bytes of one face's mip chain as the RSX lays it out (DXT: 4x4 blocks; others: w*h*bpp per level)
    size_t levelSize(int level) const {
        const size_t w = std::max(1, width >> level), h = std::max(1, height >> level);
        if (dxt()) return ((w + 3) / 4) * ((h + 3) / 4) * (base() == 0x86 ? 8 : 16);
        return w * h * size_t(bytesPerPixel());
    }
};
struct Gtf {
    std::vector<GtfTexture> textures;
    static std::optional<Gtf> parse(const uint8_t* p, size_t n) {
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
};

// RSX swizzle (Morton order inside the texture, for power-of-two sizes) -> linear, one level
inline void deswizzle(const uint8_t* in, uint8_t* out, uint32_t w, uint32_t h, int bpp) {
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

// ---------------------------------------------------------------- HTEX (install codec 2)
// GTF -> HTEX: a 16-byte little-endian header ('HTEX', version, texture count, GTF size) + the GTF bytes with each
// texture's pixels converted in place: swizzled uncompressed levels are linearised and every pixel word becomes
// little-endian (A8R8G8B8 -> bytes B,G,R,A). DXT blocks stay as they are (the RSX stores them like a PC GPU). The
// GTF header (big-endian) stays: the runtime reads it at HTEX + 16 (htexConverted: which levels were converted).
inline bool gtfLevelRanges(const Bytes& g, std::vector<std::tuple<size_t, size_t, GtfTexture, int>>& ranges) {
    const auto gtf = Gtf::parse(g.data(), g.size());
    if (!gtf) return false;
    for (const auto& t : gtf->textures) {
        if (t.dxt() || !t.bytesPerPixel() || t.dimension != 2) continue;
        const bool pow2 = !(t.width & (t.width - 1)) && !(t.height & (t.height - 1));
        if (!t.linear() && !pow2) continue;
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
// the uncompressed textures HTEX converts (linear rows, little-endian pixels); the others keep the GTF's own layout
inline bool htexConverted(const GtfTexture& t) {
    const bool pow2 = !(t.width & (t.width - 1)) && !(t.height & (t.height - 1));
    return !t.dxt() && t.bytesPerPixel() && t.dimension == 2 && (t.linear() || pow2);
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
    Bytes out(16 + g.size());
    std::memcpy(out.data(), "HTEX", 4);
    const auto gtf = Gtf::parse(g.data(), g.size());
    const uint32_t hdr[3] = {1, uint32_t(gtf->textures.size()), uint32_t(g.size())};
    for (int i = 0; i < 3; ++i)
        for (int b = 0; b < 4; ++b) out[4 + 4 * i + b] = uint8_t(hdr[i] >> (8 * b));
    std::memcpy(out.data() + 16, g.data(), g.size());
    for (const auto& [o, sz, t, l] : ranges) {
        const uint32_t w = std::max(1, t.width >> l), h = std::max(1, t.height >> l);
        const int bpp = t.bytesPerPixel();
        uint8_t* dst = out.data() + 16 + o;
        if (!t.linear()) deswizzle(g.data() + o, dst, w, h, bpp);
        for (size_t p = 0; p + bpp <= sz; p += size_t(bpp)) std::reverse(dst + p, dst + p + bpp);
    }
    return out;
}
inline Bytes htexToGtf(const Bytes& h) {
    if (h.size() < 16 || std::memcmp(h.data(), "HTEX", 4) != 0) throw std::runtime_error("not an HTEX blob");
    Bytes g(h.begin() + 16, h.end());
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

// ---------------------------------------------------------------- SSTR string tables (.str)
// "SSTRPS3 " u32 tableEnd u32 stringBytes u32 1 u32 count u32 hashTable(0x30) u32 offsetTable u32 stringsStart;
// hashTable: count x (u32 key hash, u32 index) sorted by hash; offsetTable: count x u32 (from stringsStart); UTF-8
// strings, NUL-terminated.
struct StringTable {
    std::vector<std::pair<uint32_t, std::string>> entries;  // key hash, text (in hash order)
    static std::optional<StringTable> parse(const Bytes& b) {
        if (b.size() < 0x30 || std::memcmp(b.data(), "SSTRPS3 ", 8) != 0) return std::nullopt;
        const uint32_t count = be32(&b[0x14]), hashes = be32(&b[0x18]), offsets = be32(&b[0x1C]), strings = be32(&b[0x20]);
        if (uint64_t(hashes) + 8ull * count > b.size() || uint64_t(offsets) + 4ull * count > b.size() || strings > b.size()) return std::nullopt;
        StringTable t;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t h = be32(&b[hashes + 8 * i]), idx = be32(&b[hashes + 8 * i + 4]);
            if (idx >= count) return std::nullopt;
            const uint64_t at = uint64_t(strings) + be32(&b[offsets + 4 * idx]);
            if (at >= b.size()) return std::nullopt;
            const char* s = reinterpret_cast<const char*>(&b[size_t(at)]);
            t.entries.push_back({h, std::string(s, strnlen(s, b.size() - size_t(at)))});
        }
        return t;
    }
};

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
// IEEE half -> float (vertex attributes)
inline float halfToFloat(uint16_t h) {
    const uint32_t s = uint32_t(h >> 15) << 31, e = (h >> 10) & 31, m = h & 0x3FF;
    uint32_t f;
    if (e == 0) {
        if (!m) f = s;
        else {
            int ee = -1;
            uint32_t mm = m;
            do ++ee, mm <<= 1;
            while (!(mm & 0x400));
            f = s | uint32_t(127 - 15 - ee) << 23 | (mm & 0x3FF) << 13;
        }
    } else if (e == 31) f = s | 0x7F800000 | m << 13;
    else f = s | (e + 112) << 23 | m << 13;
    float out;
    std::memcpy(&out, &f, 4);
    return out;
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
