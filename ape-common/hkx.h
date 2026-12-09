#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "bytes.h"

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

// The caller supplies the reflected layout for the PS3 build being read.
class ClassLayout {
public:
    // The class and member tables must outlive this layout.
    ClassLayout(std::span<const ClassDef> classes, std::span<const MemberDef> members);
    const ClassDef* findClass(std::string_view name) const;
    std::vector<const MemberDef*> allMembers(const ClassDef* cls) const;
    bool isA(std::string_view cls, std::string_view base) const;

private:
    std::span<const MemberDef> members_;
    std::unordered_map<std::string_view, const ClassDef*> classes_;
};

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
    std::vector<const Object*> named(std::string_view base, const ClassLayout& layout) const {
        std::vector<const Object*> out;
        if (root < 0) return out;
        const Value* nv = objects[size_t(root)].get("namedVariants");
        if (!nv) return out;
        for (const auto& e : nv->a)
            if (e.st)
                if (const Object* o = obj(e.st->get("variant")); o && layout.isA(o->cls, base)) out.push_back(o);
        return out;
    }
    std::vector<const Object*> all(std::string_view base, const ClassLayout& layout) const {
        std::vector<const Object*> out;
        for (const auto& o : objects)
            if (layout.isA(o.cls, base)) out.push_back(&o);
        return out;
    }
};

inline bool isPackfile(const uint8_t* d, size_t n) { return n >= 0x40 && be32(d) == 0x57E0E057 && be32(d + 4) == 0x10C0C010; }
inline bool isTagfile(const uint8_t* d, size_t n) { return n >= 8 && le32(d) == 0xCAB00D1E && le32(d + 4) == 0xD011FACE; }
inline bool isHkx(const uint8_t* d, size_t n) { return isPackfile(d, n) || isTagfile(d, n); }
inline bool isBigEndianPackfile(const uint8_t* d, size_t n) { return isPackfile(d, n) && d[0x11] == 0; }

Doc readTagfile(const Bytes& b);
Doc read(const Bytes& b, const ClassLayout& layout);
std::optional<Bytes> packfileSwapped(const Bytes& in, const ClassLayout& layout);
std::string fmtFloat(float f);
std::string dumpDoc(const Doc& d, size_t maxItems = 16);

}  // namespace hp::hk
