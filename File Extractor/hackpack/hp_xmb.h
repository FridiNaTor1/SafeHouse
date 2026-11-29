#pragma once
// XMB: Sanzaru's binary XML ("XMLB" ... "PS3 "), as used by every Scripts/*.xmb, Audio/*.xmb and the cooked levels'
// script resources. Layout and name hash: Bentley-Release/notes/FORMATS.md "XMB".
//
//  header   'XMLB' u32 0x00040000 'PS3 ' u32 size(padded to 4) u16 rootCount u16 0  u32 rootOffset[rootCount]
//  node     u32 nameHash u32 textOffset u32 parentOffset u16 childCount u16 attrCount u32 childTable u32 attrTable
//           then ceil(attrCount/8) u32 words of 4-bit attribute types (attribute i: bits 4*(i%8) of word i/8)
//  children u32 nodeOffset[childCount]           attributes (u32 nameHash, u32 valueOffset)[attrCount]
//  values   0 string: u32 hash + chars + NUL  1 int32  2 float  3 vec2  4 vec3  5 colour (u32 0xRRGGBBAA)
//           text: chars + NUL (no hash)
// All offsets are from the start of the file. Names are stored only as hashes: h = h*31 + toupper(c), h0 = 0, with
// bytes >= 0x80 sign-extended.
// The little-endian install form ("XMBL") is the same layout with every 32/16-bit field byte-swapped.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string_view>
#include <unordered_map>

#include "hp_npdrm.h"

namespace hp {

inline uint32_t xmbHash(std::string_view s) {
    uint32_t h = 0;
    for (const char ch : s) {
        const unsigned char c = (unsigned char)ch;
        // ASCII upper case; other bytes count as signed chars (the game's hash runs on PowerPC with signed char)
        h = h * 31u + (c >= 'a' && c <= 'z' ? uint32_t(c - 32) : uint32_t(int32_t(int8_t(c))));
    }
    return h;
}

enum class XmbType : uint8_t { String = 0, Int = 1, Float = 2, Vec2 = 3, Vec3 = 4, Color = 5 };
inline int xmbTypeFloats(XmbType t) { return t == XmbType::Float ? 1 : t == XmbType::Vec2 ? 2 : t == XmbType::Vec3 ? 3 : 0; }

struct XmbValue {
    XmbType type = XmbType::String;
    std::string str;
    uint32_t strHash = 0;  // as stored (strings)
    int32_t i = 0;     // Int; Color: 0xRRGGBBAA
    float f[3]{};
};
struct XmbNode {
    uint32_t name = 0;
    bool hasText = false;
    std::string text;
    std::vector<std::pair<uint32_t, XmbValue>> attrs;
    std::vector<XmbNode> children;
    const XmbValue* attr(uint32_t h) const {
        for (auto& a : attrs)
            if (a.first == h) return &a.second;
        return nullptr;
    }
    const XmbValue* attr(std::string_view n) const { return attr(xmbHash(n)); }
};

class XmbDoc {
public:
    std::vector<XmbNode> roots;
    bool littleEndian = false;
    // stats: string values whose stored hash differs from the hash of their text (a few long localisation strings)
    size_t hashMismatches = 0;

    static bool isXmb(const uint8_t* p, size_t n) {
        return n >= 0x18 && (std::memcmp(p, "XMLB", 4) == 0 || std::memcmp(p, "XMBL", 4) == 0);
    }
    static XmbDoc parse(const uint8_t* p, size_t n) {
        XmbDoc d;
        if (!isXmb(p, n)) throw std::runtime_error("XMB: bad magic");
        d.littleEndian = std::memcmp(p, "XMBL", 4) == 0;
        Reader r{p, n, d.littleEndian};
        if (r.u32(4) != 0x00040000) throw std::runtime_error("XMB: unknown version");
        const uint32_t count = r.u16(0x10);
        if (0x14 + 4ull * count > n) throw std::runtime_error("XMB: truncated root table");
        for (uint32_t i = 0; i < count; ++i) d.roots.push_back(d.node(r, r.u32(0x14 + 4 * i), 0, 0));
        return d;
    }
    static XmbDoc parse(const Bytes& b) { return parse(b.data(), b.size()); }

    // XMLB (big-endian) <-> XMBL (little-endian): the same layout with every field byte-swapped (lossless both ways)
    static Bytes toLittleEndian(const Bytes& in) { return swapped(in, false); }
    static Bytes toBigEndian(const Bytes& in) { return swapped(in, true); }

private:
    struct Reader {
        const uint8_t* p;
        size_t n;
        bool le;
        void need(size_t o, size_t k) const {
            if (o + k > n || o + k < o) throw std::runtime_error("XMB: offset out of range");
        }
        uint32_t u32(size_t o) const {
            need(o, 4);
            return le ? le32(p + o) : be32(p + o);
        }
        uint16_t u16(size_t o) const {
            need(o, 2);
            return le ? le16(p + o) : be16(p + o);
        }
        float f32(size_t o) const {
            const uint32_t v = u32(o);
            float f;
            std::memcpy(&f, &v, 4);
            return f;
        }
        std::string cstr(size_t o) const {
            need(o, 1);
            const void* e = std::memchr(p + o, 0, n - o);
            if (!e) throw std::runtime_error("XMB: unterminated string");
            return std::string(reinterpret_cast<const char*>(p + o), static_cast<const uint8_t*>(e) - (p + o));
        }
    };
    static Bytes swapped(const Bytes& in, bool fromLittle) {
        if (in.size() < 0x18 || std::memcmp(in.data(), fromLittle ? "XMBL" : "XMLB", 4) != 0)
            throw std::runtime_error(fromLittle ? "XMB: not a little-endian XMB" : "XMB: not a big-endian XMB");
        Bytes out = in;
        std::vector<bool> done(in.size(), false);
        auto swap32 = [&](size_t o) {
            if (o + 4 > out.size()) throw std::runtime_error("XMB: offset out of range");
            if (done[o]) return;
            done[o] = true;
            std::swap(out[o], out[o + 3]), std::swap(out[o + 1], out[o + 2]);
        };
        auto swap16 = [&](size_t o) { std::swap(out[o], out[o + 1]); };
        std::memcpy(out.data(), fromLittle ? "XMLB" : "XMBL", 4);
        Reader r{in.data(), in.size(), fromLittle};
        swap32(4), swap32(12);
        const uint32_t count = r.u16(0x10);
        swap16(0x10), swap16(0x12);
        std::function<void(uint32_t, int)> node = [&](uint32_t o, int depth) {
            if (depth > 256) throw std::runtime_error("XMB: too deep");
            r.need(o, 0x18);
            if (done[o]) return;
            const uint16_t nc = r.u16(o + 12), na = r.u16(o + 14);
            const uint32_t ct = r.u32(o + 16), at = r.u32(o + 20);
            std::vector<uint32_t> typeWords;
            for (uint32_t w = 0; w < (na + 7u) / 8; ++w) typeWords.push_back(r.u32(o + 0x18 + 4 * w));
            swap32(o), swap32(o + 4), swap32(o + 8), swap16(o + 12), swap16(o + 14), swap32(o + 16), swap32(o + 20);
            for (uint32_t w = 0; w < (na + 7u) / 8; ++w) swap32(o + 0x18 + 4 * w);
            for (uint32_t a = 0; a < na; ++a) {
                const uint32_t vo = r.u32(at + 8 * a + 4);
                const auto type = XmbType((typeWords[a / 8] >> (4 * (a % 8))) & 15);
                swap32(at + 8 * a), swap32(at + 8 * a + 4);
                if (type == XmbType::String || type == XmbType::Int || type == XmbType::Color) swap32(vo);
                else if (xmbTypeFloats(type))
                    for (int k = 0; k < xmbTypeFloats(type); ++k) swap32(vo + 4 * k);
                else throw std::runtime_error("XMB: unknown attribute type " + std::to_string(int(type)));
            }
            for (uint32_t c = 0; c < nc; ++c) {
                const uint32_t co = r.u32(ct + 4 * c);
                swap32(ct + 4 * c);
                node(co, depth + 1);
            }
        };
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t ro = r.u32(0x14 + 4 * i);
            swap32(0x14 + 4 * i);
            node(ro, 0);
        }
        return out;
    }
    XmbNode node(const Reader& r, uint32_t o, uint32_t parent, int depth) {
        if (depth > 256) throw std::runtime_error("XMB: too deep");
        XmbNode nd;
        nd.name = r.u32(o);
        const uint32_t text = r.u32(o + 4), par = r.u32(o + 8);
        const uint16_t nc = r.u16(o + 12), na = r.u16(o + 14);
        const uint32_t ct = r.u32(o + 16), at = r.u32(o + 20);
        if (par != parent) throw std::runtime_error("XMB: parent link mismatch at " + std::to_string(o) + " par " + std::to_string(par) + " expected " + std::to_string(parent));
        if (text) nd.hasText = true, nd.text = r.cstr(text);
        for (uint32_t a = 0; a < na; ++a) {
            const uint32_t h = r.u32(at + 8 * a), vo = r.u32(at + 8 * a + 4);
            XmbValue v;
            v.type = XmbType((r.u32(o + 0x18 + 4 * (a / 8)) >> (4 * (a % 8))) & 15);
            switch (v.type) {
                case XmbType::String:
                    v.strHash = r.u32(vo);
                    v.str = r.cstr(vo + 4);
                    if (xmbHash(v.str) != v.strHash) ++hashMismatches;
                    break;
                case XmbType::Int:
                case XmbType::Color: v.i = int32_t(r.u32(vo)); break;
                case XmbType::Float:
                case XmbType::Vec2:
                case XmbType::Vec3:
                    for (int k = 0; k < xmbTypeFloats(v.type); ++k) v.f[k] = r.f32(vo + 4 * k);
                    break;
                default: throw std::runtime_error("XMB: unknown attribute type " + std::to_string(int(v.type)));
            }
            nd.attrs.emplace_back(h, std::move(v));
        }
        for (uint32_t c = 0; c < nc; ++c) nd.children.push_back(node(r, r.u32(ct + 4 * c), o, depth + 1));
        return nd;
    }
};

// ---------------------------------------------------------------- names
// hash -> name. The built-in list (xmb_names.inc: names recovered from the executable's strings and by a dictionary
// search over the hash, see FORMATS.md) plus any the caller adds (e.g. every string of the decrypted EBOOT).
class XmbNames {
public:
    static XmbNames& builtIn() {
        static XmbNames n = [] {
            XmbNames t;
            static const char* const list =
#include "xmb_names.inc"
                ;
            t.addList(list);
            return t;
        }();
        return n;
    }
    void add(std::string_view name) {
        if (name.empty()) return;
        m_names.try_emplace(xmbHash(name), std::string(name));
    }
    void addList(std::string_view text) {
        size_t s = 0;
        while (s < text.size()) {
            size_t e = text.find('\n', s);
            if (e == std::string_view::npos) e = text.size();
            std::string_view l = text.substr(s, e - s);
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
            if (!l.empty() && l[0] != '#') add(l);
            s = e + 1;
        }
    }
    const std::string* find(uint32_t h) const {
        const auto it = m_names.find(h);
        return it == m_names.end() ? nullptr : &it->second;
    }
    std::string name(uint32_t h) const {
        if (const auto* n = find(h)) return *n;
        char b[16];
        std::snprintf(b, sizeof b, "h_%08x", h);
        return b;
    }
    size_t size() const { return m_names.size(); }

private:
    std::unordered_map<uint32_t, std::string> m_names;
};

// ---------------------------------------------------------------- text form
// XML-like: strings as given, ints in decimal, floats always with a '.' or exponent, vectors "(x, y, z)", colours
// "#rrggbbaa".
inline std::string xmbFloat(float f) {
    char b[48];
    std::snprintf(b, sizeof b, "%.9g", double(f));
    std::string s = b;
    if (s.find_first_of(".eEn") == std::string::npos) s += ".0";
    return s;
}
inline std::string xmbValueText(const XmbValue& v) {
    switch (v.type) {
        case XmbType::String: return v.str;
        case XmbType::Int: return std::to_string(v.i);
        case XmbType::Float: return xmbFloat(v.f[0]);
        case XmbType::Color: {
            char b[16];
            std::snprintf(b, sizeof b, "#%08x", uint32_t(v.i));
            return b;
        }
        default: {
            std::string s = "(";
            for (int k = 0; k < xmbTypeFloats(v.type); ++k) s += (k ? ", " : "") + xmbFloat(v.f[k]);
            return s + ")";
        }
    }
}
inline std::string xmlEscape(std::string_view s, bool attr) {
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (attr && c == '"') o += "&quot;";
        else if (attr && c == '\n') o += "&#10;";
        else o += c;
    }
    return o;
}
inline void xmbToText(const XmbNode& n, const XmbNames& names, std::string& out, int depth = 0) {
    out.append(size_t(depth) * 2, ' ');
    out += '<' + names.name(n.name);
    for (const auto& [h, v] : n.attrs) out += ' ' + names.name(h) + "=\"" + xmlEscape(xmbValueText(v), true) + '"';
    if (n.children.empty() && !n.hasText) {
        out += "/>\n";
        return;
    }
    out += '>';
    if (n.hasText) out += xmlEscape(n.text, false);
    if (!n.children.empty()) {
        out += '\n';
        for (const auto& c : n.children) xmbToText(c, names, out, depth + 1);
        out.append(size_t(depth) * 2, ' ');
    }
    out += "</" + names.name(n.name) + ">\n";
}
inline std::string xmbToText(const XmbDoc& d, const XmbNames& names) {
    std::string out;
    for (const auto& r : d.roots) xmbToText(r, names, out);
    return out;
}

// every hash a document uses (names: elements and attributes)
inline void xmbCollectNames(const XmbNode& n, const std::function<void(uint32_t, bool)>& f) {
    f(n.name, true);
    for (const auto& a : n.attrs) f(a.first, false);
    for (const auto& c : n.children) xmbCollectNames(c, f);
}

}  // namespace hp
