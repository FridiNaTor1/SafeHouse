# Platform Developer

Choose **Settings → Platform Developer → Enable engine source** in a separate SDK project. This edits the engine files directly. **Return to mod project** keeps unsaved engine files in memory until you close the SDK.

## What the C++ functions do

The **Jetpack runtime (C++)** page reads the native engine implementation. The entries below help you navigate that code when working in the SafeHouse source checkout. Their types and arguments come from the headers. They are internal C++ functions compiled with SafeHouse. The Lua API and JSON schemas above expose their own smaller interfaces.

- `sly3::GadgetDefinitionId(const std::string& key)` resolves the package ID and gadget ID joined by a colon. It returns an engine integer ID or `-1` for a missing gadget. `sly3::FindGadgetDefinition(int id)` retrieves the definition or `nullptr`.
- `sly3::GadgetText(const MODGADGET& gadget)` gives the name and description for the current text language, with a fallback. `sly3::FGadgetHud(ACTOR* actor, GadgetMeter& hud)` fills the active gadget HUD state if available. `sly3::ApplyGadgetMotion(SLY* sly)` runs from the player's native movement update.
- `sly3::Item3(int id3)` returns the stock item row with the effective supported overrides. `sly3::LoadGadgetOverrides(...)` applies package data when the engine loads mod configuration.
- `sly3::ReadGadgetSound(path, error)` reads and validates a WAV into a shared clip. `sly3::FPlayGadgetSound(clip, position)` plays it from an in-world position. `sly3::CheckGadgetAttachment(path, error)` validates a static accessory model.
- `FShip3(const LO* plo)` identifies a ship. `FShipHp3(const LO* plo, int* port, int* starboard, int* maxPort, int* maxStarboard)` queries each side's current and maximum HP and reports whether it found a ship. `PloShipOwner3(LO* ship)` reads the owner controlling a ship. Use these with valid live objects in the native game.
- `sly3::SlyPlayerVariant::Check(filename, idleAnimation, error)` validates a referenced player model and its requested idle clip when present. Its `Load`, `Update` and `Animate` methods are called by the native game to attach the variant and follow its current state.
- `sly3mod::WorldReady(int record, const std::string& code, const char* region)` is the native entry that dispatches the Lua callback described above.

```cpp
#include "modgadget.h"

bool ReadJetpackFuelCapacity(const std::string& key, float& capacity)
{
    const int id = sly3::GadgetDefinitionId(key);
    const auto* definition = sly3::FindGadgetDefinition(id);
    if (!definition)
        return false;

    capacity = definition->fuelCapacity;
    return true;
}
```

This example reads the effective definition after package loading. Pass your exported mod ID, a colon and the variant ID. Inspect the returned boolean before using `capacity`. The game owns those definitions and may reload them, so use the pointer during the call.

## Code assistance and native builds

Studio includes the WebAssembly tools for C++ mods. These extra steps apply to developers editing the game engine.

1. Open **Settings → Platform Developer → Open engine source…** and choose the checkout containing `Sly3-Release`. Use **Connect SafeHouse build folder…** to select a separately configured engine build containing `CMakeCache.txt`. The standard Studio download omits the native engine build tools.
2. Select your `clangd.exe` under **Settings → External editors and C++ → Choose C++ language server**. In a Jetpack project, open **Flight behavior · C++** to edit `gadget.cpp`. Use **Ctrl+Space** for completion and **F12** for definitions. The editor uses `compile_commands.json` from the linked CMake build for checkout-wide completion.
3. **Save engine source** writes to the checkout. **Build runtime** saves open engine edits and compiles `Sly3-Release`. Double-click a compiler diagnostic in the Build Log to jump to its source line. **Test build** mounts the current mod with the resulting executable and the selected game edition.

**Sources** [Sly3-Release/modgadget.h](../../../../Sly3-Release/modgadget.h) · [Sly3-Release/gadget_audio.h](../../../../Sly3-Release/gadget_audio.h) · [Sly3-Release/gadget_attachment.h](../../../../Sly3-Release/gadget_attachment.h) · [Sly3-Release/modlua.h](../../../../Sly3-Release/modlua.h) · [CMakePresets.json](../../../../CMakePresets.json).
