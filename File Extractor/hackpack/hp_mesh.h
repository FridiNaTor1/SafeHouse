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

#include "../../ape-common/mesh_geometry.h"
#include "hp_formats.h"

namespace hp {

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
