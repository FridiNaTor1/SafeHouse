#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "../mouse_input.h"

namespace gui {

struct FontPage;
struct PromptHit;
struct PromptIcon;

struct LabelPrompts {
    bool touchTargets = true;
    bool mouseOrbit = false;
};

// Optional callbacks supplied by the application. An empty resource is treated as missing.
struct GuiHost {
    std::function<std::vector<uint8_t>(std::string_view path)> readResource = {};
    std::function<const char*(uint32_t keyHash)> lookupString = {};
    LabelPrompts (*labelPrompts)(std::string_view source, std::u32string& text) = nullptr;
    uint32_t (*glyphButtons)(uint32_t ch) = nullptr;
    bool (*promptIcon)(uint32_t ch, PromptIcon* icon, bool mouseOrbit) = nullptr;
    void (*recordPromptHit)(const PromptHit& hit) = nullptr;
    ape::MouseState (*mouse)() = nullptr;
    uint32_t (*mouseButtons)(uint32_t allowed) = nullptr;
    bool (*touch)() = nullptr;
    std::array<float, 2> (*keyRepeat)() = nullptr; // repeat interval, initial delay
    bool (*touchDebug)() = nullptr;
    bool (*textDebug)() = nullptr;
    void (*dumpFontPage)(const FontPage& page, std::span<const uint8_t> bytes) = nullptr;
};

void SetHost(const GuiHost& host);
const GuiHost& Host();
std::vector<uint8_t> ReadResource(std::string_view path);

} // namespace gui
