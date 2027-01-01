#include "mesh_container.h"

#include "cooked.h"

namespace hp {

namespace {

std::optional<SubMesh> readSubMesh(std::span<const uint8_t> raw, const CookedChunk& chunk) {
    SubMesh mesh;
    bool hasHeader = false;
    for (const auto& leaf : chunk.children) {
        const auto tag = leaf.name();
        if (tag == "MHDR") {
            const auto bytes = leaf.inlinePayload(raw);
            auto header = MeshHeader::parse(bytes.data(), bytes.size());
            if (!header) return std::nullopt;
            mesh.header = std::move(*header);
            hasHeader = true;
        } else if (tag == "MVTX") {
            mesh.mvtx = &leaf;
        } else if (tag == "MIDX") {
            mesh.midx = &leaf;
        } else if (tag == "MEDG") {
            mesh.medg = &leaf;
        } else if (tag == "VINF") {
            mesh.vinf = &leaf;
        } else if (tag == "MPAL") {
            mesh.mpal = &leaf;
        }
    }
    if (!hasHeader) return std::nullopt;
    if (mesh.medg && mesh.medg->codec == 0) {
        const auto bytes = mesh.medg->inlinePayload(raw);
        mesh.edge = EdgeGeometry::parse(bytes.data(), bytes.size());
    }
    return mesh;
}

}  // namespace

std::optional<MeshItem> MeshItem::parse(std::span<const uint8_t> raw, const CookedChunk& mesh) {
    MeshItem item;
    for (const auto& child : mesh.children) {
        const auto tag = child.name();
        if (tag == "MSHH") {
            const auto bytes = child.inlinePayload(raw);
            item.header = MeshItemHeader::parse(bytes.data(), bytes.size());
        } else if (tag == "OUTL") {
            item.outlines.push_back(&child);
        } else if (tag == "SMSH") {
            auto subMesh = readSubMesh(raw, child);
            if (!subMesh) return std::nullopt;
            item.subMeshes.push_back(std::move(*subMesh));
        }
    }
    return item;
}

std::vector<uint16_t> readMeshPalette(std::span<const uint8_t> bytes) {
    std::vector<uint16_t> palette;
    while (bytes.size() >= 2) {
        const uint16_t bone = le16(bytes.data());
        if (bone < 256) palette.push_back(bone);
        bytes = bytes.subspan(2);
    }
    return palette;
}

}  // namespace hp
