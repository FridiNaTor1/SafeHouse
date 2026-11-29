#pragma once
// Bentley's Hackpack meshes: the MESH items of a cooked level (MSHH + SMSH sub-meshes + OUTL outlines).
//   SMSH = MHDR (header + vertex declaration) and either MVTX/MIDX (plain RSX vertex/index buffers, optionally VINF
//   skin info + MPAL bone palette) or MEDG (PlayStation Edge geometry: compressed indices + the game's own input
//   vertex format 7, processed on the SPUs on a PS3).
// Field names and layouts come from the executable's own chunk readers (Agl: 0x3eead8 MHDR, 0x3ef788 MVTX, 0x3ef874
// MIDX, 0x3ef9bc VINF, 0x3efb80 MPAL, 0x414574 MEDG, 0x3f0034 MSHH, 0x3edd54/0x3eded4/0x3ee068/0x3ee158 OUTL) and the
// data; see Bentley-Release/notes/FORMATS.md. Headers are little-endian (the cooker's serializer), vertex and index
// data big-endian (the RSX reads them as they are).
//
// Install codecs (all exact, checked per blob by the installer):
//   MVTX -> HVTX  every attribute's components little-endian, the layout in the header
//   MIDX -> HIDX  u16 indices little-endian
//   MEDG -> HEDG  decoded: little-endian u16 triangle lists per Edge segment, interleaved little-endian vertices
//                 (packed positions/normals, colour, UVs, skin) + what is needed to rebuild the original bytes
#include <cmath>

#include "hp_formats.h"

namespace hp {

// ---------------------------------------------------------------- little-endian record reader
struct LeIn {
    const uint8_t* p = nullptr;
    size_t n = 0, o = 0;
    bool bad = false;
    LeIn(const uint8_t* d, size_t len) : p(d), n(len) {}
    bool need(size_t k) {
        if (o + k > n) {
            bad = true;
            return false;
        }
        return true;
    }
    size_t left() const { return o < n ? n - o : 0; }
    uint8_t u8() { return need(1) ? p[o++] : 0; }
    int8_t s8() { return int8_t(u8()); }
    uint16_t u16() {
        if (!need(2)) return 0;
        const uint16_t v = le16(p + o);
        o += 2;
        return v;
    }
    uint32_t u32() {
        if (!need(4)) return 0;
        const uint32_t v = le32(p + o);
        o += 4;
        return v;
    }
    float f32() {
        const uint32_t u = u32();
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    }
    std::array<float, 3> v3() { return {f32(), f32(), f32()}; }
    std::array<float, 4> v4() { return {f32(), f32(), f32(), f32()}; }
    std::array<uint8_t, 4> raw4() {
        std::array<uint8_t, 4> r{};
        if (need(4)) std::memcpy(r.data(), p + o, 4), o += 4;
        return r;
    }
    std::string name32() {
        if (!need(32)) return {};
        const char* c = reinterpret_cast<const char*>(p + o);
        o += 32;
        return std::string(c, strnlen(c, 32));
    }
};
inline float beFloat(const uint8_t* p) {
    const uint32_t u = be32(p);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

// ---------------------------------------------------------------- vertex declaration (MHDR attribute records)
// usage: D3D-style declaration usages; the Agl table 0xd07084 maps them to RSX attribute slots (POSITION 0,
// BLENDWEIGHT 1, BLENDINDICES 7, NORMAL 2, TEXCOORDn 8+n, TANGENT 14, BINORMAL 15, COLOR 3).
enum VtxUsage : uint8_t {
    UsagePosition = 0, UsageBlendWeight = 1, UsageBlendIndices = 2, UsageNormal = 3, UsagePSize = 4, UsageTexcoord = 5,
    UsageTangent = 6, UsageBinormal = 7, UsageTessFactor = 8, UsageColor = 9,
};
// type: the Agl table 0xd070d0 maps (type, count) to an RSX vertex format (CELL_GCM_VERTEX_*).
enum VtxType : uint8_t {
    TypeFloat = 0x00,    // F, 1-4 components
    TypeUByte = 0x02,    // UB256 x4 (unnormalised, e.g. bone indices)
    TypeUByteN = 0x04,   // UB x4 (0..1)
    TypeShortN = 0x07,   // S1 x2-4 (signed normalised 16-bit)
    TypeHalf = 0x18,     // SF, 1-4 components
    TypeShortN2 = 0x19,  // S1, 1-4 components
    TypePacked = 0x1A,   // CMP: x11 y11 z10 signed normalised in one 32-bit word (normals, tangents)
};
inline const char* usageName(uint8_t u) {
    static const char* n[] = {"position", "blendweight", "blendindices", "normal", "psize", "texcoord", "tangent", "binormal", "tessfactor", "color"};
    return u < 10 ? n[u] : "?";
}
inline const char* vtxTypeName(uint8_t t) {
    switch (t) {
        case TypeFloat: return "f32";
        case TypeUByte: return "u8";
        case TypeUByteN: return "unorm8";
        case TypeShortN: case TypeShortN2: return "snorm16";
        case TypeHalf: return "f16";
        case TypePacked: return "x11y11z10n";
        default: return "?";
    }
}
inline int vtxComponentBytes(uint8_t t) {
    switch (t) {
        case TypeFloat: case TypePacked: return 4;
        case TypeHalf: case TypeShortN: case TypeShortN2: return 2;
        case TypeUByte: case TypeUByteN: return 1;
        default: return 0;
    }
}
struct VertexAttr {
    uint8_t usage = 0, usageIndex = 0, type = 0, count = 0, fract = 0, stride = 0;
    uint32_t offset = 0;
    int bytes() const { return type == TypePacked ? 4 : vtxComponentBytes(type) * count; }
    int swapUnit() const { return type == TypePacked ? 4 : vtxComponentBytes(type); }  // byte-swap granule
};

// x11y11z10 signed normalised (x in bits 0-10, y 11-21, z 22-31). Edge's exact expansion (shift into the top bits,
// convert as a 1.31 fixed-point value, then Sony's scale and bias so -1024..1023 maps onto -1..1).
inline std::array<float, 3> unpackX11Y11Z10N(uint32_t w) {
    const int32_t ix = int32_t(w << 21 & 0xFFE00000u), iy = int32_t(w << 10 & 0xFFE00000u), iz = int32_t(w & 0xFFC00000u);
    auto f = [](uint32_t u) {
        float r;
        std::memcpy(&r, &u, 4);
        return r;
    };
    const float sxy = f(0x3F801002), bxy = f(0x3A001002), sz = f(0x3F802008), bz = f(0x3A802008);
    return {float(ix / 2147483648.0) * sxy + bxy, float(iy / 2147483648.0) * sxy + bxy, float(iz / 2147483648.0) * sz + bz};
}

// one component of an attribute (big-endian vertex data as the RSX reads it, or little-endian as installed)
inline float vtxComponent(const uint8_t* v, const VertexAttr& a, int k, bool bigEndian = true) {
    const uint8_t* p = v + a.offset;
    auto u16 = [&](const uint8_t* q) { return bigEndian ? be16(q) : le16(q); };
    auto u32 = [&](const uint8_t* q) { return bigEndian ? be32(q) : le32(q); };
    switch (a.type) {
        case TypeFloat: {
            const uint32_t u = u32(p + 4 * k);
            float f;
            std::memcpy(&f, &u, 4);
            return f;
        }
        case TypeHalf: return halfToFloat(u16(p + 2 * k));
        case TypeShortN: case TypeShortN2: return (2.0f * int16_t(u16(p + 2 * k)) + 1.0f) / 65535.0f;
        case TypeUByteN: return p[k] / 255.0f;
        case TypeUByte: return float(p[k]);
        case TypePacked: return k < 3 ? unpackX11Y11Z10N(u32(p))[size_t(k)] : 0.0f;
        default: return 0.0f;
    }
}

// ---------------------------------------------------------------- MHDR (sub-mesh header)
struct MeshHeader {
    uint8_t version = 0, primitiveType = 0, visGroup = 0;
    uint16_t numVerts = 0, numIndices = 0;
    uint32_t materialHash = 0, vtxDefHash = 0;
    float vtxScale = 1.0f;  // MEDG: positions are unit x11y11z10n vectors times this
    uint32_t vtxPackBufOfst = 0, vtxPackBufSize = 0, idxPackBufOfst = 0, idxPackBufSize = 0, stream1PackBufOfst = 0, stream1PackBufSize = 0;
    std::array<float, 4> boundSphere{};
    std::vector<VertexAttr> attrs;
    static std::optional<MeshHeader> parse(const uint8_t* p, size_t n) {
        LeIn r(p, n);
        MeshHeader h;
        h.version = r.u8();
        h.numVerts = r.u16(), h.numIndices = r.u16();
        h.primitiveType = r.u8();
        h.materialHash = r.u32(), h.vtxDefHash = r.u32();
        if (h.version >= 1) h.vtxScale = r.f32();
        if (h.version >= 2) h.visGroup = r.u8();
        if (h.version >= 3) h.vtxPackBufOfst = r.u32(), h.vtxPackBufSize = r.u32();
        if (h.version >= 4) {
            h.boundSphere = r.v4();
            h.idxPackBufOfst = r.u32(), h.idxPackBufSize = r.u32(), h.stream1PackBufOfst = r.u32(), h.stream1PackBufSize = r.u32();
        }
        if (r.bad || h.version > 4) return std::nullopt;
        for (size_t k = r.left() / 10; k--;) {
            VertexAttr a;
            a.usage = r.u8(), a.usageIndex = r.u8(), a.type = r.u8(), a.count = r.u8(), a.fract = r.u8(), a.stride = r.u8();
            a.offset = r.u32();
            h.attrs.push_back(a);
        }
        return h;
    }
    const VertexAttr* find(uint8_t usage, uint8_t index = 0) const {
        for (const auto& a : attrs)
            if (a.usage == usage && a.usageIndex == index) return &a;
        return nullptr;
    }
    uint32_t stride() const { return attrs.empty() ? 0 : attrs[0].stride; }
    std::string layoutText() const {
        std::string s;
        for (const auto& a : attrs)
            s += std::string(s.empty() ? "" : " ") + usageName(a.usage) + (a.usageIndex ? std::to_string(a.usageIndex) : "") + ":" +
                 vtxTypeName(a.type) + "x" + std::to_string(a.type == TypePacked ? 3 : a.count) + "@" + std::to_string(a.offset);
        return s + " /" + std::to_string(stride());
    }
};

// MSHH (mesh header): ver, center, radius, hash, vertexCompressionMode
struct MeshItemHeader {
    uint8_t version = 0, vertexCompressionMode = 0;
    std::array<float, 3> center{};
    float radius = 0;
    uint32_t hash = 0;
    static MeshItemHeader parse(const uint8_t* p, size_t n) {
        LeIn r(p, n);
        MeshItemHeader h;
        h.version = r.u8(), h.center = r.v3(), h.radius = r.f32(), h.hash = r.u32(), h.vertexCompressionMode = r.u8();
        return h;
    }
};

// ---------------------------------------------------------------- MEDG: PlayStation Edge geometry
// u32 segment count, then per segment a 56-byte header (u16/u32 little-endian; the Edge PPU config the job is built
// from) + the 16-byte big-endian EdgeGeomSpuConfigInfo, then the data: compressed indexes | stream 0 (input format 7:
// one x11y11z10n position per vertex) | stream 1 (unit vectors: normal [tangent binormal]) | skin (weight, local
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
    static std::optional<EdgeGeometry> parse(const uint8_t* p, size_t n) {
        if (n < 4) return std::nullopt;
        EdgeGeometry g;
        const uint32_t count = le32(p);
        if (count == 0 || count > 256) return std::nullopt;
        uint32_t o = 4;
        for (uint32_t i = 0; i < count; ++i) {
            if (o + EdgeSegment::kHeaderSize > n) return std::nullopt;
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
            const uint32_t a = EdgeSegment::align16(uint32_t(s.indexesSizes[0]) + s.indexesSizes[1]);
            const uint32_t b = EdgeSegment::align16(s.stream0Size()), cc = EdgeSegment::align16(s.stream1Size());
            s.indexesAt = o + EdgeSegment::kHeaderSize;
            s.stream0At = s.indexesAt + a;
            s.stream1At = s.stream0At + b;
            s.skinAt = s.stream1At + cc;
            s.skin2At = s.skinAt + s.skinIndexesAndWeightsSizes[0];
            s.rsxAt = s.skin2At + s.skinIndexesAndWeightsSizes[1];
            s.end = s.rsxAt + s.rsxOnlyVertexesSize;
            if (s.end > n || s.end < s.rsxAt) return std::nullopt;
            g.segments.push_back(s);
            o = s.end;
        }
        if (o != n) return std::nullopt;
        return g;
    }
};

// Edge compressed triangle lists (index flavour 2/3). Header (big-endian): u16 out-of-sequence count, u16 delta base,
// u16 one-bit stream bytes, u8 n-bit width, u8 pad; then the 1-bit stream (MSB first: 0 = the next sequential index,
// 1 = the next out-of-sequence index), the 2-bit command stream (one per triangle: 0 = (a, c, new), 1 = (c, b, new),
// 2 = (b, a, new), 3 = three new indexes; a, b, c = the previous triangle) and the n-bit stream of out-of-sequence
// indexes, each minus the base and plus the value 8 places earlier (8 running sums, the SPU's halfword lanes).
inline std::optional<std::vector<uint16_t>> edgeDecompressIndexes(const uint8_t* p, size_t n, uint32_t numIndexes, uint32_t numVertexes) {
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

// ---------------------------------------------------------------- decoded geometry (float, for export / preview)
struct MeshGeometry {
    std::vector<std::array<float, 3>> pos, nrm, tan, bin;
    std::vector<std::array<uint8_t, 4>> col;          // as stored (bytes 0..3)
    std::vector<std::array<float, 2>> uv[2];
    std::vector<std::array<uint16_t, 4>> joints;      // skeleton palette index (GeomDef BONS / Edge source matrix)
    std::vector<std::array<float, 4>> weights;
    std::vector<uint32_t> indices;                    // triangle list
    uint32_t material = 0;
    bool skinned() const { return !weights.empty(); }
};

// Format 7 segment streams -> geometry (appended; indices offset by the vertices already there)
inline bool decodeEdgeSegment(const uint8_t* p, const EdgeSegment& s, const MeshHeader& h, MeshGeometry& g) {
    if (s.inputVertexFormatId != 7) return false;
    const uint32_t nv = s.numVertexes, base = uint32_t(g.pos.size());
    if (s.spuVertexesSizes[0] < nv * 4u) return false;
    const auto idx = edgeDecompressIndexes(p + s.indexesAt, s.indexesSizes[0], s.numIndexes, nv);
    if (!idx) return false;
    for (uint32_t i = 0; i < nv; ++i) {
        auto v = unpackX11Y11Z10N(be32(p + s.stream0At + 4 * i));
        g.pos.push_back({v[0] * h.vtxScale, v[1] * h.vtxScale, v[2] * h.vtxScale});
    }
    const uint32_t vectors = s.stream1Size() >= nv * 12u ? 3 : s.stream1Size() >= nv * 4u ? 1 : 0;
    for (uint32_t i = 0; i < nv && vectors; ++i) {
        const uint8_t* q = p + s.stream1At + 4 * vectors * i;
        g.nrm.push_back(unpackX11Y11Z10N(be32(q)));
        if (vectors == 3) g.tan.push_back(unpackX11Y11Z10N(be32(q + 4))), g.bin.push_back(unpackX11Y11Z10N(be32(q + 8)));
    }
    // RSX-only part: the MHDR's colour / texcoord attributes, packed in declaration order
    std::vector<VertexAttr> rsx;
    uint32_t rsxStride = 0;
    for (const auto& a : h.attrs)
        if (a.usage == UsageColor || a.usage == UsageTexcoord) {
            VertexAttr b = a;
            b.offset = rsxStride, rsxStride += uint32_t(a.bytes());
            rsx.push_back(b);
        }
    if (rsxStride && s.rsxOnlyVertexesSize >= nv * rsxStride)
        for (uint32_t i = 0; i < nv; ++i) {
            const uint8_t* q = p + s.rsxAt + rsxStride * i;
            for (const auto& a : rsx) {
                if (a.usage == UsageColor) g.col.push_back({q[a.offset], q[a.offset + 1], q[a.offset + 2], q[a.offset + 3]});
                else if (a.usageIndex < 2) g.uv[a.usageIndex].push_back({vtxComponent(q, a, 0), vtxComponent(q, a, 1)});
            }
        }
    if (s.skinSize() >= nv * 8u)
        for (uint32_t i = 0; i < nv; ++i) {
            const uint8_t* q = p + s.skinAt + 8 * i;
            std::array<uint16_t, 4> j{};
            std::array<float, 4> w{};
            for (int k = 0; k < 4; ++k) {
                const int m = s.sourceMatrix(q[2 * k + 1]);
                w[size_t(k)] = q[2 * k] / 255.0f, j[size_t(k)] = uint16_t(m < 0 ? 0 : m);
            }
            g.joints.push_back(j), g.weights.push_back(w);
        }
    for (uint16_t i : *idx) g.indices.push_back(base + i);
    // keep the streams the same length (a segment without colour after one with colour, ...)
    auto pad = [&](auto& v, auto fill) {
        if (!v.empty() && v.size() < g.pos.size()) v.resize(g.pos.size(), fill);
    };
    pad(g.nrm, std::array<float, 3>{0, 0, 1}), pad(g.tan, std::array<float, 3>{1, 0, 0}), pad(g.bin, std::array<float, 3>{0, 1, 0});
    pad(g.col, std::array<uint8_t, 4>{255, 255, 255, 255}), pad(g.uv[0], std::array<float, 2>{0, 0}), pad(g.uv[1], std::array<float, 2>{0, 0});
    pad(g.joints, std::array<uint16_t, 4>{}), pad(g.weights, std::array<float, 4>{1, 0, 0, 0});
    return true;
}

// MVTX (+ VINF/MPAL) + MIDX -> geometry
inline bool decodePlainMesh(const uint8_t* vtx, size_t vtxSize, const uint8_t* idx, size_t idxSize, const MeshHeader& h, MeshGeometry& g,
                            const uint8_t* vinf = nullptr, size_t vinfSize = 0, const std::vector<uint16_t>* palette = nullptr) {
    const uint32_t stride = h.stride(), nv = h.numVerts;
    const VertexAttr* pos = h.find(UsagePosition);
    if (!stride || !pos || uint64_t(stride) * nv > vtxSize || pos->count < 3) return false;
    for (const auto& a : h.attrs)
        if (a.offset + uint32_t(a.bytes()) > stride || !a.bytes()) return false;
    const uint32_t base = uint32_t(g.pos.size());
    const VertexAttr *nrm = h.find(UsageNormal), *tan = h.find(UsageTangent), *bin = h.find(UsageBinormal), *col = h.find(UsageColor);
    const VertexAttr *uv0 = h.find(UsageTexcoord, 0), *uv1 = h.find(UsageTexcoord, 1), *bw = h.find(UsageBlendWeight), *bi = h.find(UsageBlendIndices);
    // positions stored as normalised integers are scaled by vtxScale (half / float positions are in model units)
    const float ps = (pos->type == TypeShortN || pos->type == TypeShortN2) ? h.vtxScale : 1.0f;
    for (uint32_t i = 0; i < nv; ++i) {
        const uint8_t* v = vtx + size_t(i) * stride;
        g.pos.push_back({vtxComponent(v, *pos, 0) * ps, vtxComponent(v, *pos, 1) * ps, vtxComponent(v, *pos, 2) * ps});
        auto vec3 = [&](const VertexAttr* a) { return std::array<float, 3>{vtxComponent(v, *a, 0), vtxComponent(v, *a, 1), vtxComponent(v, *a, 2)}; };
        if (nrm) g.nrm.push_back(vec3(nrm));
        if (tan) g.tan.push_back(vec3(tan));
        if (bin) g.bin.push_back(vec3(bin));
        if (col) g.col.push_back({v[col->offset], v[col->offset + 1], v[col->offset + 2], v[col->offset + 3]});
        if (uv0) g.uv[0].push_back({vtxComponent(v, *uv0, 0), vtxComponent(v, *uv0, 1)});
        if (uv1) g.uv[1].push_back({vtxComponent(v, *uv1, 0), vtxComponent(v, *uv1, 1)});
        const uint8_t* ji = nullptr;
        const uint8_t* jw = nullptr;
        if (vinf && vinfSize >= size_t(nv) * 8) ji = vinf + 8 * i, jw = ji + 4;
        else if (bw && bi) ji = v + bi->offset, jw = v + bw->offset;
        if (ji) {
            std::array<uint16_t, 4> j{};
            std::array<float, 4> w{};
            for (int k = 0; k < 4; ++k) {
                const uint16_t l = ji[k];
                j[size_t(k)] = palette && l < palette->size() ? (*palette)[l] : l;
                w[size_t(k)] = jw[k] / 255.0f;
            }
            g.joints.push_back(j), g.weights.push_back(w);
        }
    }
    const uint32_t ni = std::min<uint32_t>(h.numIndices, uint32_t(idxSize / 2));
    for (uint32_t k = 0; k + 2 < ni; k += 3)
        for (int e = 0; e < 3; ++e) {
            const uint32_t i = be16(idx + 2 * (k + uint32_t(e)));
            if (i >= nv) return false;
            g.indices.push_back(base + i);
        }
    return true;
}

// one MESH item: its header and sub-meshes (decoded on demand)
struct SubMesh {
    MeshHeader header;
    const CookedChunk* chunk = nullptr;  // SMSH
    const CookedChunk *mvtx = nullptr, *midx = nullptr, *medg = nullptr, *vinf = nullptr, *mpal = nullptr;
    std::optional<EdgeGeometry> edge;
};
struct MeshItem {
    MeshItemHeader header;
    std::vector<SubMesh> subMeshes;
    const CookedChunk* outline = nullptr;          // (the last OUTL)
    std::vector<const CookedChunk*> outlines;      // every OUTL in order: OUTL i = sub-mesh i's outline (0x3edbf8)
    static std::optional<MeshItem> parse(const Bytes& d, const CookedChunk& mesh) {
        MeshItem m;
        for (const auto& c : mesh.children) {
            if (c.name() == "MSHH") m.header = MeshItemHeader::parse(&d[c.payloadOffset()], c.payloadSize());
            else if (c.name() == "OUTL") m.outline = &c, m.outlines.push_back(&c);
            else if (c.name() == "SMSH") {
                SubMesh s;
                s.chunk = &c;
                bool hdr = false;
                for (const auto& k : c.children) {
                    if (k.name() == "MHDR") {
                        auto h = MeshHeader::parse(&d[k.payloadOffset()], k.payloadSize());
                        if (!h) return std::nullopt;
                        s.header = *h, hdr = true;
                    } else if (k.name() == "MVTX") s.mvtx = &k;
                    else if (k.name() == "MIDX") s.midx = &k;
                    else if (k.name() == "MEDG") s.medg = &k;
                    else if (k.name() == "VINF") s.vinf = &k;
                    else if (k.name() == "MPAL") s.mpal = &k;
                }
                if (!hdr) return std::nullopt;
                // (an installed level's HEDG, or a leaf not in raw: the caller reads it in its stored form)
                if (s.medg && !s.medg->external && s.medg->codec == 0) s.edge = EdgeGeometry::parse(&d[s.medg->payloadOffset()], s.medg->payloadSize());
                m.subMeshes.push_back(std::move(s));
            }
        }
        return m;
    }
    // u16 bone ids of an MPAL (ids >= 256 are dropped by the game, as here)
    static std::vector<uint16_t> palette(const Bytes& d, const CookedChunk& c) {
        std::vector<uint16_t> out;
        for (uint32_t o = 0; o + 2 <= c.payloadSize(); o += 2)
            if (const uint16_t v = le16(&d[c.payloadOffset() + o]); v < 0x100) out.push_back(v);
        return out;
    }
    static std::optional<MeshGeometry> decode(const Bytes& d, const SubMesh& s) {
        MeshGeometry g;
        g.material = s.header.materialHash;
        if (s.medg) {
            if (!s.edge) return std::nullopt;
            for (const auto& seg : s.edge->segments)
                if (!decodeEdgeSegment(&d[s.medg->payloadOffset()], seg, s.header, g)) return std::nullopt;
            return g;
        }
        if (!s.mvtx || !s.midx) return std::nullopt;
        std::vector<uint16_t> pal;
        if (s.mpal) pal = palette(d, *s.mpal);
        if (!decodePlainMesh(&d[s.mvtx->payloadOffset()], s.mvtx->payloadSize(), &d[s.midx->payloadOffset()], s.midx->payloadSize(), s.header, g,
                             s.vinf ? &d[s.vinf->payloadOffset()] : nullptr, s.vinf ? s.vinf->payloadSize() : 0, s.mpal ? &pal : nullptr))
            return std::nullopt;
        return g;
    }
};

// ---------------------------------------------------------------- OUTL (cel outline edge lists)
// OTLH: ver, u16 numBatches, f32 vertScale, u8 isSkinned. OUTB batches: OUTA (ver, u16 numVerts, u16 numEdges, u8
// isSkinned), OUTV (s16 x3 big-endian per vertex, times vertScale / 32767), OUTE (u16 x4 per edge: the two end vertices
// and the third vertex of each adjacent triangle, for silhouette tests), OUTO (u8 x4 bone per vertex), OUTW (u8 x4
// weight per vertex).
struct OutlineInfo {
    uint16_t batches = 0;
    float vertScale = 0;
    bool skinned = false;
    uint32_t verts = 0, edges = 0;
    static OutlineInfo parse(const Bytes& d, const CookedChunk& outl) {
        OutlineInfo o;
        for (const auto& c : outl.children) {
            if (c.name() == "OTLH") {
                LeIn r(&d[c.payloadOffset()], c.payloadSize());
                r.u8(), o.batches = r.u16(), o.vertScale = r.f32(), o.skinned = r.u8();
            } else if (c.name() == "OUTB")
                for (const auto& k : c.children)
                    if (k.name() == "OUTA") {
                        LeIn r(&d[k.payloadOffset()], k.payloadSize());
                        r.u8(), o.verts += r.u16(), o.edges += r.u16();
                    }
        }
        return o;
    }
};

// ---------------------------------------------------------------- install codecs
// The blob header of all three: tag[4], u32 version 1, then the codec's own fields; everything little-endian.
inline void putLe(Bytes& b, uint32_t v, int bytes = 4) {
    for (int i = 0; i < bytes; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
inline void putLeF(Bytes& b, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    putLe(b, u);
}

// MVTX -> HVTX: 'HVTX', u32 1, u32 vertex count, u16 stride, u16 attribute count, attributes (usage, usageIndex, type,
// count, u16 offset, u16 0: 8 bytes each), then the vertex bytes with every attribute component little-endian (bytes
// no attribute covers, and anything after count x stride, as they are).
inline std::optional<Bytes> mvtxToHvtx(const Bytes& mvtx, const MeshHeader& h) {
    const uint32_t stride = h.stride(), nv = h.numVerts;
    if (!stride || uint64_t(stride) * nv > mvtx.size() || h.attrs.empty() || h.attrs.size() > 32) return std::nullopt;
    std::vector<int> covered(stride, 0);
    for (const auto& a : h.attrs) {
        if (a.stride != stride || !a.bytes() || a.offset + uint32_t(a.bytes()) > stride) return std::nullopt;
        for (int k = 0; k < a.bytes(); ++k)
            if (covered[a.offset + uint32_t(k)]++) return std::nullopt;  // overlapping attributes: keep the original
    }
    Bytes out;
    out.insert(out.end(), {'H', 'V', 'T', 'X'});
    putLe(out, 1), putLe(out, nv), putLe(out, stride, 2), putLe(out, uint32_t(h.attrs.size()), 2);
    for (const auto& a : h.attrs) out.insert(out.end(), {a.usage, a.usageIndex, a.type, a.count}), putLe(out, a.offset, 2), putLe(out, 0, 2);
    const size_t at = out.size();
    out.insert(out.end(), mvtx.begin(), mvtx.end());
    for (uint32_t i = 0; i < nv; ++i)
        for (const auto& a : h.attrs)
            for (int k = 0, u = a.swapUnit(); u > 1 && k < a.bytes(); k += u) {
                uint8_t* q = &out[at + size_t(i) * stride + a.offset + size_t(k)];
                std::reverse(q, q + u);
            }
    return out;
}
inline Bytes hvtxToMvtx(const Bytes& b) {
    if (b.size() < 16 || std::memcmp(b.data(), "HVTX", 4) != 0 || le32(&b[4]) != 1) throw std::runtime_error("not an HVTX blob");
    const uint32_t nv = le32(&b[8]), stride = le16(&b[12]), na = le16(&b[14]);
    const size_t at = 16 + size_t(na) * 8;
    if (at > b.size() || size_t(nv) * stride > b.size() - at) throw std::runtime_error("damaged HVTX blob");
    Bytes out(b.begin() + long(at), b.end());
    for (uint32_t ai = 0; ai < na; ++ai) {
        VertexAttr a;
        const uint8_t* r = &b[16 + 8 * ai];
        a.usage = r[0], a.usageIndex = r[1], a.type = r[2], a.count = r[3], a.offset = le16(r + 4);
        if (a.offset + uint32_t(a.bytes()) > stride) throw std::runtime_error("damaged HVTX layout");
        for (uint32_t i = 0; i < nv; ++i)
            for (int k = 0, u = a.swapUnit(); u > 1 && k < a.bytes(); k += u) {
                uint8_t* q = &out[size_t(i) * stride + a.offset + size_t(k)];
                std::reverse(q, q + u);
            }
    }
    return out;
}

// MIDX -> HIDX: 'HIDX', u32 1, u32 index count, u32 primitive type (0 = triangle list), u16 little-endian indices (an
// odd trailing byte as it is).
inline Bytes midxToHidx(const Bytes& m, uint32_t primitive = 0) {
    Bytes out{'H', 'I', 'D', 'X'};
    putLe(out, 1), putLe(out, uint32_t(m.size() / 2)), putLe(out, primitive);
    const size_t at = out.size();
    out.insert(out.end(), m.begin(), m.end());
    for (size_t o = 0; o + 1 < m.size(); o += 2) std::swap(out[at + o], out[at + o + 1]);
    return out;
}
inline Bytes hidxToMidx(const Bytes& b) {
    if (b.size() < 16 || std::memcmp(b.data(), "HIDX", 4) != 0 || le32(&b[4]) != 1) throw std::runtime_error("not an HIDX blob");
    Bytes out(b.begin() + 16, b.end());
    for (size_t o = 0; o + 1 < out.size(); o += 2) std::swap(out[o], out[o + 1]);
    return out;
}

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
inline HedgLayout hedgLayoutFor(const EdgeSegment& s, const MeshHeader& h) {
    HedgLayout l;
    const uint32_t nv = s.numVertexes, vectors = s.stream1Size() >= nv * 12u ? 3 : s.stream1Size() >= nv * 4u ? 1 : 0;
    if (vectors) l.flags |= 1;
    if (vectors == 3) l.flags |= 2;
    uint32_t rsx = 0;
    for (const auto& a : h.attrs) {
        if (a.usage == UsageColor && a.type == TypeUByteN && a.count == 4) l.flags |= 4, rsx += 4;
        else if (a.usage == UsageTexcoord && a.type == TypeHalf && a.count == 2 && a.usageIndex < 2) l.flags |= a.usageIndex ? 16 : 8, rsx += 4;
        else if (a.usage == UsageColor || a.usage == UsageTexcoord) rsx += 1000000;  // a layout this codec does not handle
    }
    if (rsx && s.rsxOnlyVertexesSize < nv * rsx) l.flags &= ~(4u | 8u | 16u);
    if (s.skinSize() >= nv * 8u) l.flags |= 32;
    return l;
}
inline std::optional<Bytes> medgToHedg(const Bytes& m, const MeshHeader& h) {
    const auto g = EdgeGeometry::parse(m.data(), m.size());
    if (!g) return std::nullopt;
    HedgLayout lay;
    bool first = true;
    for (const auto& s : g->segments) {
        if (s.inputVertexFormatId != 7) return std::nullopt;
        const HedgLayout l = hedgLayoutFor(s, h);
        if (!first && l.flags != lay.flags) return std::nullopt;
        lay = l, first = false;
    }
    uint32_t rsxStride = ((lay.flags & 4) ? 4 : 0) + ((lay.flags & 8) ? 4 : 0) + ((lay.flags & 16) ? 4 : 0);
    // the colour / uv order inside the RSX-only stream follows the MHDR declaration
    std::vector<std::pair<uint32_t, int>> rsxOrder;  // (offset in the RSX stream, 0 colour / 1 uv0 / 2 uv1)
    {
        uint32_t o = 0;
        for (const auto& a : h.attrs)
            if (a.usage == UsageColor || a.usage == UsageTexcoord) rsxOrder.push_back({o, a.usage == UsageColor ? 0 : 1 + a.usageIndex}), o += uint32_t(a.bytes());
        // the vertex keeps colour, uv0, uv1 in that order: other declaration orders stay original
        for (size_t i = 1; i < rsxOrder.size(); ++i)
            if (rsxOrder[i].second <= rsxOrder[i - 1].second) return std::nullopt;
    }
    const uint32_t vectors = (lay.flags & 2) ? 3 : (lay.flags & 1) ? 1 : 0, stride = lay.stride();
    Bytes palette, indexBuf, vertexBuf, residual, segTable;
    uint32_t totalV = 0, totalI = 0, palN = 0;
    auto raw = [&](uint32_t from, uint32_t to) {
        putLe(residual, to - from);
        residual.insert(residual.end(), m.begin() + from, m.begin() + to);
    };
    for (const auto& s : g->segments) {
        const uint32_t nv = s.numVertexes;
        const auto idx = edgeDecompressIndexes(&m[s.indexesAt], s.indexesSizes[0], s.numIndexes, nv);
        if (!idx || s.spuVertexesSizes[0] < nv * 4u) return std::nullopt;
        putLe(segTable, totalV), putLe(segTable, nv), putLe(segTable, totalI), putLe(segTable, uint32_t(idx->size()));
        putLe(segTable, palN), putLe(segTable, s.localMatrixCount()), putLe(segTable, 0), putLe(segTable, 0);
        for (uint32_t l = 0; l < s.localMatrixCount(); ++l) putLe(palette, uint32_t(std::max(0, s.sourceMatrix(uint8_t(l)))), 2);
        palN += s.localMatrixCount();
        for (uint16_t i : *idx) putLe(indexBuf, i, 2);
        totalI += uint32_t(idx->size());
        // vertices
        const size_t vb = vertexBuf.size();
        vertexBuf.resize(vb + size_t(nv) * stride);
        for (uint32_t i = 0; i < nv; ++i) {
            uint8_t* v = &vertexBuf[vb + size_t(i) * stride];
            uint32_t o = 0;
            auto w32 = [&](uint32_t x) { v[o] = uint8_t(x), v[o + 1] = uint8_t(x >> 8), v[o + 2] = uint8_t(x >> 16), v[o + 3] = uint8_t(x >> 24), o += 4; };
            w32(be32(&m[s.stream0At + 4 * i]));
            for (uint32_t k = 0; k < vectors; ++k) w32(be32(&m[s.stream1At + 4 * (vectors * i + k)]));
            if (lay.flags & (4 | 8 | 16)) {
                const uint8_t* q = &m[s.rsxAt + size_t(rsxStride) * i];
                for (int part = 0; part < 3; ++part) {
                    if (!(lay.flags & (4u << part))) continue;
                    for (const auto& [ro, what] : rsxOrder)
                        if (what == part) {
                            if (part == 0) std::memcpy(v + o, q + ro, 4);
                            else v[o] = q[ro + 1], v[o + 1] = q[ro], v[o + 2] = q[ro + 3], v[o + 3] = q[ro + 2];
                        }
                    o += 4;
                }
            }
            if (lay.flags & 32) {
                const uint8_t* q = &m[s.skinAt + 8 * i];
                for (int k = 0; k < 4; ++k) v[o + uint32_t(k)] = q[2 * k], v[o + 4 + uint32_t(k)] = q[2 * k + 1];
                o += 8;
            }
        }
        totalV += nv;
        // residual: header, compressed indexes (+ padding), stream tails, padding, 2nd skin stream, RSX tail
        raw(s.headerAt, s.stream0At);
        raw(s.stream0At + nv * 4, s.stream1At);
        raw(s.stream1At + nv * 4 * vectors, s.skinAt);
        raw(s.skinAt + ((lay.flags & 32) ? nv * 8 : 0), s.rsxAt);
        raw(s.rsxAt + ((lay.flags & (4 | 8 | 16)) ? nv * rsxStride : 0), s.end);
    }
    Bytes out{'H', 'E', 'D', 'G'};
    putLe(out, 1), putLe(out, uint32_t(g->segments.size())), putLe(out, stride), putLe(out, lay.flags), putLeF(out, h.vtxScale);
    putLe(out, totalV), putLe(out, totalI), putLe(out, uint32_t(residual.size())), putLe(out, uint32_t(m.size()));
    out.insert(out.end(), segTable.begin(), segTable.end());
    out.insert(out.end(), palette.begin(), palette.end());
    while (out.size() % 4) out.push_back(0);
    out.insert(out.end(), indexBuf.begin(), indexBuf.end());
    while (out.size() % 4) out.push_back(0);
    out.insert(out.end(), vertexBuf.begin(), vertexBuf.end());
    out.insert(out.end(), residual.begin(), residual.end());
    return out;
}
// the parsed view of an HEDG blob (what the runtime reads)
struct Hedg {
    uint32_t segments = 0, stride = 0, flags = 0, totalVertexes = 0, totalIndexes = 0, residualSize = 0, originalSize = 0;
    float scale = 1;
    struct Seg {
        uint32_t firstVertex, vertexCount, firstIndex, indexCount, firstPalette, paletteCount;
    };
    std::vector<Seg> segs;
    size_t paletteAt = 0, indexAt = 0, vertexAt = 0, residualAt = 0;
    static Hedg parse(const Bytes& b) {
        if (b.size() < 40 || std::memcmp(b.data(), "HEDG", 4) != 0 || le32(&b[4]) != 1) throw std::runtime_error("not an HEDG blob");
        Hedg h;
        h.segments = le32(&b[8]), h.stride = le32(&b[12]), h.flags = le32(&b[16]);
        std::memcpy(&h.scale, &b[20], 4);
        h.totalVertexes = le32(&b[24]), h.totalIndexes = le32(&b[28]), h.residualSize = le32(&b[32]), h.originalSize = le32(&b[36]);
        size_t o = 40;
        uint32_t pal = 0;
        if (h.segments > 256 || o + size_t(h.segments) * 32 > b.size()) throw std::runtime_error("damaged HEDG blob");
        for (uint32_t i = 0; i < h.segments; ++i, o += 32) {
            Seg s{le32(&b[o]), le32(&b[o + 4]), le32(&b[o + 8]), le32(&b[o + 12]), le32(&b[o + 16]), le32(&b[o + 20])};
            pal = std::max(pal, s.firstPalette + s.paletteCount);
            h.segs.push_back(s);
        }
        h.paletteAt = o;
        o += size_t(pal) * 2;
        o = (o + 3) & ~size_t(3);
        h.indexAt = o;
        o += size_t(h.totalIndexes) * 2;
        o = (o + 3) & ~size_t(3);
        h.vertexAt = o;
        o += size_t(h.totalVertexes) * h.stride;
        h.residualAt = o;
        if (o + h.residualSize != b.size() || HedgLayout{h.flags}.stride() != h.stride) throw std::runtime_error("damaged HEDG blob");
        return h;
    }
};
inline Bytes hedgToMedg(const Bytes& b) {
    const Hedg h = Hedg::parse(b);
    Bytes m;
    m.reserve(h.originalSize);
    putLe(m, h.segments);
    size_t r = h.residualAt;
    auto raw = [&]() {
        if (r + 4 > b.size()) throw std::runtime_error("damaged HEDG residual");
        const uint32_t n = le32(&b[r]);
        if (r + 4 + n > b.size()) throw std::runtime_error("damaged HEDG residual");
        m.insert(m.end(), b.begin() + long(r + 4), b.begin() + long(r + 4 + n));
        r += 4 + n;
    };
    const uint32_t vectors = (h.flags & 2) ? 3 : (h.flags & 1) ? 1 : 0;
    for (const auto& s : h.segs) {
        raw();  // header + compressed indexes (+ padding)
        const uint8_t* vb = &b[h.vertexAt + size_t(s.firstVertex) * h.stride];
        auto at = [&](uint32_t i, uint32_t o) { return vb + size_t(i) * h.stride + o; };
        for (uint32_t i = 0; i < s.vertexCount; ++i) {
            const uint8_t* q = at(i, 0);
            m.insert(m.end(), {q[3], q[2], q[1], q[0]});
        }
        raw();
        for (uint32_t i = 0; i < s.vertexCount; ++i)
            for (uint32_t k = 0; k < vectors; ++k) {
                const uint8_t* q = at(i, 4 + 4 * k);
                m.insert(m.end(), {q[3], q[2], q[1], q[0]});
            }
        raw();
        uint32_t o = 4 + 4 * vectors;
        const uint32_t rsxO = o;
        if (h.flags & 4) o += 4;
        if (h.flags & 8) o += 4;
        if (h.flags & 16) o += 4;
        if (h.flags & 32)
            for (uint32_t i = 0; i < s.vertexCount; ++i) {
                const uint8_t* q = at(i, o);
                for (int k = 0; k < 4; ++k) m.push_back(q[k]), m.push_back(q[4 + k]);
            }
        raw();
        if (h.flags & (4 | 8 | 16))
            for (uint32_t i = 0; i < s.vertexCount; ++i) {
                uint32_t q = rsxO;
                if (h.flags & 4) m.insert(m.end(), at(i, q), at(i, q) + 4), q += 4;
                for (uint32_t uvBit : {8u, 16u})
                    if (h.flags & uvBit) {
                        const uint8_t* u = at(i, q);
                        m.insert(m.end(), {u[1], u[0], u[3], u[2]});
                        q += 4;
                    }
            }
        raw();
    }
    if (m.size() != h.originalSize) throw std::runtime_error("HEDG rebuild size mismatch");
    return m;
}

}  // namespace hp
