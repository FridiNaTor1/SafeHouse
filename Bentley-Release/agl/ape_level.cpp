// agl <-> the engine (Bentley-Release/ape): a level the engine loaded (ApeLevel: its packs' chunk trees over the
// install) as the cooked bytes the render layer reads. Built into the Bentley-Release executable with the engine
// (Bentley-Release/CMakeLists.txt: agl/ape_*.cpp), since it needs the engine's file layer.
#include "agl/agl_internal.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "ape/apefs.h"
#include "ape/leveldef.h"
#include "hackpack/hp_install.h"

namespace agl {

// Every leaf in its original form, except our native Havok tables (codec 7: HKAD / HKSD / HVKD): those stay as stored
// (the world's AnimLib reads them in place), with their chunk's size field and their containers' grown to match.
std::vector<uint8_t> CookedBytes(const ape::CookedTree& tree) {
    std::vector<uint8_t> out;
    size_t i = 0;
    std::function<int64_t()> node = [&]() -> int64_t {   // returns how much the chunk grew against the original
        const size_t me = i++;
        const ape::CookedNode& n = tree.Node(me);
        out.insert(out.end(), n.tag, n.tag + 4);
        const size_t sizeAt = out.size();
        for (int k = 0; k < 4; ++k) out.push_back(uint8_t(n.size >> (8 * k)));
        int64_t grew = 0;
        if (n.blob != 0xFFFFFFFF) {
            const ape::BlobCodec c = tree.LeafCodec(me);
            hp::Bytes b = tree.LeafData(me);
            if (c != ape::BlobCodec::Hkn) b = hp::decode(hp::Codec(uint16_t(c)), b);
            else grew = int64_t(b.size()) - (int64_t(n.size) - 4);
            out.insert(out.end(), b.begin(), b.end());
        } else {
            for (uint32_t c = 0; c < n.children; ++c) grew += node();
        }
        if (grew) {
            const uint32_t size = uint32_t(int64_t(n.size) + grew);
            for (int k = 0; k < 4; ++k) out[sizeAt + size_t(k)] = uint8_t(size >> (8 * k));
        }
        return grew;
    };
    if (tree.NodeCount()) node();
    return out;
}

// The level as the render layer reads it from the install (notes/FORMATS.md "Native render data"): the chunk tree
// from the install's index (no scan of the bytes), every leaf in its stored form (HTEX, HVTX, HIDX, HEDG, HKN1; the
// XMB / codec-6 leaves decoded as before), and the textures' and mesh buffers' payloads left out of raw: agl reads
// them with Cooked::fetch while it uploads them, so the level keeps only what the scene and the world read.
hp::Cooked NativeCooked(const ape::CookedTree& tree) {
    hp::Cooked c;
    // (raw's size first: the leaves it keeps)
    size_t total = 0;
    for (size_t i = 0; i < tree.NodeCount(); ++i) {
        total += 8;
        if (tree.Node(i).blob == 0xFFFFFFFF) continue;
        const ape::BlobCodec k = tree.LeafCodec(i);
        if (k != ape::BlobCodec::Gtf && k != ape::BlobCodec::Vtx && k != ape::BlobCodec::Idx && k != ape::BlobCodec::Edge) total += size_t(tree.LeafStoredSize(i));
    }
    c.raw.reserve(total + 1024);
    std::vector<uint8_t>& out = c.raw;
    size_t i = 0;
    auto put32 = [&](size_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) out[at + size_t(k)] = uint8_t(v >> (8 * k));
    };
    std::function<hp::CookedChunk()> node = [&]() -> hp::CookedChunk {
        const size_t me = i++;
        const ape::CookedNode& n = tree.Node(me);
        hp::CookedChunk ch;
        std::memcpy(ch.tag, n.tag, 4);
        ch.offset = uint32_t(out.size());
        ch.node = uint32_t(me);
        out.insert(out.end(), n.tag, n.tag + 4);
        out.resize(out.size() + 4);
        if (n.blob != 0xFFFFFFFF) {
            const ape::BlobCodec k = tree.LeafCodec(me);
            ch.codec = uint16_t(k);
            if (k == ape::BlobCodec::Gtf || k == ape::BlobCodec::Vtx || k == ape::BlobCodec::Idx || k == ape::BlobCodec::Edge) {
                ch.external = true;   // (read when uploaded)
                ch.size = uint32_t(4 + tree.LeafStoredSize(me));
                put32(ch.offset + 4, 4);
                return ch;
            }
            hp::Bytes b = tree.LeafData(me);
            if (k == ape::BlobCodec::Xmb || k == ape::BlobCodec::Hkx) b = hp::decode(hp::Codec(uint16_t(k)), b), ch.codec = 0;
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

std::unique_ptr<Level> LoadLevel(const ape::ApeLevel& level, const LoadOptions& options, std::string* error) {
    if (level.packs.empty() || !level.packs.front()) {
        if (error) *error = "the level has no pack";
        return nullptr;
    }
    const ape::CookedTree& tree = *level.packs.front();
    const auto t0 = std::chrono::steady_clock::now();
    hp::Cooked cooked;
    try {
        cooked = NativeCooked(tree);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return nullptr;
    }
    // (Level::fromTable; none: the chunk walk. BENTLEY_SCENE_WALK=1: the walk anyway, developers' comparisons)
    if (!std::getenv("BENTLEY_SCENE_WALK")) cooked.sceneTable = tree.SceneTable();
    const double readMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    cooked.fetch = [&tree](const hp::CookedChunk& c) {
        const auto f0 = std::chrono::steady_clock::now();
        hp::Bytes b = tree.LeafData(c.node);
        MutableLoadStats().fetchMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - f0).count();
        return b;
    };
    auto L = LoadCooked(std::move(cooked), options, error);
    MutableLoadStats().readMs = readMs, MutableLoadStats().totalMs += readMs;
    return L;
}

}  // namespace agl
