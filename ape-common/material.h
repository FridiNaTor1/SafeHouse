#pragma once

#include "record_reader.h"

#include <optional>
#include <span>

namespace hp {

struct TextureHeader {
    uint8_t version = 0;
    uint32_t nameHash = 0;
    uint16_t width = 0, height = 0;
    uint8_t depth = 0, bpp = 0, type = 0;
    std::string name;
    uint32_t packBufOfst = 0, packBufSize = 0;

    // TXRH. The cursor also reports short records to inspection callers.
    static TextureHeader read(LeIn& reader);
};

struct MaterialHeader {
    uint8_t version = 0, blendMode = 0, cullMode = 0, flags = 0;
    uint8_t clampModeU = 0, clampModeV = 0, sortLayer = 0, envMapType = 0, envMapBlendMode = 0;
    uint32_t diffuseHash = 0, envMapHash = 0, normalMapHash = 0, specularMapHash = 0, decalMapHash = 0;
    uint32_t nameHash = 0, shaderTypeHash = 0;
    std::string name;
    std::array<uint8_t, 4> diffuseColor{255, 255, 255, 255}, specColor{};
    float specPower = 0;
    std::vector<uint32_t> extra;  // shader parameters stored as words

    // MTLH versions 2–4, followed by shader parameters and optional alignment bytes.
    static std::optional<MaterialHeader> parse(std::span<const uint8_t> payload);
};

struct MaterialAnimation {
    uint8_t version = 0;
    float speed = 0, steps = 0, limit = 0;
    float delayMin = 0, delayMax = 0, playTime = 0;
    float uOffset = 0, vOffset = 0;
    uint8_t mode = 0, channel = 0, flags = 0;

    // MTLC. Reads one channel and leaves any trailing padding in the cursor.
    static MaterialAnimation read(LeIn& reader);
};

}  // namespace hp
