#pragma once
// The game's XMB runtime (Ape's binary XML: EBOOT 0x3c2c98-0x3c50fc) on our little-endian XMBL (the installer's form
// of every .xmb; layout: Bentley-Release/notes/FORMATS.md "XMB"). The getters keep the original's conversions and
// return codes, which callers test:
//   0 the attribute was found and read, 1 not found (the default was used), 2 found with a type the getter does not
//   read (the default was used).
// The original hands out cursors from a ring of 4 per root inside the document (+0xb0 / +0xc0); here a node is a small
// value (document + node offset), which is what those cursors hold.
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "ape.h"
#include "apefs.h"

namespace ape {

enum class XmbType : uint8_t { String = 0, Int = 1, Float = 2, Vec2 = 3, Vec3 = 4, Colour = 5 };

class XmbDoc;

class XmbNode {
public:
    XmbNode() = default;
    XmbNode(const XmbDoc* doc, uint32_t offset) : m_doc(doc), m_off(offset) {}
    explicit operator bool() const { return m_doc && m_off; }
    uint32_t Offset() const { return m_off; }

    uint32_t NameHash() const;
    const char* Text() const;   // the node's text, or nullptr
    XmbNode Parent() const;

    // children / siblings (0x3c2b68 first child, 0x3c2c98 first child named, 0x3c2f40 next sibling, 0x3c2e3c next
    // sibling named; the "named" forms compare Xmb_HashName)
    uint32_t ChildCount() const;
    XmbNode Child(uint32_t i) const;
    XmbNode FirstChild() const;
    XmbNode FirstChild(uint32_t nameHash) const;                         // XmbNode_FindChildB 0x3c3488
    XmbNode FirstChild(std::string_view name) const { return FirstChild(HashName(name)); }   // 0x3c3538 / 0x3c2dfc
    XmbNode NextSibling() const;
    XmbNode NextSibling(uint32_t nameHash) const;                        // XmbNode_FindChild 0x3c3194 (the next "var")
    XmbNode NextSibling(std::string_view name) const { return NextSibling(HashName(name)); }

    // attributes, by name hash (the game hashes names at compile time)
    uint32_t AttrCount() const;
    bool Attr(uint32_t i, uint32_t* hash, XmbType* type, const uint8_t** value) const;
    bool Find(uint32_t hash, XmbType* type, const uint8_t** value) const;   // binary search (sorted by hash)
    int GetU32(uint32_t hash, uint32_t* out, uint32_t def) const;     // 0x3c4318: string -> its hash, int, (6)
    int GetInt(uint32_t hash, int32_t* out, int32_t def) const;       // 0x3c3b88: int, float truncated
    int GetFloat(uint32_t hash, float* out, float def) const;         // 0x3c3cec: float, int converted
    int GetBool(uint32_t hash, bool* out, bool def) const;            // 0x3c3a38: int != 0
    int GetVec2(uint32_t hash, float out[2], const float def[2]) const;   // 0x3c3e68
    int GetVec3(uint32_t hash, float out[3], const float def[3]) const;   // 0x3c3fd8
    int GetColour(uint32_t hash, uint8_t out[4], const uint8_t def[4]) const;   // 0x3c4168 (R, G, B, A)
    const char* GetString(uint32_t hash) const;                         // 0x3c3700 / 0x3c37f4: nullptr if not a string
    const char* GetString(std::string_view name) const { return GetString(HashName(name)); }

private:
    const XmbDoc* m_doc = nullptr;
    uint32_t m_off = 0;
};

// one loaded document (the original's XmbDoc: 0x8c0 bytes on the stack of its callers, destroyed by 0x3c4b8c)
class XmbDoc {
public:
    XmbDoc() = default;
    explicit XmbDoc(std::string_view path) : m_path(path) {}   // FUN_003c4a54: remembers the path
    // Xmb_Load 0x3c50fc: replaces the extension with .xmb and reads the file; false if missing / not XMB
    bool Load();
    bool LoadFromBytes(Bytes data);   // Xmb_LoadFromStream 0x3c4eb8
    const std::string& Path() const { return m_path; }

    uint32_t RootCount() const;
    XmbNode Root(uint32_t i = 0) const;
    // a root's first child named (the callers' FindChildB on the document: "Tuning", "AssetBuilderConfig")
    XmbNode FindRoot(uint32_t nameHash) const;
    XmbNode FindRoot(std::string_view name) const { return FindRoot(HashName(name)); }

    const uint8_t* At(uint32_t off) const { return m_data.data() + off; }
    uint32_t U32(uint32_t off) const;
    uint16_t U16(uint32_t off) const;
    size_t Size() const { return m_data.size(); }

private:
    std::string m_path;
    Bytes m_data;
};

} // namespace ape
