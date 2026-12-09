#include "xmbl.h"

#include <cstring>
#include <utility>

#include "bytes.h"

namespace ape {

// ---------------------------------------------------------------- XmblDocument
uint32_t XmblDocument::U32(uint32_t off) const {
    if (size_t(off) > m_data.size() || m_data.size() - off < 4) return 0;
    return hp::le32(At(off));
}
uint16_t XmblDocument::U16(uint32_t off) const {
    if (size_t(off) > m_data.size() || m_data.size() - off < 2) return 0;
    return hp::le16(At(off));
}

bool XmblDocument::LoadFromBytes(std::vector<uint8_t> data) {
    if (data.size() < 0x18 || std::memcmp(data.data(), "XMBL", 4) != 0) {
        m_data.clear();
        return false;
    }
    m_data = std::move(data);
    return true;
}

uint32_t XmblDocument::RootCount() const { return m_data.empty() ? 0 : U16(0x10); }
XmbNode XmblDocument::Root(uint32_t i) const { return i < RootCount() ? XmbNode(this, U32(0x14 + 4 * i)) : XmbNode(); }
XmbNode XmblDocument::FindRoot(uint32_t nameHash) const {
    for (uint32_t i = 0; i < RootCount(); ++i)
        if (Root(i).NameHash() == nameHash) return Root(i);
    return {};
}

// ---------------------------------------------------------------- XmbNode
// node: +0 name hash, +4 text, +8 parent, +0xC u16 children, +0xE u16 attributes, +0x10 child table, +0x14 attribute
// table, +0x18 the attributes' 4-bit types (8 per word)
uint32_t XmbNode::NameHash() const { return *this ? m_doc->U32(m_off) : 0; }
const char* XmbNode::Text() const {
    const uint32_t t = *this ? m_doc->U32(m_off + 4) : 0;
    return t ? reinterpret_cast<const char*>(m_doc->At(t)) : nullptr;
}
XmbNode XmbNode::Parent() const {
    const uint32_t p = *this ? m_doc->U32(m_off + 8) : 0;
    return p ? XmbNode(m_doc, p) : XmbNode();
}
uint32_t XmbNode::ChildCount() const { return *this ? m_doc->U16(m_off + 0xC) : 0; }
XmbNode XmbNode::Child(uint32_t i) const {
    if (i >= ChildCount()) return {};
    return XmbNode(m_doc, m_doc->U32(m_doc->U32(m_off + 0x10) + 4 * i));
}
XmbNode XmbNode::FirstChild() const { return Child(0); }
XmbNode XmbNode::FirstChild(uint32_t nameHash) const {
    for (uint32_t i = 0, n = ChildCount(); i < n; ++i)
        if (Child(i).NameHash() == nameHash) return Child(i);
    return {};
}
XmbNode XmbNode::NextSibling() const {
    if (!*this) return {};
    const XmbNode parent = Parent();
    if (!parent) {   // a root: the document's root table
        for (uint32_t i = 0; i + 1 < m_doc->RootCount(); ++i)
            if (m_doc->Root(i).m_off == m_off) return m_doc->Root(i + 1);
        return {};
    }
    for (uint32_t i = 0, n = parent.ChildCount(); i + 1 < n; ++i)
        if (parent.Child(i).m_off == m_off) return parent.Child(i + 1);
    return {};
}
XmbNode XmbNode::NextSibling(uint32_t nameHash) const {
    for (XmbNode n = NextSibling(); n; n = n.NextSibling())
        if (n.NameHash() == nameHash) return n;
    return {};
}

uint32_t XmbNode::AttrCount() const { return *this ? m_doc->U16(m_off + 0xE) : 0; }
bool XmbNode::Attr(uint32_t i, uint32_t* hash, XmbType* type, const uint8_t** value) const {
    if (i >= AttrCount()) return false;
    const uint32_t table = m_doc->U32(m_off + 0x14);
    if (hash) *hash = m_doc->U32(table + 8 * i);
    if (type) *type = XmbType((m_doc->U32(m_off + 0x18 + 4 * (i / 8)) >> (4 * (i % 8))) & 15);
    if (value) *value = m_doc->At(m_doc->U32(table + 8 * i + 4));
    return true;
}
bool XmbNode::Find(uint32_t hash, XmbType* type, const uint8_t** value) const {
    if (!*this) return false;
    // the original's binary search over the sorted (hash, value) pairs
    const uint32_t table = m_doc->U32(m_off + 0x14);
    int lo = 0, hi = int(AttrCount()) - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) >> 1;
        const uint32_t h = m_doc->U32(table + 8 * uint32_t(mid));
        if (hash < h) hi = mid - 1;
        else if (hash > h) lo = mid + 1;
        else return Attr(uint32_t(mid), nullptr, type, value);
    }
    return false;
}

namespace {
float rdf(const uint8_t* p) {
    const uint32_t u = hp::le32(p);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
} // namespace

int XmbNode::GetU32(uint32_t hash, uint32_t* out, uint32_t def) const {
    XmbType t;
    const uint8_t* v;
    *out = def;
    if (!Find(hash, &t, &v)) return 1;
    if (t == XmbType::String || t == XmbType::Int) return *out = hp::le32(v), 0;   // a string gives its stored hash
    if (uint8_t(t) == 6) return *out = hp::le32(v), 0;   // Type 6 has the same scalar representation.
    return 2;
}
int XmbNode::GetInt(uint32_t hash, int32_t* out, int32_t def) const {
    XmbType t;
    const uint8_t* v;
    *out = def;
    if (!Find(hash, &t, &v)) return 1;
    if (t == XmbType::Int) return *out = int32_t(hp::le32(v)), 0;
    if (t == XmbType::Float) return *out = int32_t(rdf(v)), 0;
    return 2;
}
int XmbNode::GetFloat(uint32_t hash, float* out, float def) const {
    XmbType t;
    const uint8_t* v;
    *out = def;
    if (!Find(hash, &t, &v)) return 1;
    if (t == XmbType::Float) return *out = rdf(v), 0;
    if (t == XmbType::Int) return *out = float(int32_t(hp::le32(v))), 0;
    return 2;
}
int XmbNode::GetBool(uint32_t hash, bool* out, bool def) const {
    XmbType t;
    const uint8_t* v;
    *out = def;
    if (!Find(hash, &t, &v)) return 1;
    if (t == XmbType::Int) return *out = hp::le32(v) != 0, 0;
    return 2;
}
int XmbNode::GetVec2(uint32_t hash, float out[2], const float def[2]) const {
    XmbType t;
    const uint8_t* v;
    out[0] = def[0], out[1] = def[1];
    if (!Find(hash, &t, &v)) return 1;
    if (t != XmbType::Vec2) return 2;
    out[0] = rdf(v), out[1] = rdf(v + 4);
    return 0;
}
int XmbNode::GetVec3(uint32_t hash, float out[3], const float def[3]) const {
    XmbType t;
    const uint8_t* v;
    out[0] = def[0], out[1] = def[1], out[2] = def[2];
    if (!Find(hash, &t, &v)) return 1;
    if (t != XmbType::Vec3) return 2;
    out[0] = rdf(v), out[1] = rdf(v + 4), out[2] = rdf(v + 8);
    return 0;
}
int XmbNode::GetColour(uint32_t hash, uint8_t out[4], const uint8_t def[4]) const {
    XmbType t;
    const uint8_t* v;
    std::memcpy(out, def, 4);
    if (!Find(hash, &t, &v)) return 1;
    if (t != XmbType::Colour) return 2;
    const uint32_t c = hp::le32(v);   // 0xRRGGBBAA, little-endian in XMBL; the PS3 read the bytes R, G, B, A
    out[0] = uint8_t(c >> 24), out[1] = uint8_t(c >> 16), out[2] = uint8_t(c >> 8), out[3] = uint8_t(c);
    return 0;
}
const char* XmbNode::GetString(uint32_t hash) const {
    XmbType t;
    const uint8_t* v;
    if (!Find(hash, &t, &v) || t != XmbType::String) return nullptr;
    return reinterpret_cast<const char*>(v + 4);   // after the string's u32 hash
}

} // namespace ape
