#pragma once
// Bentley's Hackpack: Havok 2011.3 data (our own reader; no Havok SDK code, no third-party HKX code).
//
// Two container formats occur:
//   * packfiles (`57E0E057 10C0C010`): the in-memory object image of the PS3 build (big-endian, 4-byte pointers),
//     sections __classnames__ / __types__ / __data__ with local / global / virtual fixups. The objects are read
//     with the game's own class layouts (hkx_classes.inc, generated from the EBOOT's reflection by
//     tools/hackpack/hp_hkclass.py).
//   * binary tagfiles (`1E0DB0CA CEFA11D0`, version 3): a little-endian, self-describing stream (class metadata +
//     objects) used by 179 animation files and many cooked HKAD payloads.
// Both are read into the same generic object model (hk::Doc). Format notes: Bentley-Release/notes/FORMATS.md.
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_map>

#include <iostream>

#include "hp_source.h"

namespace hp::hk {

// hkClassMember::Type (the reflection's numbering)
enum Ty : uint8_t {
    T_VOID, T_BOOL, T_CHAR, T_INT8, T_UINT8, T_INT16, T_UINT16, T_INT32, T_UINT32, T_INT64, T_UINT64, T_REAL,
    T_VECTOR4, T_QUATERNION, T_MATRIX3, T_ROTATION, T_QSTRANSFORM, T_MATRIX4, T_TRANSFORM, T_ZERO, T_POINTER,
    T_FUNCTIONPOINTER, T_ARRAY, T_INPLACEARRAY, T_ENUM, T_STRUCT, T_SIMPLEARRAY, T_HOMOGENEOUSARRAY, T_VARIANT,
    T_CSTRING, T_ULONG, T_FLAGS, T_HALF, T_STRINGPTR, T_RELARRAY, T_MAX
};
struct MemberDef {
    const char* name;
    uint32_t offset;
    Ty type, sub;
    const char* cls;
    int carray;
    uint32_t flags;
};
struct ClassDef {
    const char* name;
    const char* parent;
    uint32_t size, first, count;
};
inline constexpr uint32_t kSerializeIgnored = 0x400;

inline const std::vector<ClassDef>& classDefs() {
    static const std::vector<ClassDef> v = {
#define HKC(n, p, s, f, c) ClassDef{n, p, s, f, c}
#include "hkx_classes.inc"
#undef HKC
    };
    return v;
}
inline const std::vector<MemberDef>& memberDefs() {
    static const std::vector<MemberDef> v = {
#define HKM(n, o, t, s, c, a, f) MemberDef{n, o, T_##t, T_##s, c, a, f}
#include "hkx_classes.inc"
#undef HKM
    };
    return v;
}
inline const ClassDef* findClass(std::string_view name) {
    static const auto map = [] {
        std::unordered_map<std::string, const ClassDef*> m;
        for (const auto& c : classDefs()) m.emplace(c.name, &c);  // the first registration wins
        return m;
    }();
    auto it = map.find(std::string(name));
    return it == map.end() ? nullptr : it->second;
}
// every member of a class, base classes first
inline std::vector<const MemberDef*> allMembers(const ClassDef* c) {
    std::vector<const ClassDef*> chain;
    for (; c; c = *c->parent ? findClass(c->parent) : nullptr) chain.push_back(c);
    std::vector<const MemberDef*> out;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
        for (uint32_t i = 0; i < (*it)->count; ++i) out.push_back(&memberDefs()[(*it)->first + i]);
    return out;
}
inline bool isA(std::string_view cls, std::string_view base) {
    for (const ClassDef* c = findClass(cls); c; c = *c->parent ? findClass(c->parent) : nullptr)
        if (base == c->name) return true;
    return cls == base;
}
// size of one value of a (non-array) type in the PS3 layout
inline uint32_t typeSize(Ty t, Ty sub, const char* cls) {
    switch (t) {
        case T_BOOL: case T_CHAR: case T_INT8: case T_UINT8: return 1;
        case T_INT16: case T_UINT16: case T_HALF: return 2;
        case T_INT32: case T_UINT32: case T_REAL: case T_ULONG: case T_POINTER: case T_FUNCTIONPOINTER:
        case T_CSTRING: case T_STRINGPTR: case T_RELARRAY: return 4;
        case T_INT64: case T_UINT64: case T_VARIANT: case T_SIMPLEARRAY: return 8;
        case T_VECTOR4: case T_QUATERNION: return 16;
        case T_MATRIX3: case T_ROTATION: case T_QSTRANSFORM: return 48;
        case T_MATRIX4: case T_TRANSFORM: return 64;
        case T_ARRAY: case T_HOMOGENEOUSARRAY: return 12;
        case T_ENUM: case T_FLAGS: return typeSize(sub, T_VOID, nullptr);
        case T_STRUCT: {
            const ClassDef* c = cls && *cls ? findClass(cls) : nullptr;
            return c ? c->size : 0;
        }
        default: return 0;
    }
}
inline uint32_t realCount(Ty t) {  // floats in a vector-like type
    switch (t) {
        case T_REAL: return 1;
        case T_VECTOR4: case T_QUATERNION: return 4;
        case T_MATRIX3: case T_ROTATION: case T_QSTRANSFORM: return 12;
        case T_MATRIX4: case T_TRANSFORM: return 16;
        default: return 0;
    }
}

// ---------------------------------------------------------------- the generic object model
struct Object;
struct Value {
    enum Kind : uint8_t { Null, Int, Real, Str, Ref, Struct, Array, Bytes_, Ints, Reals } k = Null;
    int64_t i = 0;                // Int; Ref: the object index (-1 = null)
    std::string s;                // Str
    std::vector<float> f;         // Real (1..16 floats), Reals (flattened)
    std::vector<int64_t> ints;    // Ints
    Bytes bytes;                  // Bytes_
    std::shared_ptr<Object> st;   // Struct
    std::vector<Value> a;         // Array (structs, refs, strings)
    uint32_t width = 1;           // floats per element of a Reals array
    size_t size() const {
        switch (k) {
            case Array: return a.size();
            case Bytes_: return bytes.size();
            case Ints: return ints.size();
            case Reals: return width ? f.size() / width : 0;
            default: return 0;
        }
    }
    int64_t asInt(int64_t d = 0) const { return k == Int ? i : k == Real && !f.empty() ? int64_t(f[0]) : d; }
    float asReal(float d = 0) const { return k == Real && !f.empty() ? f[0] : k == Int ? float(i) : d; }
};
struct Object {
    std::string cls;
    std::vector<std::pair<std::string, Value>> m;
    const Value* get(std::string_view n) const {
        for (const auto& [k, v] : m)
            if (k == n) return &v;
        return nullptr;
    }
    int64_t i(std::string_view n, int64_t d = 0) const { auto* v = get(n); return v ? v->asInt(d) : d; }
    float r(std::string_view n, float d = 0) const { auto* v = get(n); return v ? v->asReal(d) : d; }
    std::string s(std::string_view n) const { auto* v = get(n); return v && v->k == Value::Str ? v->s : std::string(); }
    const std::vector<float>* vec(std::string_view n) const { auto* v = get(n); return v && (v->k == Value::Real || v->k == Value::Reals) ? &v->f : nullptr; }
};
struct Doc {
    std::string format;           // "packfile" / "tagfile"
    std::string version;          // e.g. hk_2011.3.0-r1
    bool bigEndian = false;
    std::vector<Object> objects;
    int root = -1;                // hkRootLevelContainer
    std::vector<std::string> unknownClasses;
    const Object* obj(const Value* v) const {
        return v && v->k == Value::Ref && v->i >= 0 && size_t(v->i) < objects.size() ? &objects[size_t(v->i)] : nullptr;
    }
    // the root container's variants of a class (or derived)
    std::vector<const Object*> named(std::string_view base) const {
        std::vector<const Object*> out;
        if (root < 0) return out;
        const Value* nv = objects[size_t(root)].get("namedVariants");
        if (!nv) return out;
        for (const auto& e : nv->a)
            if (e.st)
                if (const Object* o = obj(e.st->get("variant")); o && isA(o->cls, base)) out.push_back(o);
        return out;
    }
    std::vector<const Object*> all(std::string_view base) const {
        std::vector<const Object*> out;
        for (const auto& o : objects)
            if (isA(o.cls, base)) out.push_back(&o);
        return out;
    }
};

inline bool isPackfile(const uint8_t* d, size_t n) { return n >= 0x40 && be32(d) == 0x57E0E057 && be32(d + 4) == 0x10C0C010; }
inline bool isTagfile(const uint8_t* d, size_t n) { return n >= 8 && le32(d) == 0xCAB00D1E && le32(d + 4) == 0xD011FACE; }
inline bool isHkx(const uint8_t* d, size_t n) { return isPackfile(d, n) || isTagfile(d, n); }
inline bool isBigEndianPackfile(const uint8_t* d, size_t n) { return isPackfile(d, n) && d[0x11] == 0; }

// ---------------------------------------------------------------- packfiles
// header (0x40): magic[2], u32 userTag, s32 fileVersion (9), u8 layoutRules[4] (pointer size 4, littleEndian 0,
// reusePadding 1, emptyBaseClass 1), s32 numSections, s32 contentsSection, s32 contentsOffset, s32
// contentsClassNameSection, s32 contentsClassNameOffset, char contentsVersion[16], s32 flags, s16 maxPredicate,
// s16 predicateArraySizePlusPadding. Section headers (0x30): char tag[19] + 0xFF, u32 absoluteDataStart, then
// localFixups, globalFixups, virtualFixups, exports, imports, end (relative to absoluteDataStart).
struct Packfile {
    struct Section {
        std::string tag;
        uint32_t start = 0, local = 0, global = 0, virt = 0, exports = 0, imports = 0, end = 0;
    };
    const Bytes* raw = nullptr;
    bool be = true;
    int fileVersion = 0, contentsSection = 0;
    uint32_t contentsOffset = 0;
    std::string version;
    std::vector<Section> secs;
    std::unordered_map<uint32_t, uint32_t> ptr;  // absolute pointer field -> absolute target
    struct Vobj {
        uint32_t at;
        std::string cls;
    };
    std::vector<Vobj> vobjs;                       // virtual fixups (objects with a class)
    std::unordered_map<uint32_t, int> objAt;       // absolute -> object index

    uint32_t u32(uint32_t o) const { return be ? be32(&(*raw)[o]) : le32(&(*raw)[o]); }
    uint16_t u16(uint32_t o) const { const uint8_t* p = &(*raw)[o]; return be ? uint16_t(p[0] << 8 | p[1]) : uint16_t(p[1] << 8 | p[0]); }
    uint64_t u64(uint32_t o) const { return be ? (uint64_t(u32(o)) << 32 | u32(o + 4)) : (uint64_t(u32(o + 4)) << 32 | u32(o)); }
    float f32(uint32_t o) const { uint32_t v = u32(o); float f; std::memcpy(&f, &v, 4); return f; }
    bool in(uint32_t o, uint32_t n) const { return uint64_t(o) + n <= raw->size(); }

    static Packfile parse(const Bytes& b) {
        Packfile p;
        p.raw = &b;
        if (!isPackfile(b.data(), b.size())) throw std::runtime_error("HKX: not a packfile");
        p.be = b[0x11] == 0;  // layoutRules.littleEndian (the magic words read the same both ways)
        p.fileVersion = int(p.u32(0xC));
        if (b[0x10] != 4) throw std::runtime_error("HKX: pointer size " + std::to_string(b[0x10]) + " (only 4 is supported)");
        const uint32_t ns = p.u32(0x14);
        if (ns > 16 || 0x40 + ns * 0x30 > b.size()) throw std::runtime_error("HKX: bad section count");
        p.contentsSection = int(p.u32(0x18));
        p.contentsOffset = p.u32(0x1C);
        p.version = std::string(reinterpret_cast<const char*>(&b[0x28]), strnlen(reinterpret_cast<const char*>(&b[0x28]), 16));
        for (uint32_t i = 0; i < ns; ++i) {
            const uint32_t o = 0x40 + i * 0x30;
            Section s;
            s.tag = std::string(reinterpret_cast<const char*>(&b[o]), strnlen(reinterpret_cast<const char*>(&b[o]), 19));
            s.start = p.u32(o + 20), s.local = p.u32(o + 24), s.global = p.u32(o + 28), s.virt = p.u32(o + 32);
            s.exports = p.u32(o + 36), s.imports = p.u32(o + 40), s.end = p.u32(o + 44);
            if (uint64_t(s.start) + s.end > b.size() || s.local > s.global || s.global > s.virt || s.virt > s.exports || s.exports > s.end)
                throw std::runtime_error("HKX: damaged section " + s.tag);
            p.secs.push_back(s);
        }
        auto cname = [&](uint32_t sec, uint32_t off) -> std::string {
            if (sec >= p.secs.size()) return {};
            const uint32_t a = p.secs[sec].start + off;
            if (a >= b.size()) return {};
            return std::string(reinterpret_cast<const char*>(&b[a]), strnlen(reinterpret_cast<const char*>(&b[a]), b.size() - a));
        };
        for (uint32_t si = 0; si < p.secs.size(); ++si) {
            const Section& s = p.secs[si];
            for (uint32_t o = s.start + s.local; o + 8 <= s.start + s.global; o += 8) {
                const uint32_t src = p.u32(o);
                if (src == 0xFFFFFFFF) continue;
                p.ptr[s.start + src] = s.start + p.u32(o + 4);
            }
            for (uint32_t o = s.start + s.global; o + 12 <= s.start + s.virt; o += 12) {
                const uint32_t src = p.u32(o);
                if (src == 0xFFFFFFFF) continue;
                const uint32_t ds = p.u32(o + 4);
                if (ds < p.secs.size()) p.ptr[s.start + src] = p.secs[ds].start + p.u32(o + 8);
            }
            for (uint32_t o = s.start + s.virt; o + 12 <= s.start + s.exports; o += 12) {
                const uint32_t src = p.u32(o);
                if (src == 0xFFFFFFFF) continue;
                p.objAt[s.start + src] = int(p.vobjs.size());
                p.vobjs.push_back({s.start + src, cname(p.u32(o + 4), p.u32(o + 8))});
            }
        }
        return p;
    }
    std::optional<uint32_t> target(uint32_t field) const {
        auto it = ptr.find(field);
        if (it == ptr.end()) return std::nullopt;
        return it->second;
    }
    std::string cstr(uint32_t a) const {
        if (a >= raw->size()) return {};
        return std::string(reinterpret_cast<const char*>(&(*raw)[a]), strnlen(reinterpret_cast<const char*>(&(*raw)[a]), raw->size() - a));
    }
    uint32_t contentsAbs() const { return contentsSection >= 0 && size_t(contentsSection) < secs.size() ? secs[size_t(contentsSection)].start + contentsOffset : 0; }
};

struct PackReader {
    const Packfile& p;
    Doc& doc;
    std::set<std::string> unknown;
    Value scalar(uint32_t a, Ty t, Ty sub, const char* cls) {
        Value v;
        switch (t) {
            case T_BOOL: case T_UINT8: v.k = Value::Int, v.i = (*p.raw)[a]; break;
            case T_CHAR: case T_INT8: v.k = Value::Int, v.i = int8_t((*p.raw)[a]); break;
            case T_INT16: v.k = Value::Int, v.i = int16_t(p.u16(a)); break;
            case T_UINT16: v.k = Value::Int, v.i = p.u16(a); break;
            case T_HALF: {  // hkHalf: the high 16 bits of a float
                const uint32_t w = uint32_t(p.u16(a)) << 16;
                float f;
                std::memcpy(&f, &w, 4);
                v.k = Value::Real, v.f = {f};
                break;
            }
            case T_INT32: v.k = Value::Int, v.i = int32_t(p.u32(a)); break;
            case T_UINT32: case T_ULONG: v.k = Value::Int, v.i = p.u32(a); break;
            case T_INT64: case T_UINT64: v.k = Value::Int, v.i = int64_t(p.u64(a)); break;
            case T_ENUM: case T_FLAGS: return scalar(a, sub, T_VOID, nullptr);
            case T_REAL: case T_VECTOR4: case T_QUATERNION: case T_MATRIX3: case T_ROTATION: case T_QSTRANSFORM:
            case T_MATRIX4: case T_TRANSFORM:
                v.k = Value::Real;
                for (uint32_t i = 0; i < realCount(t); ++i) v.f.push_back(p.f32(a + 4 * i));
                break;
            case T_POINTER: {
                v.k = Value::Ref, v.i = -1;
                if (auto t2 = p.target(a)) {
                    auto it = p.objAt.find(*t2);
                    if (it != p.objAt.end()) v.i = it->second;
                    else if (sub == T_STRUCT && cls && *cls) {  // a pointer to a non-virtual struct
                        v.k = Value::Struct;
                        v.st = object(*t2, findClass(cls), cls);
                    }
                }
                break;
            }
            case T_CSTRING: case T_STRINGPTR:
                if (auto t2 = p.target(a)) v.k = Value::Str, v.s = p.cstr(*t2);
                break;
            case T_STRUCT:
                v.k = Value::Struct;
                v.st = object(a, findClass(cls ? cls : ""), cls ? cls : "");
                break;
            case T_VARIANT: {
                Value r = scalar(a, T_POINTER, T_VOID, nullptr);
                return r;
            }
            default: break;
        }
        return v;
    }
    Value array(uint32_t data, uint32_t n, Ty sub, const char* cls) {
        Value v;
        const uint32_t es = typeSize(sub, T_VOID, cls);
        if (n && (!es || !p.in(data, es * n))) return v;
        if (sub == T_UINT8 || sub == T_INT8 || sub == T_BOOL || sub == T_CHAR) {
            v.k = Value::Bytes_;
            v.bytes.assign(p.raw->begin() + data, p.raw->begin() + data + n);
        } else if (realCount(sub)) {
            v.k = Value::Reals, v.width = realCount(sub);
            for (uint32_t i = 0; i < n * v.width; ++i) v.f.push_back(p.f32(data + 4 * i));
        } else if (sub == T_INT16 || sub == T_UINT16 || sub == T_INT32 || sub == T_UINT32 || sub == T_ULONG || sub == T_INT64 || sub == T_UINT64) {
            v.k = Value::Ints;
            for (uint32_t i = 0; i < n; ++i) v.ints.push_back(scalar(data + es * i, sub, T_VOID, nullptr).i);
        } else {
            v.k = Value::Array;
            for (uint32_t i = 0; i < n; ++i) v.a.push_back(scalar(data + es * i, sub, T_VOID, cls));
        }
        return v;
    }
    Value member(uint32_t base, const MemberDef& m) {
        const uint32_t a = base + m.offset;
        if (m.carray > 0) {  // C array: like an array stored in place
            Value v = array(a, uint32_t(m.carray), m.type, m.cls);
            return v;
        }
        switch (m.type) {
            case T_ARRAY: case T_SIMPLEARRAY: {
                const uint32_t n = m.type == T_ARRAY ? p.u32(a + 4) : p.u32(a + 4);
                auto d = p.target(a);
                if (!d) {
                    Value v;
                    v.k = (m.sub == T_STRUCT || m.sub == T_POINTER || m.sub == T_STRINGPTR || m.sub == T_CSTRING) ? Value::Array : Value::Ints;
                    if (m.sub == T_UINT8 || m.sub == T_INT8 || m.sub == T_BOOL) v.k = Value::Bytes_;
                    if (realCount(m.sub)) v.k = Value::Reals, v.width = realCount(m.sub);
                    return v;
                }
                return array(*d, n, m.sub, m.cls);
            }
            case T_HOMOGENEOUSARRAY: case T_RELARRAY: case T_INPLACEARRAY: case T_FUNCTIONPOINTER: case T_ZERO: case T_VOID:
                return {};
            default: return scalar(a, m.type, m.sub, m.cls);
        }
    }
    std::shared_ptr<Object> object(uint32_t a, const ClassDef* c, std::string_view name) {
        auto o = std::make_shared<Object>();
        fill(*o, a, c, name);
        return o;
    }
    void fill(Object& o, uint32_t a, const ClassDef* c, std::string_view name) {
        o.cls = std::string(name);
        if (!c) {
            unknown.insert(o.cls);
            return;
        }
        if (!p.in(a, c->size)) return;
        for (const MemberDef* m : allMembers(c)) {
            if (m->flags & kSerializeIgnored) continue;
            o.m.emplace_back(m->name, member(a, *m));
        }
    }
};

inline Doc readPackfile(const Bytes& b) {
    const Packfile p = Packfile::parse(b);
    Doc d;
    d.format = "packfile";
    d.version = p.version;
    d.bigEndian = p.be;
    d.objects.resize(p.vobjs.size());
    PackReader r{p, d, {}};
    for (size_t i = 0; i < p.vobjs.size(); ++i) r.fill(d.objects[i], p.vobjs[i].at, findClass(p.vobjs[i].cls), p.vobjs[i].cls);
    // the contents object (hkRootLevelContainer has no vtable, so it is not among the virtual fixups)
    const uint32_t c = p.contentsAbs();
    auto it = p.objAt.find(c);
    if (it != p.objAt.end()) d.root = it->second;
    else {
        Object root;
        r.fill(root, c, findClass("hkRootLevelContainer"), "hkRootLevelContainer");
        d.root = int(d.objects.size());
        d.objects.push_back(std::move(root));
    }
    d.unknownClasses.assign(r.unknown.begin(), r.unknown.end());
    return d;
}

// ---------------------------------------------------------------- packfile byte order (the install codec)
// A packfile in the other byte order: every header / section / fixup word, every class-name signature and every
// member of every object (by the game's class layouts, following arrays and struct pointers) byte-swapped, and
// layoutRules.littleEndian flipped. Byte data (strings, spline data, MOPP code: already byte-order independent;
// the spline stream is little-endian in every file, `endian` = 0) is unchanged. Returns nullopt when a file holds
// something it cannot swap exactly (an unknown class, an exports / imports table, an overlap); the installer then
// keeps the original. Swapping twice gives the input back.
struct PackSwap {
    const Packfile& p;
    Bytes& out;
    std::map<uint32_t, uint32_t> done;  // swapped ranges: start -> size
    bool ok = true;
    void swapRange(uint32_t a, uint32_t n) {
        if (n <= 1) return;
        if (!p.in(a, n)) { ok = false; return; }
        auto it = done.lower_bound(a);
        if (it != done.end() && it->first == a) {
            if (it->second != n) ok = false;  // the same bytes seen as another type
            return;
        }
        if (it != done.end() && it->first < a + n) { ok = false; return; }
        if (it != done.begin()) {
            auto pr = std::prev(it);
            if (pr->first + pr->second > a) { ok = false; return; }
        }
        done.emplace(a, n);
        std::reverse(out.begin() + a, out.begin() + a + n);
    }
    void words(uint32_t a, uint32_t count, uint32_t size) {
        for (uint32_t i = 0; i < count; ++i) swapRange(a + i * size, size);
    }
    // one value of a type at a (the element of an array / C array, or a member)
    void value(uint32_t a, Ty t, Ty sub, const char* cls) {
        switch (t) {
            case T_BOOL: case T_CHAR: case T_INT8: case T_UINT8: case T_VOID: case T_ZERO: return;
            case T_INT16: case T_UINT16: case T_HALF: swapRange(a, 2); return;
            case T_INT32: case T_UINT32: case T_REAL: case T_ULONG: case T_CSTRING: case T_STRINGPTR: case T_FUNCTIONPOINTER:
                swapRange(a, 4);
                return;
            case T_INT64: case T_UINT64: swapRange(a, 8); return;
            case T_ENUM: case T_FLAGS: value(a, sub, T_VOID, nullptr); return;
            case T_VECTOR4: case T_QUATERNION: case T_MATRIX3: case T_ROTATION: case T_QSTRANSFORM: case T_MATRIX4: case T_TRANSFORM:
                words(a, realCount(t), 4);
                return;
            case T_POINTER:
                swapRange(a, 4);
                if (sub == T_STRUCT && cls && *cls)
                    if (auto d = p.target(a); d && !p.objAt.count(*d)) object(*d, findClass(cls));
                return;
            case T_VARIANT: words(a, 2, 4); return;
            case T_STRUCT: object(a, findClass(cls ? cls : "")); return;
            case T_ARRAY: case T_SIMPLEARRAY: {
                const uint32_t n = p.u32(a + 4);
                words(a, t == T_ARRAY ? 3 : 2, 4);
                if (!n) return;
                const auto d = p.target(a);
                if (!d) return;  // an array whose data is not in the file
                const uint32_t es = typeSize(sub, T_VOID, cls);
                if (!es) { ok = false; return; }
                for (uint32_t i = 0; i < n && ok; ++i) value(*d + i * es, sub, T_VOID, cls);
                return;
            }
            case T_RELARRAY: case T_HOMOGENEOUSARRAY: case T_INPLACEARRAY: default:
                ok = false;
                return;
        }
    }
    void object(uint32_t a, const ClassDef* c) {
        if (!c) { ok = false; return; }
        for (const MemberDef* m : allMembers(c)) {
            if (!ok) return;
            if (m->carray > 0) {
                const uint32_t es = typeSize(m->type, m->sub, m->cls);
                for (int i = 0; i < m->carray; ++i) value(a + m->offset + uint32_t(i) * es, m->type, m->sub, m->cls);
            } else
                value(a + m->offset, m->type, m->sub, m->cls);
        }
    }
};
inline std::optional<Bytes> packfileSwapped(const Bytes& in) {
    Packfile p;
    try {
        p = Packfile::parse(in);
    } catch (...) {
        return std::nullopt;
    }
    Bytes out = in;
    PackSwap s{p, out, {}};
    // header: magic x2, userTag, fileVersion; layoutRules bytes; numSections .. contentsClassNameOffset (5 words);
    // contentsVersion[16]; flags; maxPredicate (s16), predicateArraySizePlusPadding (s16)
    s.words(0, 4, 4);
    out[0x11] = in[0x11] ? 0 : 1;
    s.words(0x14, 5, 4);
    s.swapRange(0x38, 4);
    s.swapRange(0x3C, 2), s.swapRange(0x3E, 2);
    for (size_t i = 0; i < p.secs.size(); ++i) s.words(uint32_t(0x40 + i * 0x30 + 20), 7, 4);
    for (const auto& sec : p.secs) {
        if (sec.exports != sec.imports || sec.imports != sec.end) return std::nullopt;  // exports / imports: none here
        // the fixup tables (local, global, virtual): words up to the exports
        s.words(sec.start + sec.local, (sec.exports - sec.local) / 4, 4);
        if (sec.tag == "__classnames__") {
            for (uint32_t o = sec.start; o + 5 <= sec.start + sec.local;) {
                if (in[o] == 0xFF && in[o + 1] == 0xFF && in[o + 2] == 0xFF && in[o + 3] == 0xFF) break;  // padding
                s.swapRange(o, 4);
                o += 5;
                while (o < sec.start + sec.local && in[o]) ++o;
                ++o;
            }
        } else if (sec.tag == "__types__") {
            if (sec.local) return std::nullopt;
        }
    }
    // the objects: every virtual object, and the contents (hkRootLevelContainer has no vtable)
    for (const auto& v : p.vobjs) {
        s.object(v.at, findClass(v.cls));
        if (!s.ok) return std::nullopt;
    }
    if (!p.objAt.count(p.contentsAbs())) s.object(p.contentsAbs(), findClass("hkRootLevelContainer"));
    if (!s.ok) return std::nullopt;
    return out;
}

// ---------------------------------------------------------------- binary tagfiles (version 3)
// Little-endian. Integers are variable-length: the first byte holds the sign (bit 0) and 6 value bits, every byte
// bit 7 = more; later bytes add 7 bits each. Strings: length n > 0 + bytes (remembered), 0 = "", -k = the k-th
// remembered string (the table starts with "" and null). Tags: 1 file info (version), 2 metadata, 3 object,
// 4 object (remembered), 5 back reference, 6 null, 7 end. Metadata: name, version, parent class index, member
// count, members (name, type, + class name for object / struct, + count for tuples). Types: 1 byte, 2 int,
// 3 real, 4/5/6/7 vec4/8/12/16 reals, 8 object, 9 struct, 10 string; | 0x10 array, | 0x20 tuple. An object:
// class index, a bit field of the present members (all members, bases first), then the values. Arrays: count,
// then the items; arrays of structs are stored column by column (bit field once, then each present member as an
// array); arrays of ints carry a leading width byte in version 3 (see readInts).
struct TagReader {
    const Bytes& b;
    size_t o = 8;
    Doc& doc;
    int version = 0;
    struct TMember {
        std::string name;
        int type = 0, tuple = 0;
        std::string cls;
    };
    struct TClass {
        std::string name;
        int version = 0, parent = 0;
        std::vector<TMember> members;
    };
    std::vector<TClass> classes{TClass{}};
    std::vector<std::string> strings{"", ""};
    std::vector<int> remembered;  // object indices

    uint8_t byte() {
        if (o >= b.size()) throw std::runtime_error("tagfile: truncated");
        return b[o++];
    }
    int64_t vint() {
        uint8_t c = byte();
        const bool neg = c & 1;
        uint64_t v = (c >> 1) & 0x3F;
        int shift = 6;
        while (c & 0x80) {
            c = byte();
            v |= uint64_t(c & 0x7F) << shift;
            shift += 7;
            if (shift > 63) throw std::runtime_error("tagfile: bad integer");
        }
        return neg ? -int64_t(v) : int64_t(v);
    }
    float real() {
        if (o + 4 > b.size()) throw std::runtime_error("tagfile: truncated");
        float f;
        uint32_t v = le32(&b[o]);
        std::memcpy(&f, &v, 4);
        o += 4;
        return f;
    }
    std::string str() {
        const int64_t n = vint();
        if (n > 0) {
            if (o + size_t(n) > b.size()) throw std::runtime_error("tagfile: truncated string");
            std::string s(reinterpret_cast<const char*>(&b[o]), size_t(n));
            o += size_t(n);
            strings.push_back(s);
            return s;
        }
        if (n == 0) return {};
        if (size_t(-n) >= strings.size()) throw std::runtime_error("tagfile: bad string reference");
        return strings[size_t(-n)];
    }
    std::vector<const TMember*> members(int ci) {
        std::vector<int> chain;
        for (int c = ci; c > 0 && c < int(classes.size()); c = classes[size_t(c)].parent) chain.push_back(c);
        std::vector<const TMember*> out;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it)
            for (const auto& m : classes[size_t(*it)].members) out.push_back(&m);
        return out;
    }
    int classIndex(const std::string& name) {
        for (size_t i = 1; i < classes.size(); ++i)
            if (classes[i].name == name) return int(i);
        return 0;
    }
    std::vector<bool> bits(size_t n) {
        std::vector<bool> v(n);
        for (size_t i = 0; i < n; i += 8) {
            const uint8_t c = byte();
            for (size_t k = 0; k < 8 && i + k < n; ++k) v[i + k] = (c >> k) & 1;
        }
        return v;
    }
    static int vecWidth(int base) { return base == 3 ? 1 : base == 4 ? 4 : base == 5 ? 8 : base == 6 ? 12 : base == 7 ? 16 : 0; }
    Value value(const TMember& m) {
        const int base = m.type & 0xF;
        if (m.type & 0x10) return arrayOf(base, m.cls, size_t(vint()));
        if (m.type & 0x20) return arrayOf(base, m.cls, size_t(m.tuple));
        Value v;
        switch (base) {
            case 1: v.k = Value::Int, v.i = byte(); break;
            case 2: v.k = Value::Int, v.i = vint(); break;
            case 3: case 4: case 5: case 6: case 7:
                v.k = Value::Real;
                for (int i = 0; i < vecWidth(base); ++i) v.f.push_back(real());
                break;
            case 8: v.k = Value::Ref, v.i = objectRef(); break;
            case 9: v.k = Value::Struct, v.st = std::make_shared<Object>(body(classIndex(m.cls))); break;
            case 10: v.k = Value::Str, v.s = str(); break;
            default: throw std::runtime_error("tagfile: unknown member type " + std::to_string(m.type));
        }
        return v;
    }
    // arrays of ints: a width marker first (version 3: the number of bytes per value as an int: 1/2/4, or 0/8 for
    // varints); see the probe in readInts below
    Value arrayOf(int base, const std::string& cls, size_t n) {
        Value v;
        switch (base) {
            case 1:
                v.k = Value::Bytes_;
                if (o + n > b.size()) throw std::runtime_error("tagfile: truncated");
                v.bytes.assign(b.begin() + long(o), b.begin() + long(o + n));
                o += n;
                break;
            case 2: v.k = Value::Ints, v.ints = readInts(n); break;
            case 3:
                v.k = Value::Reals, v.width = 1;
                for (size_t i = 0; i < n; ++i) v.f.push_back(real());
                break;
            case 4: case 5: case 6: case 7: {
                // a marker first: the floats stored per item (the rest are zero)
                v.k = Value::Reals, v.width = uint32_t(vecWidth(base));
                if (!n) break;
                const int64_t used = base == 4 ? vint() : int64_t(v.width);  // only vec4 arrays carry it
                if (used < 0 || used > int64_t(v.width)) throw std::runtime_error("tagfile: bad vector array marker");
                for (size_t i = 0; i < n; ++i)
                    for (uint32_t k = 0; k < v.width; ++k) v.f.push_back(int64_t(k) < used ? real() : 0.f);
                break;
            }
            case 8:
                v.k = Value::Array;
                for (size_t i = 0; i < n; ++i) {
                    Value r;
                    r.k = Value::Ref, r.i = objectRef();
                    v.a.push_back(std::move(r));
                }
                break;
            case 9: {
                v.k = Value::Array;
                const int ci = classIndex(cls);
                const auto ms = members(ci);
                std::vector<Object> items(n);
                for (auto& it : items) it.cls = cls;
                if (n) {
                    const auto present = bits(ms.size());
                    for (size_t k = 0; k < ms.size(); ++k) {
                        if (!present[k]) continue;
                        const TMember& m = *ms[k];
                        Value col;
                        if (m.type & 0x10) {  // array members of struct arrays: one array per item
                            for (size_t i = 0; i < n; ++i) items[i].m.emplace_back(m.name, arrayOf(m.type & 0xF, m.cls, size_t(vint())));
                            continue;
                        }
                        if (m.type & 0x20) {
                            for (size_t i = 0; i < n; ++i) items[i].m.emplace_back(m.name, arrayOf(m.type & 0xF, m.cls, size_t(m.tuple)));
                            continue;
                        }
                        col = arrayOf(m.type & 0xF, m.cls, n);
                        for (size_t i = 0; i < n; ++i) items[i].m.emplace_back(m.name, element(col, i, m.type & 0xF));
                    }
                }
                for (auto& it : items) {
                    Value s;
                    s.k = Value::Struct, s.st = std::make_shared<Object>(std::move(it));
                    v.a.push_back(std::move(s));
                }
                break;
            }
            case 10:
                v.k = Value::Array;
                for (size_t i = 0; i < n; ++i) {
                    Value s;
                    s.k = Value::Str, s.s = str();
                    v.a.push_back(std::move(s));
                }
                break;
            default: throw std::runtime_error("tagfile: unknown array type " + std::to_string(base));
        }
        return v;
    }
    static Value element(const Value& col, size_t i, int base) {
        Value v;
        switch (col.k) {
            case Value::Bytes_: v.k = Value::Int, v.i = col.bytes[i]; break;
            case Value::Ints: v.k = Value::Int, v.i = col.ints[i]; break;
            case Value::Reals:
                v.k = Value::Real;
                v.f.assign(col.f.begin() + long(i * col.width), col.f.begin() + long((i + 1) * col.width));
                break;
            case Value::Array: v = col.a[i]; break;
            default: break;
        }
        (void)base;
        return v;
    }
    std::vector<int64_t> readInts(size_t n) {
        std::vector<int64_t> v(n);
        if (!n) return v;
        const int64_t w = vint();  // version 3: a marker before the values
        for (auto& x : v) x = vint();
        return v;
    }
    Object body(int ci) {
        Object obj;
        if (ci <= 0 || ci >= int(classes.size())) throw std::runtime_error("tagfile: bad class index");
        obj.cls = classes[size_t(ci)].name;
        const auto ms = members(ci);
        const auto present = bits(ms.size());
        for (size_t k = 0; k < ms.size(); ++k)
            if (present[k]) obj.m.emplace_back(ms[k]->name, value(*ms[k]));
        return obj;
    }
    // object references are ids: 0 null, k = the k-th top-level object (resolved after reading: forward
    // references are normal)
    int objectRef() { return int(vint()); }
    void topObject(int64_t tag) {
        if (tag != 3 && tag != 4) throw std::runtime_error("tagfile: unexpected tag " + std::to_string(tag) + " at " + std::to_string(o));
        Object ob = body(int(vint()));
        ids.push_back(int(doc.objects.size()));
        doc.objects.push_back(std::move(ob));
    }
    std::vector<int> ids{-1};  // id -> object index
    void resolve(Value& v) {
        if (v.k == Value::Ref) v.i = v.i > 0 && size_t(v.i) < ids.size() ? ids[size_t(v.i)] : -1;
        if (v.k == Value::Struct && v.st)
            for (auto& [k, x] : v.st->m) resolve(x);
        for (auto& x : v.a) resolve(x);
    }
    void metadata() {
        TClass c;
        c.name = str();
        c.version = int(vint());
        c.parent = int(vint());
        const int64_t n = vint();
        if (n < 0 || n > 4096) throw std::runtime_error("tagfile: bad member count");
        for (int64_t i = 0; i < n; ++i) {
            TMember m;
            m.name = str();
            m.type = int(vint());
            if (m.type & 0x20) m.tuple = int(vint());
            if ((m.type & 0xF) == 8 || (m.type & 0xF) == 9) m.cls = str();
            c.members.push_back(std::move(m));
        }
        classes.push_back(std::move(c));
    }
    void run() {
        for (;;) {
            const int64_t tag = vint();
            if (tag == 1) version = int(vint());
            else if (tag == 2) metadata();
            else if (tag == 7) break;
            else topObject(tag);
            if (o >= b.size()) break;
        }
        for (auto& ob : doc.objects)
            for (auto& [k, v] : ob.m) resolve(v);
        if (!doc.objects.empty()) doc.root = 0;
    }
};

inline Doc readTagfile(const Bytes& b) {
    Doc d;
    d.format = "tagfile";
    TagReader r{b, 8, d};
    r.run();
    d.version = "tagfile v" + std::to_string(r.version);
    return d;
}

inline Doc read(const Bytes& b) {
    if (isTagfile(b.data(), b.size())) return readTagfile(b);
    return readPackfile(b);
}

// ---------------------------------------------------------------- generic text dump
inline void dumpValue(std::ostream& out, const Doc& d, const Value& v, int depth, size_t maxItems);
inline void dumpObject(std::ostream& out, const Doc& d, const Object& o, int depth, size_t maxItems) {
    const std::string ind(size_t(depth) * 2, ' ');
    for (const auto& [k, v] : o.m) {
        out << ind << k << " = ";
        dumpValue(out, d, v, depth, maxItems);
        out << "\n";
    }
}
inline std::string fmtFloat(float f) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.9g", double(f));
    return buf;
}
inline void dumpValue(std::ostream& out, const Doc& d, const Value& v, int depth, size_t maxItems) {
    switch (v.k) {
        case Value::Null: out << "null"; break;
        case Value::Int: out << v.i; break;
        case Value::Real:
            if (v.f.size() == 1) out << fmtFloat(v.f[0]);
            else {
                out << "(";
                for (size_t i = 0; i < v.f.size(); ++i) out << (i ? " " : "") << fmtFloat(v.f[i]);
                out << ")";
            }
            break;
        case Value::Str: out << '"' << v.s << '"'; break;
        case Value::Ref:
            if (v.i < 0) out << "null";
            else out << "#" << v.i << " " << d.objects[size_t(v.i)].cls;
            break;
        case Value::Struct:
            out << "{ " << (v.st ? v.st->cls : "") << "\n";
            if (v.st) dumpObject(out, d, *v.st, depth + 1, maxItems);
            out << std::string(size_t(depth) * 2, ' ') << "}";
            break;
        case Value::Bytes_: {
            out << "bytes[" << v.bytes.size() << "]";
            for (size_t i = 0; i < std::min(v.bytes.size(), maxItems); ++i) out << (i ? " " : " ") << int(v.bytes[i]);
            if (v.bytes.size() > maxItems) out << " ...";
            break;
        }
        case Value::Ints:
            out << "ints[" << v.ints.size() << "]";
            for (size_t i = 0; i < std::min(v.ints.size(), maxItems); ++i) out << " " << v.ints[i];
            if (v.ints.size() > maxItems) out << " ...";
            break;
        case Value::Reals: {
            const size_t n = v.size();
            out << "reals[" << n << "x" << v.width << "]";
            for (size_t i = 0; i < std::min(n, maxItems); ++i) {
                out << " (";
                for (uint32_t k = 0; k < v.width; ++k) out << (k ? " " : "") << fmtFloat(v.f[i * v.width + k]);
                out << ")";
            }
            if (n > maxItems) out << " ...";
            break;
        }
        case Value::Array:
            out << "[" << v.a.size() << "]";
            for (size_t i = 0; i < std::min(v.a.size(), maxItems); ++i) {
                out << "\n" << std::string(size_t(depth + 1) * 2, ' ') << "[" << i << "] ";
                dumpValue(out, d, v.a[i], depth + 1, maxItems);
            }
            if (v.a.size() > maxItems) out << "\n" << std::string(size_t(depth + 1) * 2, ' ') << "...";
            break;
    }
}
inline std::string dumpDoc(const Doc& d, size_t maxItems = 16) {
    std::ostringstream out;
    out << d.format << " " << d.version << (d.bigEndian ? " big-endian" : " little-endian") << ", " << d.objects.size()
        << " objects, root #" << d.root << "\n";
    for (const auto& u : d.unknownClasses) out << "unknown class " << u << "\n";
    for (size_t i = 0; i < d.objects.size(); ++i) {
        out << "#" << i << " " << d.objects[i].cls << "\n";
        dumpObject(out, d, d.objects[i], 1, maxItems);
    }
    return out.str();
}

}  // namespace hp::hk
