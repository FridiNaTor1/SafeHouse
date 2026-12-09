#pragma once

#include "record_reader.h"

namespace hp {

struct Cooked;
struct CookedChunk;

// OTLH and OUTA use the cooked format's little-endian record layout.
struct OutlineHeader {
    uint8_t version = 0;
    uint16_t numBatches = 0;
    float vertScale = 0;
    uint8_t isSkinned = 0;

    static OutlineHeader read(LeIn& reader);
};

struct OutlineBatchHeader {
    uint8_t version = 0;
    uint16_t numVerts = 0;
    uint16_t numEdges = 0;
    uint8_t isSkinned = 0;

    static OutlineBatchHeader read(LeIn& reader);
};

struct OutlineBatch {
    std::vector<std::array<float, 3>> vertices;
    // Two endpoints followed by the opposite vertex from each adjacent face.
    std::vector<std::array<uint16_t, 4>> edges;
    std::vector<std::array<uint8_t, 4>> bones, weights;
    int maxBone = -1;
};

struct Outline {
    OutlineHeader header;
    std::vector<OutlineBatch> batches;
};

Outline readOutline(const Cooked& cooked, const CookedChunk& outline);

}  // namespace hp
