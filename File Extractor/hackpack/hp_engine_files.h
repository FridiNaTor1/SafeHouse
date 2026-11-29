#pragma once
// Files Bentley-Release reads that are not in the archive but embedded in the user's executable, copied into the
// install at install time (never committed): data/mem/<name>, which the game opens as "MEM:<name>".
//  - LoadingScreenIcon.tga: the loading screen's icon (the game's "MEM:LoadingScreenIcon.tga", 0x78410; 192x104,
//    24-bit, stored in the ELF's data segment). Found by its TGA footer: an uncompressed true-colour TGA whose
//    header's size fits exactly before the footer.
//  - Falloff.Bmp: the engine's default texture 3 ("MEM:Falloff.Bmp", FUN_003e7aac; the characters' falloff ramp where
//    a SlyCharacter2 material has none): the executable's one 16 x 8 24-bit BMP (beside White / Grey / Normal / Black,
//    8 x 8 each).
#include <cstring>
#include <filesystem>
#include <fstream>

#include "hp_formats.h"

namespace hp {

// the TGA ending at a "TRUEVISION-XFILE.\0" footer: [start, end) of the whole file, or {0, 0}
inline std::pair<size_t, size_t> findEmbeddedTga(const Bytes& elf, size_t minPixels = 64 * 64) {
    static const char footer[] = "TRUEVISION-XFILE.";
    for (size_t f = 0; f + 18 <= elf.size(); ++f) {
        if (std::memcmp(&elf[f], footer, 18) != 0) continue;
        const size_t footStart = f - 8, end = f + 18;   // u32 extension offset, u32 developer offset, the signature
        if (f < 8) continue;
        // walk back over plausible headers: type 2, 24 / 32 bpp, size = 18 + id + w*h*bpp/8 up to the footer
        for (size_t s = footStart > (16u << 20) ? footStart - (16u << 20) : 0; s + 18 <= footStart; ++s) {
            const uint8_t* h = &elf[s];
            if (h[1] != 0 || h[2] != 2 || (h[16] != 24 && h[16] != 32)) continue;
            const size_t w = h[12] | h[13] << 8, hh = h[14] | h[15] << 8;
            if (w * hh < minPixels) continue;
            if (s + 18 + h[0] + w * hh * (h[16] / 8) == footStart) return {s, end};
        }
    }
    return {0, 0};
}

// a BMP of exactly w x h x bpp (BITMAPINFOHEADER, uncompressed): [start, end), or {0, 0}
inline std::pair<size_t, size_t> findEmbeddedBmp(const Bytes& elf, uint32_t w, uint32_t h, uint16_t bpp) {
    auto u16 = [&](size_t o) { return uint32_t(elf[o] | elf[o + 1] << 8); };
    auto u32 = [&](size_t o) { return u16(o) | u16(o + 2) << 16; };
    const uint32_t pitch = (w * bpp / 8 + 3) & ~3u;
    for (size_t i = 0; i + 54 <= elf.size(); ++i) {
        if (elf[i] != 'B' || elf[i + 1] != 'M') continue;
        const uint32_t size = u32(i + 2), off = u32(i + 10);
        if (u32(i + 14) != 40 || u32(i + 18) != w || u32(i + 22) != h || u16(i + 26) != 1 || u16(i + 28) != bpp || u32(i + 30) != 0) continue;
        if (off < 54 || size < off + pitch * h || i + size > elf.size()) continue;
        return {i, i + size};
    }
    return {0, 0};
}

// writes data/mem/*; false if the executable has none of them (the game then runs without them)
inline bool writeEngineFiles(const std::filesystem::path& out, const Bytes& elf) {
    bool any = false;
    auto write = [&](const char* name, std::pair<size_t, size_t> r) {
        if (r.second <= r.first) return;
        std::filesystem::create_directories(out / "data" / "mem");
        // through a new file and a rename: an install's files may be hard links shared with another copy
        const auto file = out / "data" / "mem" / name;
        auto tmp = file;
        tmp += ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            f.write(reinterpret_cast<const char*>(elf.data() + r.first), std::streamsize(r.second - r.first));
            if (!f) return;
        }
        std::error_code ec;
        std::filesystem::rename(tmp, file, ec);
        if (ec) return;
        any = true;
    };
    write("LoadingScreenIcon.tga", findEmbeddedTga(elf));
    write("Falloff.Bmp", findEmbeddedBmp(elf, 16, 8, 24));
    return any;
}

} // namespace hp
