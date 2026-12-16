# HUD documents

`<sly/document.h>` provides a C++17 document for a standalone ABI 0.1 HUD mod. Each mod owns one canvas. A document assigns stable, nonzero widget IDs to its items and can mark a label as an interactive choice. The example uses the standard game HUD renderer and the host's controller routing.

## Permissions

The interactive, localized example uses these permissions in manifest order.

```json
["runtime.basic", "hud.write", "ui.draw", "ui.input", "localization.read"]
```

Omit `ui.input` for a passive HUD. Omit `localization.read` if you never call `language::resolve` or `ui::setText`. Translation uses `sly_mod_command` operation 22 and needs a command-enabled host. Vehicle and gadget callbacks have their own presentation protocols.

## Example

The HUD shows a gauge and an action between the game's status icons. On a controller, hold L3 and tap L1 to request control. When the action turns gold, press Cross to switch readings. Press Circle to return to the passive HUD. The host chooses which mod receives input when multiple menus are installed.

```cpp
#include <sly/document.h>
namespace ui = slyforge::ui;
namespace lang = sly::language;
static constexpr lang::Translation messages[] = {
    {"en", "fuel", "Fuel {0}%"}, {"nl", "fuel", "Brandstof {0}%"},
    {"en", "heat", "Heat {0}%"}, {"nl", "heat", "Hitte {0}%"},
    {"en", "switch", "Switch"}, {"nl", "switch", "Wisselen"}
};
static constexpr lang::Catalog words(messages, "en");
static constexpr ui::Widget panel[] = {
    {1, {ui::Rect,   190, 32, 260, 100, 0, 0x10172bed, {}}},
    {2, {ui::Label,  202, 44, 228,  18, 0, 0xffffffff, "..."}},
    {3, {ui::Bar,    202, 72, 228,  10, 0, 0x53c1ffff, {}}},
    {4, {ui::Button, 202, 96,  36,  20, ui::Confirm, 0xffffffff, {}}},
    {5, {ui::Label,  242, 96, 184,  18, 0, 0xffffffff, "..."}, 0xffc442ff}
};
static ui::View view;
static ui::Lease selection;
static bool shown, heat, interactive;
extern "C" int sly_mod_init() { return SLY_OK; }
extern "C" void sly_mod_update(float) {
    if (!shown) {
        shown = ui::show(panel, view) == SLY_OK;
        return;
    }
    ui::Ticket label{}, gauge{};
    if (ui::setText(view, 2, words, heat ? "heat" : "fuel", label, {{heat ? "25" : "80"}}) ||
        ui::setText(view, 5, words, "switch") || ui::setValue(view, 3, heat ? 25 : 80, gauge)) return;
    int rc = interactive ? ui::renew(selection) : ui::focus(view, 5, selection);
    interactive = rc == SLY_OK;
    if (rc == SLY_E_NOT_READY) rc = ui::present(view);
    if (rc != SLY_OK) return;
    int status;
    if (ui::getResult(label, status) || status || ui::getResult(gauge, status) || status) return;
    if (interactive && (selection.sample.pressed & ui::Confirm)) heat = !heat;
}
SLY_EVENT(unsigned event, unsigned, unsigned) {
    if (event == SLY_WORLD_UNLOADING) {
        ui::forget();
        shown = heat = interactive = false;
    }
}
extern "C" void sly_mod_shutdown() { ui::forget(); }
```

## Temporarily hiding the panel

For a second example, insert this block at the start of `sly_mod_update`. Confirm now dismisses the gauge for 14 updates. The previous call to `focus` used that update's submission, so the example calls `hide` on the next update. Once the delay expires, `show` mounts a new view with the original reading.

```cpp
    static unsigned delay;
    if (delay) { --delay; return; }
    if (heat && shown) {
        if (ui::hide(view) == SLY_OK) {
            shown = heat = interactive = false;
            delay = 14;
        }
        return;
    }
```

## Drawing and ownership

- `ui::show(panel, view)` checks the whole array and submits a passive snapshot. It accepts 1–32 widgets with unique IDs. A successful replacement makes all older views stale. The widget array is copied during the call. A rejected replacement leaves the current view intact.
- A widget holds an ID, a Canvas item and an optional highlight color. Coordinates use the 640 × 448 canvas and colors use `0xRRGGBBAA`. Labels use a height of 8–32 pixels. A nontransparent highlight different from the normal color makes a label focusable. `ui::Button` only draws a controller prompt.
- `ui::setText(view, id, catalog, key, args)` and `ui::setValue(view, id, n)` edit the module's draft synchronously. A `ui::Bar` takes 0–100. A `ui::Counter` takes 0–999999999 and draws a decimal label using the item's label dimensions and an initially empty text buffer.
- `ui::present(view)` sends pending edits as a passive canvas. `ui::focus(view, id, pad)` reads one host sample and sends a modal canvas with the selected label highlighted. Only a successful submission writes `pad`. Renew focus every update and choose the next widget yourself from the received actions. On Back, another Toggle or unavailable input, the helper returns `SLY_E_NOT_READY` without submitting. Call `present` or `hide` then.
- `ui::hide(view)` submits an empty, non-modal canvas, releasing input and retiring the view on success. Use `ui::forget()` only for local cleanup when the host tears down the world or module and imports are unavailable.

Only call the drawing functions from `sly_mod_update`. One successful canvas submission and one successful input read are available per update across all helpers and raw calls. Choose **one** submission through `show`, `present`, `focus`, `renew`, `release` or `hide`. Host errors such as `SLY_E_LIMIT` and `SLY_E_DENIED` pass through.

## Tracking edits and focus

Pass a `ui::Ticket` after the text key or value to track an edit. A successful setter updates the draft and returns a ticket for that widget. A failed setter leaves the draft and output ticket unchanged. You can edit several widgets before sending a single canvas. The original overloads without a ticket still work.

- `ui::getResult(ticket, status)` returns `SLY_E_NOT_READY` until the document submits its edited canvas. Reading input alone leaves the edit pending.
- The first submission attempt completes every pending ticket. A successful poll returns `SLY_OK` and writes the actual result of `sly_ui_submit` into `status`, including a rejection. A rejected draft remains editable. Issue another edit to track a retry. The result confirms host acceptance of that canvas. Drawing to the screen happens later.
- Each widget keeps its latest revision. Any successful edit to the same widget retires its previous ticket. Hiding, replacing or forgetting the view retires all its tickets. A retired or empty ticket returns `SLY_E_STALE_HANDLE`. A failed poll never writes `status`. Use `ui::getResult` for these module-local tickets and `sly::command::getResult` for host command tickets.

Pass a `ui::Lease` to `ui::focus(view, id, lease)` for a renewable selection. The host chooses the input owner on Toggle. The helper highlights the selected label and writes `lease.sample` only after the host accepts the modal canvas. This sample belongs to that update. Read it only after successful focus or renewal.

- On the next update, call `ui::renew(lease)` for the same label or `ui::focus` for a different interactive label. Each request reads fresh input and submits a fresh modal canvas. Successful renewal retires copies of the previous lease.
- To close deliberately, call `ui::release(lease)` on the next update instead of renewing. This sends the passive draft. Back, Toggle or loss of input returns `SLY_E_NOT_READY` from renewal and retires the lease. Send a passive document or hide it then.
- A successful passive submission, replacement, hide or `forget` also retires the lease. A stale renewal or release returns `SLY_E_STALE_HANDLE` before reading input or submitting a canvas. A saved lease cannot extend host ownership across skipped updates or transfer it to another mod.

## Translating a key

`sly::language::Text text{};` followed by `sly::language::resolve(words, "fuel", text, {{"80"}})` writes `text.bytes` only on success. Each lookup reads the current locale. Refresh a label with `setText` to reflect a language change. The mod supplies a table of up to 32 entries. Keep the table and fallback string alive while using the catalog.

The lookup tries the full locale, the primary language and the specified fallback locale, which defaults to `en`. Locale tags ignore case and treat `_` like `-`. Keys are case-sensitive and use 1–31 ASCII letters, digits, dots, hyphens or underscores. Duplicate matching entries at one priority return `SLY_E_CONFLICT`. A missing key, missing argument or malformed placeholder returns `SLY_E_INVALID_ARGUMENT`. Host language errors pass through without selecting a fallback.

Patterns, referenced string arguments and results must each fit one Canvas label of 1–47 printable ASCII bytes without `&`. Placeholders `{0}` through `{3}` may appear more than once or in another order. Argument text is inserted literally. An expanded line longer than 47 bytes returns `SLY_E_LIMIT`. Choose label widths for the longest translation and check them in the game.

## Replaying the example

From a source checkout, run these checks with Python 3. Replace each uppercase argument with a local path.

```text
python -B tools/SlyForgeSDK/guest/tests/hud_documents.py TOOLCHAIN_BIN --validator SLY_VALIDATE
python -B tools/SlyForgeSDK/guest/tests/hud_tickets.py CLI SCRATCH
python -B tools/SlyForgeSDK/guest/tests/hud_documents_host.py GAME CLI DATA SCRATCH
python -B tools/SlyForgeSDK/guest/tests/hud_documents_host.py GAME CLI DATA SCRATCH --dismiss
```

The first check needs Node.js, the SDK directory containing Clang and wasm-ld, and the optional validator executable. It compiles this example and two test modules to WebAssembly, then checks the submitted canvas, input handling, hidden and stale views, translations and error results with a recording host.

The ticket check needs Node.js, the SDK CLI built with this header and an existing writable scratch directory. It builds a test mod and replays its WebAssembly against a recording host. It checks pending and failed submissions, rejected edits, expired tickets, focus renewal and loss of ownership.

The game checks use Pillow, a matching game executable and CLI, a local PAL or USA game data directory and an existing writable scratch directory. Each check builds an example, validates the package and enables it in a fresh test profile. The native Test World replay selects Dutch for PAL and English for USA. It checks the input trace, gold and white action labels, and the gauge change from 80% to 25% at 1280 × 720. The `--dismiss` variant checks that the panel disappears, releases control and reappears with a new view. Each run keeps screenshots, logs and `report.json` in the printed directory.
