#pragma once
#ifndef SLY_BEHAVIOR_V2
#include "behavior.h"
#endif

// Opt-in hud.panel protocol for behavior.2. Submit only during Presentation.
// Pixel coordinates use the 640 x 448 HUD canvas. Keep a 12 px margin.
// Colours are packed RGBA. Up to 12 items, at most 4 text runs.
// Text is a single printable ASCII line. Use button() for the bound slot.
namespace slyforge::behavior {
#ifndef SLY_BEHAVIOR_PANEL
// The original behavior.2 project header reserved the same frame sizes.
inline constexpr auto Presentation = static_cast<Phase>(16);
#endif
enum PanelOp : unsigned { Rect = 1, Bar = 2, Label = 3, Button = 4 };
struct PanelItem {
    PanelOp op;
    int x, y, width, height, value;
    unsigned rgba;
    char text[24];
};
struct PanelResult {
    Header header;
    unsigned count;
    PanelItem items[12];

    bool add(PanelItem item) {
        if (count >= 12) return false;
        items[count++] = item;
        return true;
    }
    bool rect(int x, int y, int w, int h, unsigned color) {
        return add({Rect, x, y, w, h, 0, color, {}});
    }
    bool bar(int x, int y, int w, int h, int percent, unsigned color) {
        return add({Bar, x, y, w, h, percent, color, {}});
    }
    bool label(int x, int y, int size, const char* text, unsigned color = 0xeee6ffff) {
        PanelItem item{Label, x, y, 0, size, 0, color, {}};
        if (!text || !*text) return false;
        for (unsigned i = 0; text[i]; ++i) {
            if (i >= sizeof(item.text) - 1) return false;
            item.text[i] = text[i];
        }
        return add(item);
    }
    bool button(int x, int y) {
        return add({Button, x, y, 24, 16, 0, 0xffffffff, {}});
    }
};
// Format a short numeric readout without libc or dynamic allocation.
struct Readout {
    char text[24]{};
    unsigned length{};
    Readout& append(const char* part) {
        while (*part && length + 1 < sizeof(text)) text[length++] = *part++;
        return *this;
    }
    Readout& number(unsigned value) {
        char digits[11]{};
        unsigned cursor = 10;
        do { digits[--cursor] = char('0' + value % 10); value /= 10; } while (value);
        return append(digits + cursor);
    }
};
static_assert(sizeof(PanelItem) == 52 && sizeof(PanelResult) == 636);
}
