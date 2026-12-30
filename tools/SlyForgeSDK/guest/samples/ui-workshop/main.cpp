#include <sly/sdk.h>
#include <sly/ui.h>

// Pulse Workshop. This entire menu lives in your mod.
// Press F5 or open Test World. While you can walk, hold L3 and tap L1.
// Choose a row with Up/Down. Change it with Left/Right or L1/R1.
// Confirm applies the preview for this session. Back discards it.
// To share it, build and open Mod library. Review the package in dist,
// install it, grant the permissions and choose Test enabled mods.
//
// Try changing Title, Aqua or the two coordinates. Build and test again.
// Coordinates use a 640 x 448 canvas. Colors are red, green, blue, alpha.
// Keep ui.draw and ui.input in manifest.json while using both APIs.

namespace ui = slyforge::ui;
constexpr int Left = 40;
constexpr int Top = 100;
constexpr char Title[] = "Pulse Workshop";
constexpr unsigned Aqua = 0x56E7D7FFu;
constexpr unsigned Coral = 0xFF846BFFu;
constexpr unsigned Gold = 0xFFCD56FFu;
constexpr unsigned Muted = 0xB9C9E6FFu;
constexpr unsigned Ink = 0x10172BFFu;

struct Settings {
    int color, tempo, badge;
};

static Settings saved, preview;
static bool open;
static int row;
static float phase;

// Read only the new presses. Holding a direction changes a value once.
static void controls(const ui::Input& pad) {
    const unsigned press = pad.pressed;
    if (!pad.available || (press & ui::Back)) {
        open = false;
    } else if (press & ui::Toggle) {
        open = !open;
        preview = saved;
        row = 0;
    } else if (open) {
        if (press & ui::Confirm) {
            saved = preview;
            open = false;
            return;
        }
        if (press & ui::Up) row = (row + 2) % 3;
        if (press & ui::Down) row = (row + 1) % 3;
        const int change = (press & (ui::Right | ui::Next)) ? 1 :
                           (press & (ui::Left | ui::Previous)) ? -1 : 0;
        if (row == 0) preview.color = (preview.color + 3 + change) % 3;
        if (row == 1) preview.tempo = (preview.tempo + 3 + change) % 3;
        if (row == 2 && change) preview.badge ^= 1;
    }
}

// One cycle fills and drains the meter. Ease in and out at each end.
static int pulse(float dt, int tempo) {
    if (dt > 0.f && dt < 1.f && tempo != 2) {
        phase += dt * (tempo == 0 ? 0.32f : 0.84f);
        if (phase >= 1.f) phase -= 1.f;
    }
    const float t = phase < 0.5f ? 2.f * phase : 2.f - 2.f * phase;
    return 8 + int(92.f * t * t * (3.f - 2.f * t));
}

static void draw(ui::Canvas& c, float dt) {
    const Settings& style = open ? preview : saved;
    const unsigned colors[] = {Aqua, Coral, Gold};
    const unsigned accent = colors[style.color];
    const bool mini = !open && style.badge == 1;
    const int width = open ? 340 : mini ? 174 : 300;
    const int height = open ? 292 : 64;
    const int x = Left + 20;

    // Draw back to front. The narrow badge never captures gameplay input.
    c.rect(Left + 4, Top + 5, width, height, 0x04091870u);
    c.rect(Left, Top, width, height, 0x10172BF5u);
    c.rect(Left, Top, 5, height, accent);
    c.label(x, Top + 13, mini ? 140 : open ? 182 : 162, mini ? 14 : 18, Title);
    if (open) {
        c.label(Left + width - 113, Top + 16, 99, 12, "LIVE PREVIEW", accent);
    } else if (!mini) {
        // The game resolves each prompt for the active input device.
        c.button(Left + 188, Top + 12, ui::LeftStick);
        c.label(Left + 228, Top + 15, 15, 14, "+", accent);
        c.button(Left + 246, Top + 12, ui::Previous);
    }
    c.rect(x, Top + 45, width - 40, 6, 0x33405EFFu);
    c.bar(x, Top + 45, width - 40, 6, pulse(dt, style.tempo), accent);
    if (!open) return;

    // The host gives the menu focus only while this mod submits a modal canvas.
    c.modal = 1;
    const char* names[] = {"Color", "Tempo", "Badge"};
    const char* palette[] = {"Aqua", "Coral", "Gold"};
    const char* tempo[] = {"Calm", "Quick", "Hold"};
    const char* value[] = {palette[style.color], tempo[style.tempo], style.badge ? "Mini" : "Full"};
    for (int i = 0; i < 3; ++i) {
        const int y = Top + 66 + i * 41;
        const bool active = row == i;
        c.rect(x, y, 300, 36, active ? accent : 0x222E49FFu);
        c.label(x + 13, y + 9, 116, 16, names[i], active ? Ink : Muted);
        c.label(x + 174, y + 9, 90, 16, value[i], active ? Ink : 0xFFFFFFFFu);
        if (active) {
            // The original fonts do not all contain arrow glyphs.
            for (int step = 0; step < 3; ++step) {
                c.rect(x + 146 + step * 3, y + 16 - step * 2, 3, 4 + step * 4, Ink);
                c.rect(x + 280 - step * 3, y + 16 - step * 2, 3, 4 + step * 4, Ink);
            }
        }
    }

    c.label(x, Top + 198, 300, 12, "Up / Down to select a row", Muted);
    c.rect(x, Top + 226, 300, 1, 0x445576FFu);
    c.button(x, Top + 245, ui::Confirm);
    c.label(x + 42, Top + 247, 50, 14, "Apply");
    c.button(x + 96, Top + 245, ui::Back);
    c.label(x + 138, Top + 247, 64, 14, "Cancel");
    c.button(x + 208, Top + 245, ui::Previous);
    c.button(x + 258, Top + 245, ui::Next);
}

int sly_mod_init() { return SLY_OK; }

void sly_mod_update(float dt) {
    ui::Input pad{};
    if (ui::input(pad) == SLY_OK) controls(pad);
    else open = false;

    static ui::Canvas frame{};
    frame.reset();
    draw(frame, dt);
    if (ui::submit(frame) != SLY_OK) open = false;
}

void sly_mod_shutdown() { open = false; }
