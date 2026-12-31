#include "material.h"

namespace hp {

TextureHeader TextureHeader::read(LeIn& reader) {
    TextureHeader texture;
    texture.version = reader.u8();
    texture.nameHash = reader.u32();
    texture.width = reader.u16();
    texture.height = reader.u16();
    texture.depth = reader.u8();
    texture.bpp = reader.u8();
    texture.type = reader.u8();
    texture.name = reader.name32();
    texture.packBufOfst = reader.u32();
    texture.packBufSize = reader.u32();
    return texture;
}

std::optional<MaterialHeader> MaterialHeader::parse(std::span<const uint8_t> payload) {
    LeIn reader(payload.data(), payload.size());
    MaterialHeader material;
    material.version = reader.u8();
    const auto readCommon = [&] {
        material.nameHash = reader.u32();
        material.name = reader.name32();
        material.blendMode = reader.u8();
        material.cullMode = reader.u8();
        material.flags = reader.u8();
        material.diffuseColor = reader.raw4();
        material.specColor = reader.raw4();
        material.specPower = reader.f32();
    };

    switch (material.version) {
        case 2:
            readCommon();
            material.diffuseHash = reader.u32();
            material.clampModeU = reader.u8();
            material.clampModeV = reader.u8();
            material.envMapHash = reader.u32();
            material.envMapType = reader.u8();
            material.envMapBlendMode = reader.u8();
            material.normalMapHash = reader.u32();
            material.specularMapHash = reader.u32();
            material.decalMapHash = reader.u32();
            break;
        case 3:
        case 4:
            material.diffuseHash = reader.u32();
            material.envMapHash = reader.u32();
            material.normalMapHash = reader.u32();
            material.specularMapHash = reader.u32();
            material.decalMapHash = reader.u32();
            readCommon();
            material.clampModeU = reader.u8();
            material.clampModeV = reader.u8();
            if (material.version == 4) material.sortLayer = reader.u8();
            material.envMapType = reader.u8();
            material.envMapBlendMode = reader.u8();
            material.shaderTypeHash = reader.u32();
            break;
        default:
            return std::nullopt;
    }
    if (reader.bad) return std::nullopt;
    while (reader.left() >= 4) material.extra.push_back(reader.u32());
    return material;
}

MaterialAnimation MaterialAnimation::read(LeIn& reader) {
    MaterialAnimation animation;
    animation.version = reader.u8();
    animation.speed = reader.f32();
    animation.steps = reader.f32();
    animation.limit = reader.f32();
    animation.delayMin = reader.f32();
    animation.delayMax = reader.f32();
    animation.playTime = reader.f32();
    animation.uOffset = reader.f32();
    animation.vOffset = reader.f32();
    animation.mode = reader.u8();
    animation.channel = reader.u8();
    animation.flags = reader.u8();
    return animation;
}

}  // namespace hp
