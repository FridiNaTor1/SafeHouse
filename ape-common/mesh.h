#pragma once

#include "record_reader.h"

#include <optional>
#include <span>

namespace hp {

// IEEE half -> float (vertex attributes)
inline float halfToFloat(uint16_t h) {
    const uint32_t s = uint32_t(h >> 15) << 31, e = (h >> 10) & 31, m = h & 0x3FF;
    uint32_t f;
    if (e == 0) {
        if (!m) f = s;
        else {
            int ee = -1;
            uint32_t mm = m;
            do ++ee, mm <<= 1;
            while (!(mm & 0x400));
            f = s | uint32_t(127 - 15 - ee) << 23 | (mm & 0x3FF) << 13;
        }
    } else if (e == 31) f = s | 0x7F800000 | m << 13;
    else f = s | (e + 112) << 23 | m << 13;
    float out;
    std::memcpy(&out, &f, 4);
    return out;
}
// ---------------------------------------------------------------- vertex declaration (MHDR attribute records)
// D3D-style declaration usages map to RSX attribute slots (POSITION 0,
// BLENDWEIGHT 1, BLENDINDICES 7, NORMAL 2, TEXCOORDn 8+n, TANGENT 14, BINORMAL 15, COLOR 3).
enum VtxUsage : uint8_t {
    UsagePosition = 0, UsageBlendWeight = 1, UsageBlendIndices = 2, UsageNormal = 3, UsagePSize = 4, UsageTexcoord = 5,
    UsageTangent = 6, UsageBinormal = 7, UsageTessFactor = 8, UsageColor = 9,
};
// The type and component count select an RSX vertex format (CELL_GCM_VERTEX_*).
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

// Interleaved CPU vertex data shared by the plain mesh reader and the renderer.
struct MeshVertex {
    float pos[3];
    float nrm[3];
    uint8_t col[4];
    float uv0[2];
    float uv1[2];
    float tan[3];
    float bin[3];
    float bidx[4];
    float bwgt[4];
};

struct MeshBuffers {
    std::vector<MeshVertex> v;
    std::vector<uint32_t> idx;
    bool normal = false, tangent = false, colour = false, uv0 = false, uv1 = false, skinned = false;
};

enum class MeshBufferFormat { Raw, Installed };

// MVTX/HVTX and MIDX/HIDX can be mixed when an installer leaves one stream raw.
std::optional<MeshBuffers> readPlainMesh(const MeshHeader& header,
    std::span<const uint8_t> vertices, MeshBufferFormat vertexFormat,
    std::span<const uint8_t> indices, MeshBufferFormat indexFormat,
    std::span<const uint8_t> vinf = {}, std::span<const uint16_t> palette = {});

}  // namespace hp
