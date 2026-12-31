#include "install_cooked.h"

#include "havok_ps3_2011.h"
#include "xmb.h"

#include <cstring>
#include <functional>
#include <stdexcept>

namespace ape {

namespace {
bool externalCodec(BlobCodec k) {
    return k == BlobCodec::Gtf || k == BlobCodec::Vtx || k == BlobCodec::Idx || k == BlobCodec::Edge;
}
}  // namespace

hp::Cooked NativeCooked(const CookedTree& tree) {
    hp::Cooked c;
    // (raw's size first: the leaves it keeps)
    size_t total = 0;
    for (size_t i = 0; i < tree.NodeCount(); ++i) {
        total += 8;
        if (tree.Node(i).blob == 0xFFFFFFFF) continue;
        if (!externalCodec(tree.LeafCodec(i))) total += size_t(tree.LeafPackedSize(i));   // (a hint: compressed blobs grow)
    }
    c.raw.reserve(total + 1024);
    std::vector<uint8_t>& out = c.raw;
    size_t i = 0;
    auto put32 = [&](size_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) out[at + size_t(k)] = uint8_t(v >> (8 * k));
    };
    std::function<hp::CookedChunk()> node = [&]() -> hp::CookedChunk {
        if (i >= tree.NodeCount()) throw std::runtime_error("Damaged cooked tree in the install");
        const size_t me = i++;
        const CookedNode& n = tree.Node(me);
        hp::CookedChunk ch;
        std::memcpy(ch.tag, n.tag, 4);
        ch.offset = uint32_t(out.size());
        ch.node = uint32_t(me);
        out.insert(out.end(), n.tag, n.tag + 4);
        out.resize(out.size() + 4);
        if (n.blob != 0xFFFFFFFF) {
            const BlobCodec k = tree.LeafCodec(me);
            ch.codec = uint16_t(k);
            if (externalCodec(k)) {
                ch.external = true;   // (read when uploaded)
                ch.size = uint32_t(4 + tree.LeafStoredSize(me));
                put32(ch.offset + 4, 4);
                return ch;
            }
            hp::Bytes b = tree.LeafData(me);
            if (k == BlobCodec::Xmb) b = hp::XmbDoc::toBigEndian(b), ch.codec = 0;
            else if (k == BlobCodec::Hkx) {
                auto be = hp::hk::packfileSwapped(b, hp::hk::ps3Havok2011Layout());
                if (!be) throw std::runtime_error("Damaged little-endian Havok packfile in the install");
                b = std::move(*be), ch.codec = 0;
            }
            out.insert(out.end(), b.begin(), b.end());
        } else {
            ch.container = true;
            ch.children.reserve(n.children);
            for (uint32_t k = 0; k < n.children; ++k) ch.children.push_back(node());
        }
        ch.size = uint32_t(out.size() - ch.offset - 4);
        put32(ch.offset + 4, ch.size);
        return ch;
    };
    if (tree.NodeCount()) c.roots.push_back(node());
    if (c.roots.empty() || std::memcmp(c.roots[0].tag, "FORM", 4) != 0) throw std::runtime_error("Not a cooked level (no FORM)");
    return c;
}

}  // namespace ape
