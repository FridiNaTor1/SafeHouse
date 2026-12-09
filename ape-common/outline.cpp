#include "outline.h"

#include "cooked.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>

namespace hp {

OutlineHeader OutlineHeader::read(LeIn& reader) {
    return {reader.u8(), reader.u16(), reader.f32(), reader.u8()};
}

OutlineBatchHeader OutlineBatchHeader::read(LeIn& reader) {
    return {reader.u8(), reader.u16(), reader.u16(), reader.u8()};
}

namespace {

std::span<const uint8_t> batchPayload(const Cooked& cooked, const CookedChunk& batch, std::string_view tag, Bytes& storage) {
    const auto& chunks = batch.children;
    const auto chunk = std::find_if(chunks.rbegin(), chunks.rend(), [tag](const CookedChunk& child) { return child.name() == tag; });
    return chunk == chunks.rend() ? std::span<const uint8_t>{} : cooked.payloadView(*chunk, storage);
}

bool readEdges(std::span<const uint8_t> bytes, uint16_t numVerts, bool bigEndian, OutlineBatch& geometry) {
    const auto readIndex = bigEndian ? be16 : le16;
    for (auto& edge : geometry.edges) {
        for (auto& index : edge) {
            index = readIndex(bytes.data());
            if (index >= numVerts) return false;
            bytes = bytes.subspan(2);
        }
    }
    return true;
}

std::optional<OutlineBatch> readBatch(const Cooked& cooked, const CookedChunk& batch, float scale) {
    OutlineBatchHeader header;
    for (const auto& child : batch.children) {
        if (child.name() != "OUTA") continue;
        Bytes storage;
        const auto bytes = cooked.payloadView(child, storage);
        // The geometry counts are usable even when the skin flag is absent.
        if (bytes.size() < 5) continue;
        LeIn reader(bytes.data(), bytes.size());
        header = OutlineBatchHeader::read(reader);
    }
    if (!header.numVerts || !header.numEdges) return std::nullopt;

    Bytes vertexStorage, edgeStorage;
    const auto vertices = batchPayload(cooked, batch, "OUTV", vertexStorage);
    const auto edges = batchPayload(cooked, batch, "OUTE", edgeStorage);
    if (vertices.size() < size_t(header.numVerts) * 6 || edges.size() < size_t(header.numEdges) * 8) return std::nullopt;

    OutlineBatch geometry;
    geometry.edges.resize(header.numEdges);
    // Prefer the native big-endian indices when both readings fit.
    if (!readEdges(edges, header.numVerts, true, geometry) && !readEdges(edges, header.numVerts, false, geometry))
        return std::nullopt;

    geometry.vertices.resize(header.numVerts);
    for (size_t i = 0; i < geometry.vertices.size(); ++i)
        for (size_t axis = 0; axis < 3; ++axis)
            geometry.vertices[i][axis] = float(int16_t(be16(vertices.data() + 6 * i + 2 * axis))) * scale / 32767.0f;

    Bytes boneStorage, weightStorage;
    const auto bones = batchPayload(cooked, batch, "OUTO", boneStorage);
    const auto weights = batchPayload(cooked, batch, "OUTW", weightStorage);
    // Keep the silhouette when either skin stream is missing or incomplete.
    const size_t skinSize = size_t(header.numVerts) * 4;
    if (bones.size() >= skinSize && weights.size() >= skinSize) {
        geometry.bones.resize(header.numVerts);
        geometry.weights.resize(header.numVerts);
        for (size_t i = 0; i < geometry.bones.size(); ++i) {
            for (size_t slot = 0; slot < 4; ++slot) {
                geometry.bones[i][slot] = bones[4 * i + slot];
                geometry.weights[i][slot] = weights[4 * i + slot];
                if (geometry.weights[i][slot]) geometry.maxBone = std::max(geometry.maxBone, int(geometry.bones[i][slot]));
            }
        }
    }
    return geometry;
}

}  // namespace

Outline readOutline(const Cooked& cooked, const CookedChunk& outline) {
    Outline result;
    for (const auto& child : outline.children) {
        if (child.name() == "OTLH") {
            Bytes storage;
            const auto bytes = cooked.payloadView(child, storage);
            LeIn reader(bytes.data(), bytes.size());
            const auto header = OutlineHeader::read(reader);
            if (!reader.bad) result.header = header;
        } else if (child.name() == "OUTB" && std::isfinite(result.header.vertScale) && result.header.vertScale > 0) {
            if (auto batch = readBatch(cooked, child, result.header.vertScale)) result.batches.push_back(std::move(*batch));
        }
    }
    return result;
}

}  // namespace hp
