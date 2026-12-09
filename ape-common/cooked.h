#pragma once

#include "bytes.h"

#include <cstring>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace hp {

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
    // Empty for external leaves or invalid inline ranges.
    std::span<const uint8_t> inlinePayload(std::span<const uint8_t> raw) const;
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
    // The view borrows from raw or, for an external leaf, from storage.
    std::span<const uint8_t> payloadView(const CookedChunk& chunk, Bytes& storage) const;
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
    static Cooked parse(Bytes b);
    // resources from the tree (parse does it; a level read from the install on request)
    void collectResources();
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

std::string cookedTree(const Cooked& c);

}  // namespace hp
