#include "edge_geometry.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>

namespace hp {

std::optional<EdgeGeometry> EdgeGeometry::parse(const uint8_t* p, size_t n) {
    if (n < 4 || n > std::numeric_limits<uint32_t>::max()) return std::nullopt;
    EdgeGeometry g;
    const uint32_t count = le32(p);
    if (count == 0 || count > 256) return std::nullopt;
    g.segments.reserve(count);
    uint32_t o = 4;
    for (uint32_t i = 0; i < count; ++i) {
        if (n - o < EdgeSegment::kHeaderSize) return std::nullopt;
        EdgeSegment s;
        s.headerAt = o;
        LeIn r(p + o, n - o);
        s.indexesSizes[0] = r.u16(), s.indexesSizes[1] = r.u16();
        for (auto& v : s.spuVertexesSizes) v = r.u16();
        for (auto& v : s.spuVertexes2Sizes) v = r.u16();
        for (auto& v : s.skinMatricesByteOffsets) v = r.u16();
        for (auto& v : s.skinMatricesSizes) v = r.u16();
        for (auto& v : s.skinIndexesAndWeightsSizes) v = r.u16();
        s.rsxOnlyVertexesSize = r.u32(), s.ioBufferSize = r.u32(), s.scratchSize = r.u32();
        const uint8_t* c = p + o + 40;
        s.flagsAndUniformTableCount = c[0], s.commandBufferHoleSize = c[1], s.inputVertexFormatId = c[2], s.secondaryInputVertexFormatId = c[3];
        s.outputVertexFormatId = c[4], s.vertexDeltaFormatId = c[5], s.indexesFlavorAndSkinningFlavor = c[6], s.skinningMatrixFormat = c[7];
        s.numVertexes = be16(c + 8), s.numIndexes = be16(c + 10), s.indexesOffset = be32(c + 12);
        const uint32_t indexBytes = EdgeSegment::align16(uint32_t(s.indexesSizes[0]) + s.indexesSizes[1]);
        const uint32_t stream0Bytes = EdgeSegment::align16(s.stream0Size());
        const uint32_t stream1Bytes = EdgeSegment::align16(s.stream1Size());
        const uint64_t end = uint64_t(o) + EdgeSegment::kHeaderSize + indexBytes + stream0Bytes + stream1Bytes
                           + s.skinSize() + s.rsxOnlyVertexesSize;
        if (end > n) return std::nullopt;

        s.indexesAt = o + EdgeSegment::kHeaderSize;
        s.stream0At = s.indexesAt + indexBytes;
        s.stream1At = s.stream0At + stream0Bytes;
        s.skinAt = s.stream1At + stream1Bytes;
        s.skin2At = s.skinAt + s.skinIndexesAndWeightsSizes[0];
        s.rsxAt = s.skin2At + s.skinIndexesAndWeightsSizes[1];
        s.end = uint32_t(end);
        g.segments.push_back(s);
        o = s.end;
    }
    if (o != n) return std::nullopt;
    return g;
}

// Edge compressed triangle lists (index flavour 2/3). Header (big-endian): u16 out-of-sequence count, u16 delta base,
// u16 one-bit stream bytes, u8 n-bit width, u8 pad; then the 1-bit stream (MSB first: 0 = the next sequential index,
// 1 = the next out-of-sequence index), the 2-bit command stream (one per triangle: 0 = (a, c, new), 1 = (c, b, new),
// 2 = (b, a, new), 3 = three new indexes; a, b, c = the previous triangle) and the n-bit stream of out-of-sequence
// indexes, each minus the base and plus the value 8 places earlier (8 running sums, the SPU's halfword lanes).
std::optional<std::vector<uint16_t>> edgeDecompressIndexes(const uint8_t* p, size_t n, uint32_t numIndexes, uint32_t numVertexes) {
    if (n < 8 || numIndexes % 3) return std::nullopt;
    const uint32_t oos = be16(p), base = be16(p + 2), oneBytes = be16(p + 4), width = p[6];
    const uint32_t tris = numIndexes / 3, twoBytes = (tris * 2 + 7) / 8;
    if (8ull + oneBytes + twoBytes + (uint64_t(oos) * width + 7) / 8 > n || width > 16) return std::nullopt;
    const uint8_t* one = p + 8;
    const uint8_t* two = one + oneBytes;
    const uint8_t* nb = two + twoBytes;
    std::vector<int32_t> outOfSeq(oos);
    for (uint32_t i = 0; i < oos; ++i) {
        uint32_t v = 0;
        for (uint32_t k = 0; k < width; ++k) {
            const uint64_t bit = uint64_t(i) * width + k;
            v = v << 1 | ((nb[bit >> 3] >> (7 - (bit & 7))) & 1);
        }
        outOfSeq[i] = int32_t(v) - int32_t(base) + (i >= 8 ? outOfSeq[i - 8] : 0);
    }
    uint32_t seq = 0, nextOos = 0, oneBit = 0;
    auto take = [&]() -> int32_t {
        if (oneBit >= oneBytes * 8u) return -1;
        const bool fromOos = (one[oneBit >> 3] >> (7 - (oneBit & 7))) & 1;
        ++oneBit;
        if (!fromOos) return int32_t(seq++);
        return nextOos < oos ? outOfSeq[nextOos++] : -1;
    };
    std::vector<uint16_t> out;
    out.reserve(numIndexes);
    int32_t last[3] = {0, 0, 0};
    for (uint32_t t = 0; t < tris; ++t) {
        const uint32_t cmd = (two[t >> 2] >> (6 - 2 * (t & 3))) & 3;
        int32_t tri[3];
        if (cmd == 0) tri[0] = last[0], tri[1] = last[2], tri[2] = take();
        else if (cmd == 1) tri[0] = last[2], tri[1] = last[1], tri[2] = take();
        else if (cmd == 2) tri[0] = last[1], tri[1] = last[0], tri[2] = take();
        else tri[0] = take(), tri[1] = take(), tri[2] = take();
        for (int k = 0; k < 3; ++k) {
            if (tri[k] < 0 || uint32_t(tri[k]) >= numVertexes) return std::nullopt;
            out.push_back(uint16_t(tri[k])), last[k] = tri[k];
        }
    }
    return out;
}

Hedg Hedg::parse(std::span<const uint8_t> b) {
    if (b.size() < 40 || std::memcmp(b.data(), "HEDG", 4) != 0 || le32(&b[4]) != 1) throw std::runtime_error("not an HEDG blob");
    Hedg h;
    h.segments = le32(&b[8]), h.stride = le32(&b[12]), h.flags = le32(&b[16]);
    h.scale = std::bit_cast<float>(le32(&b[20]));
    h.totalVertexes = le32(&b[24]), h.totalIndexes = le32(&b[28]), h.residualSize = le32(&b[32]), h.originalSize = le32(&b[36]);
    const uint32_t headerSize = 40, segmentSize = 32;
    const uint64_t tableEnd = headerSize + uint64_t(h.segments) * segmentSize;
    if (h.segments > 256 || tableEnd > b.size() || HedgLayout{h.flags}.stride() != h.stride || (h.flags & 3) == 2)
        throw std::runtime_error("damaged HEDG blob");

    uint64_t paletteCount = 0;
    h.segs.reserve(h.segments);
    for (size_t o = headerSize; o < tableEnd; o += segmentSize) {
        Seg s{le32(&b[o]), le32(&b[o + 4]), le32(&b[o + 8]), le32(&b[o + 12]), le32(&b[o + 16]), le32(&b[o + 20])};
        if (uint64_t(s.firstVertex) + s.vertexCount > h.totalVertexes || uint64_t(s.firstIndex) + s.indexCount > h.totalIndexes)
            throw std::runtime_error("damaged HEDG segment");
        paletteCount = std::max(paletteCount, uint64_t(s.firstPalette) + s.paletteCount);
        h.segs.push_back(s);
    }

    const uint64_t indexAt = (tableEnd + paletteCount * 2 + 3) & ~uint64_t(3);
    const uint64_t vertexAt = (indexAt + uint64_t(h.totalIndexes) * 2 + 3) & ~uint64_t(3);
    const uint64_t residualAt = vertexAt + uint64_t(h.totalVertexes) * h.stride;
    if (residualAt + h.residualSize != b.size()) throw std::runtime_error("damaged HEDG blob");
    h.paletteAt = size_t(tableEnd);
    h.indexAt = size_t(indexAt);
    h.vertexAt = size_t(vertexAt);
    h.residualAt = size_t(residualAt);
    return h;
}

std::optional<MeshBuffers> readHedg(std::span<const uint8_t> b, float scale) {
    Hedg h;
    try {
        h = Hedg::parse(b);
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
    MeshBuffers o;
    const uint32_t vectors = (h.flags & 2) ? 3 : (h.flags & 1) ? 1 : 0;
    o.normal = vectors != 0, o.tangent = vectors == 3, o.colour = h.flags & 4, o.uv0 = h.flags & 8, o.uv1 = h.flags & 16, o.skinned = h.flags & 32;
    o.v.resize(h.totalVertexes);
    o.idx.resize(h.totalIndexes);
    for (const auto& s : h.segs) {
        for (uint32_t i = 0; i < s.vertexCount; ++i) {
            const uint8_t* q = &b[h.vertexAt + size_t(s.firstVertex + i) * h.stride];
            MeshVertex& x = o.v[s.firstVertex + i];
            const auto p = unpackX11Y11Z10N(le32(q));
            x.pos[0] = p[0] * scale, x.pos[1] = p[1] * scale, x.pos[2] = p[2] * scale;
            uint32_t at = 4;
            if (vectors) {
                const auto n = unpackX11Y11Z10N(le32(q + 4));
                std::memcpy(x.nrm, n.data(), 12);
                if (vectors == 3) {
                    const auto t = unpackX11Y11Z10N(le32(q + 8)), bn = unpackX11Y11Z10N(le32(q + 12));
                    std::memcpy(x.tan, t.data(), 12), std::memcpy(x.bin, bn.data(), 12);
                }
                at += 4 * vectors;
            }
            if (h.flags & 4) std::memcpy(x.col, q + at, 4), at += 4;
            else x.col[0] = x.col[1] = x.col[2] = x.col[3] = 255;
            if (h.flags & 8) x.uv0[0] = halfToFloat(le16(q + at)), x.uv0[1] = halfToFloat(le16(q + at + 2)), at += 4;
            if (h.flags & 16) x.uv1[0] = halfToFloat(le16(q + at)), x.uv1[1] = halfToFloat(le16(q + at + 2)), at += 4;
            if (h.flags & 32) {
                for (int k = 0; k < 4; ++k) {
                    const uint8_t local = q[at + 4 + uint32_t(k)];
                    x.bwgt[k] = q[at + uint32_t(k)] / 255.0f;
                    x.bidx[k] = local < s.paletteCount ? float(le16(&b[h.paletteAt + 2 * (size_t(s.firstPalette) + local)])) : 0.0f;
                }
            }
        }
        for (uint32_t k = 0; k < s.indexCount; ++k) {
            const uint32_t i = s.firstIndex + k;
            const uint16_t local = le16(&b[h.indexAt + 2 * size_t(i)]);
            if (local >= s.vertexCount) return std::nullopt;
            o.idx[i] = s.firstVertex + local;
        }
    }
    return o;
}

}  // namespace hp
