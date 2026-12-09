// agl <-> the engine (ape-common/hackpack-engine/ape): a level the engine loaded (ApeLevel: its packs' chunk trees over the
// install) as the cooked bytes the render layer reads. Part of the engine layer (ape-common/hackpack-engine,
// engine.cmake: agl/*.cpp), since it needs the engine's file layer.
#include "agl/agl_internal.h"
#include "agl/bentley_agl.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "ape/apefs.h"
#include "../../install_cooked.h"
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

// The level as the render layer reads it from the install: ape-common/install_cooked.h NativeCooked (shared).
std::unique_ptr<Level> LoadLevel(const ape::ApeLevel& level, const LoadOptions& options, std::string* error) {
    if (level.packs.empty() || !level.packs.front()) {
        if (error) *error = "the level has no pack";
        return nullptr;
    }
    const ape::CookedTree& tree = *level.packs.front();
    const auto t0 = std::chrono::steady_clock::now();
    hp::Cooked cooked;
    try {
        cooked = ape::NativeCooked(tree);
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
