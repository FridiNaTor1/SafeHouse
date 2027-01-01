#pragma once

#include "mesh.h"

namespace hp {

// ---------------------------------------------------------------- MEDG: PlayStation Edge geometry
// u32 segment count, then per segment a 56-byte header (u16/u32 little-endian; the Edge PPU config the job is built
// from) + the 16-byte big-endian EdgeGeomSpuConfigInfo, then the data: compressed indexes | stream 0 (input format 0:
// float XYZ, or format 7: packed x11y11z10n XYZ) | stream 1 (unit vectors: normal [tangent binormal]) | skin (weight, local
// matrix) x 4 per vertex, in two DMA parts | RSX-only vertexes (colour + texcoords as the MHDR declares them).
struct EdgeSegment {
    // little-endian header
    uint16_t indexesSizes[2]{}, spuVertexesSizes[3]{}, spuVertexes2Sizes[3]{}, skinMatricesByteOffsets[2]{}, skinMatricesSizes[2]{},
        skinIndexesAndWeightsSizes[2]{};
    uint32_t rsxOnlyVertexesSize = 0, ioBufferSize = 0, scratchSize = 0;
    // EdgeGeomSpuConfigInfo (big-endian)
    uint8_t flagsAndUniformTableCount = 0, commandBufferHoleSize = 0, inputVertexFormatId = 0, secondaryInputVertexFormatId = 0,
            outputVertexFormatId = 0, vertexDeltaFormatId = 0, indexesFlavorAndSkinningFlavor = 0, skinningMatrixFormat = 0;
    uint16_t numVertexes = 0, numIndexes = 0;
    uint32_t indexesOffset = 0;
    // where each part is in the MEDG payload
    uint32_t headerAt = 0, indexesAt = 0, stream0At = 0, stream1At = 0, skinAt = 0, skin2At = 0, rsxAt = 0, end = 0;
    static constexpr uint32_t kHeaderSize = 56;
    static uint32_t align16(uint32_t v) { return (v + 15) & ~15u; }
    uint32_t stream0Size() const { return spuVertexesSizes[0] + spuVertexesSizes[1] + spuVertexesSizes[2]; }
    uint32_t stream1Size() const { return spuVertexes2Sizes[0] + spuVertexes2Sizes[1] + spuVertexes2Sizes[2]; }
    // the skin stream is split in two DMA parts (at most 16 KiB each) that follow each other
    uint32_t skinSize() const { return uint32_t(skinIndexesAndWeightsSizes[0]) + skinIndexesAndWeightsSizes[1]; }
    uint8_t indexesFlavor() const { return indexesFlavorAndSkinningFlavor >> 4; }
    uint8_t skinningFlavor() const { return indexesFlavorAndSkinningFlavor & 15; }
    // the Edge skin matrix a vertex's local index names (two DMA ranges of 48-byte 3x4 matrices)
    int sourceMatrix(uint8_t local) const {
        const uint32_t n0 = skinMatricesSizes[0] / 48;
        if (local < n0) return int(skinMatricesByteOffsets[0] / 48 + local);
        if (local - n0 < skinMatricesSizes[1] / 48u) return int(skinMatricesByteOffsets[1] / 48 + (local - n0));
        return -1;
    }
    uint32_t localMatrixCount() const { return (skinMatricesSizes[0] + skinMatricesSizes[1]) / 48u; }
};
struct EdgeGeometry {
    std::vector<EdgeSegment> segments;
    static std::optional<EdgeGeometry> parse(const uint8_t* p, size_t n);
};

std::optional<std::vector<uint16_t>> edgeDecompressIndexes(const uint8_t* p, size_t n, uint32_t numIndexes, uint32_t numVertexes);

// MEDG -> HEDG (decoded Edge geometry, ready for a GPU; one draw per segment with its own bone palette, as on the PS3):
//   'HEDG', u32 1, u32 segments, u32 vertex stride, u32 layout flags (1 normal, 2 tangent+binormal, 4 colour, 8 uv0,
//   16 uv1, 32 skin), f32 position scale (MHDR vtxScale), u32 total vertexes, u32 total indexes, u32 residual bytes,
//   u32 original size; per segment (32 bytes): u32 first vertex, vertex count, first index, index count, first palette
//   entry, palette count, 0, 0; then the palette (u16 per local matrix: the skeleton bone / Edge source matrix), padded
//   to 4; the index buffer (u16, local to the segment's first vertex), padded to 4; the vertex buffer; the residual.
// Vertex (little-endian, in this order when present): u32 position (x11y11z10n; times the scale), u32 normal, u32
//   tangent, u32 binormal (x11y11z10n), u8 x4 colour, f16 x2 uv0, f16 x2 uv1, u8 x4 weights (/255), u8 x4 local
//   matrix (palette slot).
// Residual (to rebuild the original exactly): per segment the 56-byte header, the compressed index stream and every
// byte the decoded data does not account for (alignment padding, stream tails), as
//   u32 length + bytes runs in the order of the original.
struct HedgLayout {
    uint32_t flags = 0;
    uint32_t stride() const {
        uint32_t s = 4;
        if (flags & 1) s += 4;
        if (flags & 2) s += 8;
        if (flags & 4) s += 4;
        if (flags & 8) s += 4;
        if (flags & 16) s += 4;
        if (flags & 32) s += 8;
        return s;
    }
};
// the parsed view of an HEDG blob (what the runtime reads)
struct Hedg {
    uint32_t segments = 0, stride = 0, flags = 0, totalVertexes = 0, totalIndexes = 0, residualSize = 0, originalSize = 0;
    float scale = 1;
    struct Seg {
        uint32_t firstVertex, vertexCount, firstIndex, indexCount, firstPalette, paletteCount;
    };
    std::vector<Seg> segs;
    size_t paletteAt = 0, indexAt = 0, vertexAt = 0, residualAt = 0;
    static Hedg parse(std::span<const uint8_t> bytes);
};

// Use the MHDR position scale for installed meshes, as for raw MEDG.
std::optional<MeshBuffers> readHedg(std::span<const uint8_t> bytes, float scale);

}  // namespace hp
