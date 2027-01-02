#pragma once
#include "ps4/usb_discs.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>

// Small, self-contained view for the hardware test. Only the embedded launcher
// font is parsed. USB file names are display text, never format strings.
namespace probe {
struct Panel {
    static constexpr int width = 1280, height = 720;
    static constexpr size_t rows = 5;
    std::vector<uint32_t> pixels = std::vector<uint32_t>(width * height);
    stbtt_fontinfo font{};
    static constexpr uint32_t white = 0xfff9f6f1, muted = 0xffcbb39b, gold = 0xff4bcaff, ink = 0xff211309;
    void box(int x, int y, int w, int h, uint32_t color) {
        for (int i = y; i < y + h; ++i)
            std::fill_n(&pixels[i * width + x], w, color);
    }
    void text(int x, int y, int size, uint32_t color, const std::string& str) {
        const float scale = stbtt_ScaleForPixelHeight(&font, float(size));
        float pen = float(x);
        for (unsigned char c : str) {
            if (c < 32 || c > 126) c = '?';
            int w, h, dx, dy, advance, lsb;
            auto* mask = stbtt_GetCodepointBitmap(&font, scale, scale, c, &w, &h, &dx, &dy);
            for (int j = 0; mask && j < h; ++j) {
                for (int i = 0; i < w; ++i) {
                    const int u = int(pen) + dx + i, v = y + dy + j;
                    if (u < 0 || u >= width || v < 0 || v >= height) continue;
                    auto& dst = pixels[v * width + u];
                    const unsigned a = mask[j * w + i];
                    uint32_t mixed = 0xff000000;
                    for (int shift : {0, 8, 16})
                        mixed |= ((((color >> shift) & 255) * a + ((dst >> shift) & 255) * (255-a)) / 255) << shift;
                    dst = mixed;
                }
            }
            stbtt_FreeBitmap(mask, nullptr);
            stbtt_GetCodepointHMetrics(&font, c, &advance, &lsb);
            pen += advance * scale;
        }
    }
    void draw(const std::vector<cane::ps4::UsbDisc>& discs, size_t selected, bool connected, bool scanning) {
        box(0, 0, width, height, ink);
        box(76, 62, 6, 32, gold);
        text(100, 89, 36, white, "SafeHouse");
        text(315, 87, 22, muted, "PS4   /   VIDEOOUT + USB TEST");
        text(1044, 87, 22, gold, "READ ONLY");
        text(76, 172, 52, white, "USB discs");
        if (scanning) text(78, 284, 32, muted, "Scanning USB drives...");
        else if (discs.empty()) {
            text(78, 284, 34, white, "No supported disc images found");
            text(78, 338, 27, muted, "Connect a USB drive with a complete .iso in /SafeHouse/PS2/ or at the root.");
        } else {
            text(1050, 167, 28, muted, std::to_string(selected+1) + " / " + std::to_string(discs.size()));
            const size_t top = selected / rows * rows;
            for (size_t i = top; i < std::min(discs.size(), top + rows); ++i) {
                const auto& d = discs[i];
                const int y = 206 + 78 * int(i - top);
                const bool active = i == selected;
                box(76, y, 1128, 70, active ? 0xff5d3921 : 0xff352113);
                if (active) box(76, y, 6, 70, gold);
                const auto& id = d.identity;
                text(102, y + 30, 26, white, std::string(cane::game(*id.game).title) + "   /   " + id.bootFile);
                std::string name = d.path.generic_string();
                if (name.size() > 64) name = name.substr(0, 12) + "..." + name.substr(name.size()-49);
                text(102, y + 56, 20, muted, name);
                const auto region = id.label.substr(id.label.rfind('(') + 1);
                text(1030, y + 43, 26, active ? gold : white, region.substr(0, region.find_first_of(" )")));
            }
        }
        box(76, 612, 1128, 1, 0xff543720);
        text(76, 659, 25, connected ? white : muted, connected ?
            "Up / Down     Select                Triangle     Rescan                Circle     Exit" :
            "Waiting for a controller. The test will close automatically.");
    }
};
}
