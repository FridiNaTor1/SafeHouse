#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace hp {

// CellGtf (big-endian): u32 version (0x020101ff or 0x01040100), u32 size, u32 count; per texture u32 id, u32 offset, u32 size and
// a CellGcmTexture: u8 format, u8 mipmaps, u8 dimension, u8 cubemap, u32 remap, u16 width, u16 height, u16 depth,
// u8 location, u8 pad, u32 pitch, u32 offset. Format & 0x9F: 0x81 B8, 0x82 A1R5G5B5, 0x83 A4R4G4B4, 0x84 R5G6B5,
// 0x85 A8R8G8B8, 0x86 DXT1, 0x87 DXT3, 0x88 DXT5, 0x8B G8B8, ...; flag 0x20 = linear (else swizzled), 0x40 = unnormalised.
struct GtfTexture {
    uint8_t format = 0, mipmaps = 1, dimension = 2, cubemap = 0;
    uint32_t remap = 0;
    uint16_t width = 0, height = 0, depth = 1;
    uint32_t pitch = 0;
    uint32_t dataOffset = 0, dataSize = 0;
    uint8_t base() const { return format & 0x9F; }
    bool linear() const { return format & 0x20; }
    bool dxt() const { return base() >= 0x86 && base() <= 0x88; }
    int bytesPerPixel() const {
        switch (base()) {
            case 0x81: return 1;
            case 0x82: case 0x83: case 0x84: case 0x8B: return 2;
            case 0x85: return 4;
            default: return 0;
        }
    }
    const char* formatName() const {
        switch (base()) {
            case 0x81: return "B8";
            case 0x82: return "A1R5G5B5";
            case 0x83: return "A4R4G4B4";
            case 0x84: return "R5G6B5";
            case 0x85: return "A8R8G8B8";
            case 0x86: return "DXT1";
            case 0x87: return "DXT3";
            case 0x88: return "DXT5";
            case 0x8B: return "G8B8";
            default: return "?";
        }
    }
    // bytes of one face's mip chain as the RSX lays it out (DXT: 4x4 blocks; others: w*h*bpp per level)
    size_t levelSize(int level) const {
        const size_t w = std::max(1, width >> level), h = std::max(1, height >> level);
        if (dxt()) return ((w + 3) / 4) * ((h + 3) / 4) * (base() == 0x86 ? 8 : 16);
        return w * h * size_t(bytesPerPixel());
    }
};
struct Gtf {
    std::vector<GtfTexture> textures;
    static std::optional<Gtf> parse(const uint8_t* p, size_t n);
};

// RSX swizzle (Morton order inside the texture, for power-of-two sizes) -> linear, one level
void deswizzle(const uint8_t* in, uint8_t* out, uint32_t w, uint32_t h, int bpp);

inline constexpr size_t HtexHeaderSize = 16;

// Return the embedded GTF bytes, or an empty span for an invalid HTEX header.
std::span<const uint8_t> unwrapHtex(std::span<const uint8_t> htex);

// the uncompressed textures HTEX converts (linear rows, little-endian pixels); the others keep the GTF's own layout
bool htexConverted(const GtfTexture& t);

struct Image {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

// One level (w x h) of a texture to RGBA8. src: the level's first byte, avail: the bytes from there. installed: the
// level is in its HTEX form (htexConverted: linear rows, little-endian pixels), else as the GTF stores it (swizzled
// power-of-two levels, big-endian pixels). DXT blocks are the same in both.
std::optional<Image> decodeTextureLevel(const uint8_t* src, size_t avail, const GtfTexture& t, uint32_t w, uint32_t h, bool installed);
std::optional<Image> decodeGtfTexture(const uint8_t* g, size_t n, const GtfTexture& t);

}  // namespace hp
