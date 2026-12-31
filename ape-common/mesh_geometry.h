#pragma once

#include "cooked.h"
#include "mesh_container.h"

#include <bit>
#include <cmath>

namespace hp {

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

// Raw MEDG segment streams -> geometry (appended; indices offset by the vertices already there)
inline bool decodeEdgeSegment(const uint8_t* p, const EdgeSegment& s, const MeshHeader& h, MeshGeometry& g) {
    const bool floatPositions = s.inputVertexFormatId == 0;
    if (!floatPositions && s.inputVertexFormatId != 7) return false;
    const uint32_t nv = s.numVertexes, base = uint32_t(g.pos.size());
    if (floatPositions ? s.stream0Size() < nv * 12u : s.spuVertexesSizes[0] < nv * 4u) return false;
    const auto idx = edgeDecompressIndexes(p + s.indexesAt, s.indexesSizes[0], s.numIndexes, nv);
    if (!idx) return false;
    if (floatPositions) {
        // Format 0 stores XYZ in model units. Its DMA blocks are consecutive.
        for (uint32_t i = 0; i < nv; ++i) {
            const uint8_t* q = p + s.stream0At + 12 * i;
            const float x = std::bit_cast<float>(be32(q));
            const float y = std::bit_cast<float>(be32(q + 4));
            const float z = std::bit_cast<float>(be32(q + 8));
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
                g.pos.resize(base);
                return false;
            }
            g.pos.push_back({x, y, z});
        }
    } else {
        for (uint32_t i = 0; i < nv; ++i) {
            auto v = unpackX11Y11Z10N(be32(p + s.stream0At + 4 * i));
            g.pos.push_back({v[0] * h.vtxScale, v[1] * h.vtxScale, v[2] * h.vtxScale});
        }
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

// Adapt raw mesh data to the per-attribute streams used by the glTF exporter.
inline bool decodePlainMesh(const uint8_t* vtx, size_t vtxSize, const uint8_t* idx, size_t idxSize, const MeshHeader& h, MeshGeometry& g,
                            const uint8_t* vinf = nullptr, size_t vinfSize = 0, const std::vector<uint16_t>* palette = nullptr) {
    const auto mesh = readPlainMesh(h, {vtx, vtxSize}, MeshBufferFormat::Raw, {idx, idxSize}, MeshBufferFormat::Raw,
                                   {vinf, vinfSize}, palette ? std::span<const uint16_t>(*palette) : std::span<const uint16_t>{});
    if (!mesh) return false;

    const uint32_t base = uint32_t(g.pos.size());
    const bool binormal = h.find(UsageBinormal) != nullptr;
    for (const auto& vertex : mesh->v) {
        g.pos.push_back({vertex.pos[0], vertex.pos[1], vertex.pos[2]});
        if (mesh->normal) g.nrm.push_back({vertex.nrm[0], vertex.nrm[1], vertex.nrm[2]});
        if (mesh->tangent) g.tan.push_back({vertex.tan[0], vertex.tan[1], vertex.tan[2]});
        if (binormal) g.bin.push_back({vertex.bin[0], vertex.bin[1], vertex.bin[2]});
        if (mesh->colour) g.col.push_back({vertex.col[0], vertex.col[1], vertex.col[2], vertex.col[3]});
        if (mesh->uv0) g.uv[0].push_back({vertex.uv0[0], vertex.uv0[1]});
        if (mesh->uv1) g.uv[1].push_back({vertex.uv1[0], vertex.uv1[1]});
        if (mesh->skinned) {
            g.joints.push_back({uint16_t(vertex.bidx[0]), uint16_t(vertex.bidx[1]), uint16_t(vertex.bidx[2]), uint16_t(vertex.bidx[3])});
            g.weights.push_back({vertex.bwgt[0], vertex.bwgt[1], vertex.bwgt[2], vertex.bwgt[3]});
        }
    }
    for (const uint32_t index : mesh->idx) g.indices.push_back(base + index);
    return true;
}

// Decode original chunk payloads for the glTF exporter and the raw Agl path.
inline std::optional<MeshGeometry> decodeRawMesh(std::span<const uint8_t> raw, const SubMesh& subMesh) {
    MeshGeometry geometry;
    geometry.material = subMesh.header.materialHash;
    if (subMesh.medg) {
        const auto bytes = subMesh.medg->inlinePayload(raw);
        if (!subMesh.edge || bytes.empty()) return std::nullopt;
        for (const auto& segment : subMesh.edge->segments)
            if (!decodeEdgeSegment(bytes.data(), segment, subMesh.header, geometry)) return std::nullopt;
        return geometry;
    }
    if (!subMesh.mvtx || !subMesh.midx) return std::nullopt;
    const auto vertices = subMesh.mvtx->inlinePayload(raw);
    const auto indices = subMesh.midx->inlinePayload(raw);
    const auto skin = subMesh.vinf ? subMesh.vinf->inlinePayload(raw) : std::span<const uint8_t>{};
    const auto palette = subMesh.mpal ? readMeshPalette(subMesh.mpal->inlinePayload(raw)) : std::vector<uint16_t>{};
    if (!decodePlainMesh(vertices.data(), vertices.size(), indices.data(), indices.size(), subMesh.header, geometry,
                         skin.data(), skin.size(), subMesh.mpal ? &palette : nullptr))
        return std::nullopt;
    return geometry;
}

}  // namespace hp
