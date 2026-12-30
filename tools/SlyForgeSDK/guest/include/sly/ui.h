#pragma once

// C++17 HUDs and interactive menus. This file is shared by the SDK and the
// native reader. Keep the wire types pointer-free and validate before use.
namespace slyforge::ui {

enum Action : unsigned {
    Up = 1, Down = 2, Left = 4, Right = 8, Confirm = 16, Back = 32,
    Previous = 64, Next = 128, Toggle = 256,
    LeftStick = 512 // Display-only prompt. The opener is LeftStick + Previous.
};
struct Input {
    unsigned available, pressed, held, reserved;
};

enum Op : unsigned { Rect = 1, Bar = 2, Label = 3, Button = 4 };
struct Item {
    unsigned op;
    int x, y, width, height, value;
    unsigned rgba;
    char text[48];
};

namespace detail {
inline bool prompt(unsigned action) {
    return action == Confirm || action == Back || action == Previous || action == Next || action == LeftStick;
}

inline bool bounds(int x, int y, int w, int h, unsigned rgba) {
    // Check dimensions before subtraction, including in malformed packets.
    return w >= 1 && w <= 640 && h >= 1 && h <= 448 &&
        x >= 0 && x <= 640 - w && y >= 0 && y <= 448 - h && (rgba & 255u);
}

inline unsigned labelLength(const char* text) {
    if (!text) return 0;
    for (unsigned i = 0; i < sizeof(Item::text); ++i) {
        const char ch = text[i];
        if (!ch) return i;
        if (ch < 32 || ch > 126 || ch == '&') return 0;
    }
    return 0;
}

inline bool validItem(const Item& item) {
    if (!bounds(item.x, item.y, item.width, item.height, item.rgba)) return false;
    if (item.op == Label)
        return !item.value && item.height >= 8 && item.height <= 32 && labelLength(item.text);
    if (item.text[0]) return false;
    switch (item.op) {
    case Rect: return item.value == 0;
    case Bar: return item.value >= 0 && item.value <= 100;
    case Button:
        return item.width == 36 && item.height == 20 && prompt(static_cast<unsigned>(item.value));
    default: return false;
    }
}
} // namespace detail

// Start each update with Canvas{} or reset(). Items draw in insertion order.
// Coordinates start at the top left of a 640 x 448 canvas. Use 0xRRGGBBAA.
// An empty, non-modal canvas clears this mod's own drawing.
struct Canvas {
    unsigned count, modal;
    Item items[32];

    // Reuse storage between updates without clearing 2440 bytes in WASM.
    // Only items[0..count) belong to the submitted frame.
    void reset(bool interactive = false) {
        count = 0;
        modal = interactive ? 1u : 0u;
    }

    // On failure the entire canvas is unchanged.
    bool add(const Item& item) {
        if (count >= 32 || !detail::validItem(item)) return false;
        items[count++] = item;
        return true;
    }
    bool rect(int x, int y, int width, int height, unsigned rgba) {
        return write(Rect, x, y, width, height, 0, rgba);
    }
    bool bar(int x, int y, int width, int height, int percent, unsigned rgba) {
        return percent >= 0 && percent <= 100 && write(Bar, x, y, width, height, percent, rgba);
    }
    // width limits the printed line. Use 1..47 plain ASCII characters
    // without game markup. Use button() for a mapped controller prompt.
    bool label(int x, int y, int width, int size, const char* text, unsigned rgba = 0xffffffffu) {
        if (size < 8 || size > 32 || count >= 32) return false;
        const unsigned n = detail::labelLength(text);
        return n && write(Label, x, y, width, size, 0, rgba, text, n);
    }
    bool button(int x, int y, unsigned action, unsigned rgba = 0xffffffffu) {
        return detail::prompt(action) && write(Button, x, y, 36, 20, static_cast<int>(action), rgba);
    }

private:
    // Avoid a temporary Item and two byte loops on each draw in metered wasm32.
    bool write(unsigned op, int x, int y, int w, int h, int value, unsigned rgba,
               const char* text = nullptr, unsigned length = 0) {
        if (count >= 32 || !detail::bounds(x, y, w, h, rgba)) return false;
        Item& item = items[count++];
        item.op = op;
        item.x = x;
        item.y = y;
        item.width = w;
        item.height = h;
        item.value = value;
        item.rgba = rgba;
        for (unsigned i = 0; i < length; ++i) item.text[i] = text[i];
        item.text[length] = 0;
        return true;
    }
};

inline bool valid(const Canvas& canvas) {
    if (canvas.count > 32 || canvas.modal > 1 || (canvas.modal && !canvas.count)) return false;
    for (unsigned i = 0; i < canvas.count; ++i)
        if (!detail::validItem(canvas.items[i])) return false;
    return true;
}

static_assert(sizeof(int) == 4 && sizeof(unsigned) == 4);
static_assert(sizeof(Input) == 16 && sizeof(Item) == 76 && sizeof(Canvas) == 2440);
} // namespace slyforge::ui

#ifdef __wasm32__
extern "C" {
__attribute__((import_module("sly"), import_name("sly_ui_submit")))
int sly_ui_submit(int offset, int size);
__attribute__((import_module("sly"), import_name("sly_ui_input")))
int sly_ui_input(int offset, int size);
}

namespace slyforge::ui {
// Call each at most once inside sly_mod_update. Both return 0 on success.
// ui.draw allows non-modal drawing. ui.input also requires ui.draw.
inline int input(Input& out) {
    return sly_ui_input(reinterpret_cast<int>(&out), sizeof(out));
}
// Claim modal on a Toggle press and resubmit it each update to keep focus.
// Back or loss of availability releases the menu.
inline int submit(const Canvas& canvas) {
    return sly_ui_submit(reinterpret_cast<int>(&canvas), sizeof(canvas));
}
} // namespace slyforge::ui
#endif
