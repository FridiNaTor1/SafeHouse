#pragma once

#include "edge_geometry.h"

namespace hp {

struct CookedChunk;

struct SubMesh {
    MeshHeader header;
    const CookedChunk* mvtx = nullptr;
    const CookedChunk* midx = nullptr;
    const CookedChunk* medg = nullptr;
    const CookedChunk* vinf = nullptr;
    const CookedChunk* mpal = nullptr;
    std::optional<EdgeGeometry> edge;  // Parsed only for inline, raw MEDG.
};

struct MeshItem {
    MeshItemHeader header;
    std::vector<SubMesh> subMeshes;
    // OUTL follows submesh order, including when a submesh cannot be decoded.
    std::vector<const CookedChunk*> outlines;

    // Chunk references borrow from mesh. The caller owns the backing bytes and tree.
    static std::optional<MeshItem> parse(std::span<const uint8_t> raw, const CookedChunk& mesh);
};

std::vector<uint16_t> readMeshPalette(std::span<const uint8_t> bytes);

}  // namespace hp
