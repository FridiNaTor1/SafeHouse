#include "mesh.h"

namespace hp {

std::optional<MeshBuffers> readPlainMesh(const MeshHeader& h,
    std::span<const uint8_t> vertices, MeshBufferFormat vertexFormat,
    std::span<const uint8_t> indices, MeshBufferFormat indexFormat,
    std::span<const uint8_t> vinf, std::span<const uint16_t> palette) {
    const bool rawVertices = vertexFormat == MeshBufferFormat::Raw;
    if (!rawVertices) {
        // HVTX v1 has a 16-byte header followed by 8 bytes per declaration entry.
        if (vertices.size() < 16 || std::memcmp(vertices.data(), "HVTX", 4) != 0 || le32(vertices.data() + 4) != 1)
            return std::nullopt;
        const size_t offset = 16 + size_t(le16(vertices.data() + 14)) * 8;
        if (offset > vertices.size() || le32(vertices.data() + 8) != h.numVerts || le16(vertices.data() + 12) != h.stride())
            return std::nullopt;
        vertices = vertices.subspan(offset);
    }
    const bool rawIndices = indexFormat == MeshBufferFormat::Raw;
    if (!rawIndices) {
        if (indices.size() < 16 || std::memcmp(indices.data(), "HIDX", 4) != 0 || le32(indices.data() + 4) != 1)
            return std::nullopt;
        const size_t count = le32(indices.data() + 8);
        indices = indices.subspan(16);
        if (count > indices.size() / 2) return std::nullopt;
        indices = indices.first(count * 2);
    }

    const uint32_t stride = h.stride(), nv = h.numVerts;
    const auto* pos = h.find(UsagePosition);
    if (!stride || !pos || size_t(stride) * nv > vertices.size() || pos->count < 3) return std::nullopt;
    for (const auto& attr : h.attrs) {
        const uint32_t width = uint32_t(attr.bytes());
        if (!width || attr.offset > stride || width > stride - attr.offset) return std::nullopt;
    }

    const auto* nrm = h.find(UsageNormal);
    const auto* tan = h.find(UsageTangent);
    const auto* bin = h.find(UsageBinormal);
    const auto* col = h.find(UsageColor);
    const auto* uv0 = h.find(UsageTexcoord, 0);
    const auto* uv1 = h.find(UsageTexcoord, 1);
    const auto* bw = h.find(UsageBlendWeight);
    const auto* bi = h.find(UsageBlendIndices);
    const bool skinVinf = !vinf.empty() && vinf.size() >= size_t(nv) * 8;
    const bool skinInline = !skinVinf && bw && bi;
    auto componentsFit = [](const VertexAttr* attr, int count) {
        return !attr || attr->type == TypePacked || attr->count >= count;
    };
    auto bytesFit = [](const VertexAttr* attr) { return !attr || attr->bytes() >= 4; };
    if (!componentsFit(nrm, 3) || !componentsFit(tan, 3) || !componentsFit(bin, 3) ||
        !componentsFit(uv0, 2) || !componentsFit(uv1, 2) || !bytesFit(col) ||
        (skinInline && (!bytesFit(bw) || !bytesFit(bi))))
        return std::nullopt;

    MeshBuffers mesh;
    const size_t indexCount = std::min<size_t>(h.numIndices, indices.size() / 2);
    const size_t triangleIndices = indexCount - indexCount % 3;
    mesh.idx.reserve(triangleIndices);
    for (size_t k = 0; k < triangleIndices; ++k) {
        const uint8_t* encoded = indices.data() + 2 * k;
        const uint16_t index = rawIndices ? be16(encoded) : le16(encoded);
        if (index >= nv) return std::nullopt;
        mesh.idx.push_back(index);
    }

    mesh.normal = nrm != nullptr;
    mesh.tangent = tan != nullptr;
    mesh.colour = col != nullptr;
    mesh.uv0 = uv0 != nullptr;
    mesh.uv1 = uv1 != nullptr;
    mesh.skinned = nv && (skinVinf || skinInline);
    const float scale = (pos->type == TypeShortN || pos->type == TypeShortN2) ? h.vtxScale : 1.0f;
    // Colours and inline skin data use their original bytes even when HVTX swapped the containing words.
    auto rawByte = [rawVertices](const uint8_t* v, const VertexAttr& attr, int k) {
        const int unit = attr.swapUnit();
        const int offset = rawVertices || unit <= 1 ? k : (k / unit) * unit + (unit - 1 - k % unit);
        return v[attr.offset + uint32_t(offset)];
    };

    mesh.v.resize(nv);
    for (uint32_t i = 0; i < nv; ++i) {
        const uint8_t* v = vertices.data() + size_t(i) * stride;
        MeshVertex& out = mesh.v[i];
        for (int k = 0; k < 3; ++k) {
            out.pos[k] = vtxComponent(v, *pos, k, rawVertices) * scale;
            if (nrm) out.nrm[k] = vtxComponent(v, *nrm, k, rawVertices);
            if (tan) out.tan[k] = vtxComponent(v, *tan, k, rawVertices);
            if (bin) out.bin[k] = vtxComponent(v, *bin, k, rawVertices);
        }
        for (int k = 0; k < 2; ++k) {
            if (uv0) out.uv0[k] = vtxComponent(v, *uv0, k, rawVertices);
            if (uv1) out.uv1[k] = vtxComponent(v, *uv1, k, rawVertices);
        }
        for (int k = 0; k < 4; ++k) {
            out.col[k] = col ? rawByte(v, *col, k) : 255;
            if (skinVinf || skinInline) {
                const uint16_t bone = skinVinf ? vinf[8 * i + k] : rawByte(v, *bi, k);
                const uint8_t weight = skinVinf ? vinf[8 * i + 4 + k] : rawByte(v, *bw, k);
                out.bidx[k] = float(bone < palette.size() ? palette[bone] : bone);
                out.bwgt[k] = weight / 255.0f;
            }
        }
    }
    return mesh;
}

}  // namespace hp
