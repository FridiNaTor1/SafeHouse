# SlyForge runtime reference

Use the status and ABI together. **Tested** means the SDK catalog records validation for that operation. Standalone mods use ABI `0.1`. Vehicles and abilities use `behavior.2` with typed frames. A header can expose helpers that use the same host import. Permissions and available phases still apply.

For an overview start with [SDK headers](Headers.md), [character movement](Movement.md) and [point lights](Lighting.md). See [Mod settings](Mod-settings.md) for per-player overrides and [Mod assets](Mod-assets.md) for approved model and image handles. [HUD documents](Hud-documents.md) covers localization and input. The camera.release operation uses the existing camera::release helper.

## Guard collisions in vehicle.h

Use `bool slyforge::behavior::vehicle::knockOutGuard(const VehicleFrame& in, VehicleResult& out, float minKmh = 0.f)` during `GuardImpact`. This guest helper uses `behavior.vehicle` and the existing frame exchange. It requests damage equal to the remaining HP on an eligible patrol guard. It returns false without modifying the reply if the car is parked, the guard is ineligible, the impact is too slow or damage is disabled. Choose a fallback such as proportional damage when it returns false.

The effective impact speed is the lower of the approach speed and the relative closing speed along the contact normal. It must exceed the configured threshold and reach `minKmh`. The game checks contact, health and scripted reactions. A confirmed knockout uses the game's own animation and drops. Earlier hosts omit the `CanKnockOut` flag.

```cpp
// Inside the vehicle update switch in the Canal Coupe sample
case GuardImpact:
    vehicle::knockOutGuard(in, out, 25.f);
    break;
```

The example leaves slower hits at zero damage if the reply was initialized to zero. The full sample applies proportional damage in that case.

## What the mod controls

Each project has its own ID, permission list, model, configuration and C++ source. Build the project to update its WebAssembly module in a format 3 package. SafeHouse supplies the approved host calls, validates each reply and handles the actual simulation and rendering. Jetpack, Coupe and Taxi each use only two host imports. They read the current request with `sly_mod_read_frame` and send their decision with `sly_mod_submit_frame`. None requires a second mod. A service call is an explicit, optional contract.

Use the real `include/behavior.h` for your project before `<sly/frames.h>`. The typed helpers pass the correct payload size. In a Test World object callback, try `readFrame(ObjectFrame&)` first. Retry with `VehicleFrame` only for `SLY_E_INVALID_ARGUMENT`. Send one reply with the original header. Water objects can return `DeckResult` only after a successful `DefineDeck` negotiation. Road vehicles use `VehicleResult` for driving.

For a simple handling experiment, change the forward branch of the Taxi's `Control` case. Keep the 32 km/h setting. With the code below the vehicle targets 24 km/h on the flat test pad.

~~~cpp
if (in.flags & Forward) out.drive = in.maxSpeed * .75f;
else if (in.flags & Reverse) out.drive = -in.reverseSpeed;
~~~

On hosts with vehicle coin pickup, the driver can collect the normal coins scattered after a guard drops them. Empty pockets give no reward. Parked cars do not collect coins. A vehicle mod never needs to modify the balance.

The new `sly::log` and `sly::entity::state` calls require an updated host and reviewer built from this tree. Earlier preview executables reject imports they do not recognize. Request `player.read` and `entity.read` for the state query. Reacquire the private handle whenever the controlled object changes.

The catalog covers 19 game imports, 5 guest callbacks, 176 C++ helpers, 28 development operations and 6 desktop package commands. Helpers run inside the mod. Development operations are for the SDK and its test connection.

## Using the new commands

Calls in the [level](Levels.md), [scene](Scene-objects.md), [animation](Animation.md), [material](Materials.md), [environment](Environment.md), [gameplay](Gameplay.md) and [story](Story.md) guides use the command interface. A queued write returns a ticket. In a later update call `sly::command::getResult(ticket, status)`. Check the return code before reading `status`. Poll promptly because only the most recent eight results are retained. The next command can be submitted after the previous commit. Read-only queries are immediate. Use one mutation per module per update and at most eight queries through the command blocks in these guides.

[Debugging](Debugging.md) and [shader preview](Shaders.md) require a separate, explicitly enabled development session. The source and test fields describe the Windows build. The catalog counts documented operations. Overloads, record types and convenience functions in a header can share an entry.

## Tested (234)

### `behavior::readFrame`

Read the current request into a typed frame. Include <sly/frames.h> after the project behavior.h. Use AbilityFrame or VehicleFrame for gameplay, including ModelLayout and ModelPose. For Test World free objects try ObjectFrame first. Only retry as VehicleFrame on SLY_E_INVALID_ARGUMENT.

```text
int slyforge::behavior::readFrame(AbilityFrame& in) / readFrame(VehicleFrame& in) / readFrame(ObjectFrame& in)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/frames.h`

One successful read per callback. ObjectControl uses 60 bytes, AbilityFrame 64 and VehicleFrame 76. A size mismatch returns -3 before consuming the request. Duplicate or denied reads return -2. Branch on kind and phase after SLY_OK.

```cpp
if (slyforge::behavior::readFrame(in) != SLY_OK) return;
```

### `behavior::submitFrame`

Submit a typed reply with the original header. Include <sly/frames.h> after behavior.h. Use AbilityResult or VehicleResult for gameplay. Presentation uses PanelResult, MenuLayout uses MenuResult, Appearance uses StyleResult, MotionProfile uses MotionResult and GarageProfile uses GarageResult. After DefineParts, submit PartLayout for ModelLayout and PoseResult for ModelPose. During ObjectControl send ObjectResult for air or ordinary water. Use DeckResult for water only after negotiating DefineDeck and copy the header to motion.header.

```text
int slyforge::behavior::submitFrame(const Result& out)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/frames.h`

One successful reply per request. A mismatched type, kind, phase or size returns -3. Duplicate or denied replies return -2. ObjectResult is 32 bytes and DeckResult is 44. The host checks value limits after the callback. PanelResult needs hud.panel. MenuResult and GarageResult need ui.menu.

```cpp
if (slyforge::behavior::submitFrame(out) != SLY_OK) return;
```

### `log`

Write a diagnostic line with the approved mod ID to the game log. Use during initialization or updates.

```text
template<unsigned N> int sly::log(unsigned level, const char (&text)[N])
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `helper`
- **Permission** `runtime.basic`
- **Source** `guest/include/sly/sdk.h`

1 to 160 printable ASCII bytes per line. Use SLY_LOG_INFO, SLY_LOG_WARNING or SLY_LOG_ERROR. Up to four lines per module per 60 host frames, then SLY_E_LIMIT. Service and teardown callbacks cannot log.

```cpp
if (sly::log(SLY_LOG_INFO, "Garage ready") != SLY_OK) return;
```

### `version`

Read the packed ABI number. The high 16 bits hold the major version and the low 16 bits hold the minor version.

```text
int sly::version(unsigned& version)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `runtime.basic`
- **Source** `guest/include/sly/sdk.h`

Read the output only on SLY_OK. ABI 0.1 is encoded as 1. This number does not grant optional permissions.

```cpp
unsigned abi{};
if (sly::version(abi) != SLY_OK || abi != SLY_ABI_VERSION) return;
```

### `currentWorld`

Read the current world handle. Use it as an opaque identifier for this module.

```text
int sly::currentWorld(sly_handle_t& world)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `world.read`
- **Source** `guest/include/sly/sdk.h`

Requires world.read. Reacquire on world change or reload. A denied query leaves the output unchanged.

```cpp
sly_handle_t world{};
if (sly::currentWorld(world) != SLY_OK) return;
```

### `player::entity`

Get a private handle to the entity currently controlled by the player.

```text
int sly::player::entity(sly_handle_t& result)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `player.read`
- **Source** `guest/include/sly/sdk.h`

SLY_E_NOT_READY means no entity is controlled. Reacquire on a control change, world change or reload.

```cpp
sly_handle_t actor{};
if (sly::player::entity(actor) != SLY_OK) return;
```

### `entity::state`

Read the controlled object ID, class ID, flags, position in cm and velocity in cm/s from the same simulation sample.

```text
int sly::entity::state(sly_handle_t actor, sly::entity::State& out)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `entity.read`
- **Source** `guest/include/sly/sdk.h`

Standalone mods need player.read and entity.read. Get a fresh private handle after switching players, entering a car or leaving one. A stale handle returns -4, missing access returns -2. Outputs stay unchanged on failure. Check SLY_ENTITY_HAS_VELOCITY before using velocity.

```cpp
sly_handle_t actor{};
sly::entity::State state{};
if (sly::player::entity(actor) != SLY_OK) return;
if (sly::entity::state(actor, state) != SLY_OK) return;
if (state.flags & SLY_ENTITY_DRIVEN_VEHICLE) {
    // The player is driving a mod vehicle.
}
```

### `entity::position`

Read the controlled entity's world position in centimetres with Z up. Obtain the handle with player.read first.

```text
int sly::entity::position(sly_handle_t actor, sly_vec3_t& result)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `entity.read`
- **Source** `guest/include/sly/sdk.h`

SLY_E_STALE_HANDLE covers a zero, foreign or expired handle. The three output floats change only on SLY_OK.

```cpp
sly_handle_t actor{};
sly_vec3_t position{};
if (sly::player::entity(actor) != SLY_OK) return;
if (sly::entity::position(actor, position) != SLY_OK) return;
```

### `camera::state`

Read the main view at the start of this step with any current camera override applied.

```text
int sly::camera::state(sly::camera::View& view)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `helper`
- **Permission** `camera.read`
- **Source** `guest/include/sly/sdk.h`

The 40-byte view holds position in centimetres, forward and up axes, and vertical FOV in degrees. Wait on SLY_E_NOT_READY.

```cpp
sly::camera::View view{};
if (sly::camera::state(view) != SLY_OK) return;
```

### `camera::acquire`

Reserve the main view. Save the lease until this mode ends. A second request by this owner returns the existing lease.

```text
int sly::camera::acquire(sly_handle_t& lease)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `helper`
- **Permission** `camera.write`
- **Source** `guest/include/sly/sdk.h`

SLY_E_NOT_READY until a view exists. SLY_E_CONFLICT if another owner or the SDK preview controls it. Reading the view requires a separate camera.read grant.

```cpp
static sly_handle_t lease{};
if (!lease && sly::camera::acquire(lease) != SLY_OK) return;
```

### `camera::setView`

Set a fixed camera pose using a lease acquired earlier. The host normalizes the axes. Release on leaving this mode.

```text
int sly::camera::setView(sly_handle_t lease, const sly::camera::View& view)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `helper`
- **Permission** `camera.write`
- **Source** `guest/include/sly/sdk.h`

Each position component must be within ±1,000,000 cm. Use nonzero, nonparallel axes and vertical FOV 20–110 degrees. A bad pose returns SLY_E_INVALID_ARGUMENT.

```cpp
sly::camera::View view{{0.f, -500.f, 180.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}, 65.f};
if (sly::camera::setView(lease, view) != SLY_OK) return;
```

### `camera::setFov`

Change the vertical field of view using your camera lease. A new lease follows the game camera. A previously fixed pose stays fixed.

```text
int sly::camera::setFov(sly_handle_t lease, float degrees)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `helper`
- **Permission** `camera.write`
- **Source** `guest/include/sly/sdk.h`

Accepts 20–110 degrees inclusive. An invalid angle leaves the last accepted view unchanged.

```cpp
if (sly::camera::setFov(lease, 70.f) != SLY_OK) return;
```

### `camera::release`

End your camera override and return control to the game. Clear the saved lease on success.

```text
int sly::camera::release(sly_handle_t lease)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `helper`
- **Permission** `camera.write`
- **Source** `guest/include/sly/sdk.h`

Release once. A revoked or foreign lease returns SLY_E_STALE_HANDLE. A world change, module replacement or fault revokes the old lease.

```cpp
if (sly::camera::release(lease) == SLY_OK) lease = 0;
```

### `call`

Call an approved direct dependency. Both modules exchange one signed 32-bit value. Use the result only on SLY_OK.

```text
template<unsigned N> int sly::call(const char (&provider)[N], unsigned method, int value, int& result)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `helper`
- **Permission** `services.call.<id>`
- **Source** `guest/include/sly/sdk.h`

Use a provider ID literal of 1–64 bytes. At most eight calls per outer tick. Nested calls are denied. A failed provider can return SLY_E_INTERNAL.

```cpp
int result{};
if (sly::call("harbor-meter", 1u, 42, result) != SLY_OK) return;
```

### `hud::message`

Replace the single HUD message with a string literal. An empty string clears the message.

```text
template<unsigned N> int sly::hud::message(const char (&value)[N])
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `hud.write`
- **Source** `guest/include/sly/sdk.h`

Up to 48 printable ASCII bytes, excluding the terminator. Invalid text returns SLY_E_INVALID_ARGUMENT. Another owner returns SLY_E_CONFLICT. This host resolves %{input:Cross} and the other 15 digital buttons at draw time. The raw token counts toward the byte limit.

```cpp
if (sly::hud::message("Harbor ready") != SLY_OK) return;
```

### `hud::clear`

Clear the line owned by this module and make it available to another mod.

```text
int sly::hud::clear()
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `hud.write`
- **Source** `guest/include/sly/sdk.h`

Requires hud.write. An attempt to clear another mod's message returns SLY_E_CONFLICT.

```cpp
if (sly::hud::clear() != SLY_OK) return;
```

### `PanelResult::add`

Append one display command in draw order. A full panel returns false. The host validates each command after submission. Use Presentation and submit the completed panel once.

```text
bool PanelResult::add(PanelItem item)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `hud.panel`
- **Source** `guest/include/sly/panel.h`

Up to 12 items. Keep the whole item inside the 12 px margin of a 640 × 448 canvas. Use 0xRRGGBBAA with nonzero alpha. An empty panel hides the previous display.

```cpp
if (in.header.phase == Presentation) {
    PanelResult panel{in.header};
    PanelItem item{Rect, 32, 54, 190, 48, 0, 0x10172bed, {}};
    if (!panel.add(item)) return;
    if (submitFrame(panel) != SLY_OK) return;
    return;
}
```

### `PanelResult::rect`

Draw a solid rectangle at its top-left pixel. Use Presentation and submit the completed panel once.

```text
bool PanelResult::rect(int x, int y, int w, int h, unsigned color)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `hud.panel`
- **Source** `guest/include/sly/panel.h`

The host accepts widths 1–256 and heights 1–72. Up to 12 items. Keep the whole item inside the 12 px margin of a 640 × 448 canvas. Use 0xRRGGBBAA with nonzero alpha.

```cpp
if (in.header.phase == Presentation) {
    PanelResult panel{in.header};
    if (!panel.rect(32, 54, 190, 48, 0x10172bed)) return;
    if (submitFrame(panel) != SLY_OK) return;
    return;
}
```

### `PanelResult::bar`

Draw a horizontal percentage bar. Use Presentation and submit the completed panel once.

```text
bool PanelResult::bar(int x, int y, int w, int h, int percent, unsigned color)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `hud.panel`
- **Source** `guest/include/sly/panel.h`

Supply a whole percentage from 0 to 100. Width 1–256, height 1–72. Up to 12 items. Keep the whole item inside the 12 px margin of a 640 × 448 canvas. Use 0xRRGGBBAA with nonzero alpha.

```cpp
if (in.header.phase == Presentation) {
    PanelResult panel{in.header};
    if (!panel.bar(44, 86, 166, 5, 65, 0x56e7d7ff)) return;
    if (submitFrame(panel) != SLY_OK) return;
    return;
}
```

### `PanelResult::label`

Draw a line of plain text. The helper rejects null, empty and oversized strings. Use Presentation and submit the completed panel once.

```text
bool PanelResult::label(int x, int y, int size, const char* text, unsigned color = 0xeee6ffff)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `hud.panel`
- **Source** `guest/include/sly/panel.h`

At most four labels per panel. Use 1–23 printable ASCII characters at size 9–20. Reserve length × size pixels horizontally and size + 3 vertically. Up to 12 items. Keep the whole item inside the 12 px margin of a 640 × 448 canvas. Use 0xRRGGBBAA with nonzero alpha.

```cpp
if (in.header.phase == Presentation) {
    PanelResult panel{in.header};
    if (!panel.label(44, 62, 14, "Fuel 65%")) return;
    if (submitFrame(panel) != SLY_OK) return;
    return;
}
```

### `PanelResult::button`

Display the mapped button for this ability slot. Use Presentation and submit the completed panel once.

```text
bool PanelResult::button(int x, int y)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `hud.panel`
- **Source** `guest/include/sly/panel.h`

Ability panels only. One 24 × 16 prompt. Up to 12 items. Keep the whole item inside the 12 px margin of a 640 × 448 canvas. Use 0xRRGGBBAA with nonzero alpha.

```cpp
if (in.header.phase == Presentation) {
    PanelResult panel{in.header};
    if (!panel.button(44, 62)) return;
    if (submitFrame(panel) != SLY_OK) return;
    return;
}
```

### `Readout::append`

Append text to a zero-initialized readout and return the same object for chaining.

```text
Readout& Readout::append(const char* part)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `hud.panel`
- **Source** `guest/include/sly/panel.h`

Use a non-null, terminated string. The 24-byte buffer keeps at most 23 bytes and silently truncates overflow. Use printable ASCII for panel labels.

```cpp
if (in.header.phase == Presentation) {
    PanelResult panel{in.header};
    Readout text{};
    text.append("Fuel ").append("ready");
    if (!panel.label(44, 62, 14, text.text)) return;
    if (submitFrame(panel) != SLY_OK) return;
    return;
}
```

### `Readout::number`

Append an unsigned decimal number without a formatting library. Chain append to add the unit.

```text
Readout& Readout::number(unsigned value)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `hud.panel`
- **Source** `guest/include/sly/panel.h`

Allow up to ten digits for a 32-bit value. The complete readout fits 23 bytes plus its terminator. Longer output is truncated.

```cpp
if (in.header.phase == Presentation) {
    PanelResult panel{in.header};
    Readout text{};
    text.append("Fuel ").number(65u).append("%");
    if (!panel.label(44, 62, 14, text.text)) return;
    if (submitFrame(panel) != SLY_OK) return;
    return;
}
```

### `MenuResult::text`

Copy terminated text into a fixed vehicle menu field. An empty string selects the localized default. The helper rejects null or oversized strings before writing.

```text
template<unsigned N> static bool MenuResult::text(char (&dest)[N], const char* value)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `ui.menu`
- **Source** `guest/include/sly/menu.h`

Use plain UTF-8 without controls or & markup. Allow 47 bytes for title, prompt or row label and 95 for notice. Keep room for the terminator. The host checks encoding.

```cpp
if (in.header.phase == MenuLayout) {
    MenuResult menu{in.header};
    if (!MenuResult::text(menu.title, "Harbor garage")) return;
    if (!(in.flags & Driving) && !menu.add(Place)) return;
    if (submitFrame(menu) != SLY_OK) return;
    return;
}
```

### `MenuResult::add`

Append a Place or Remove row during MenuLayout. Empty labels use the game translation. Duplicate rows and oversized labels return false.

```text
bool MenuResult::add(MenuAction action, const char* label = "")
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `ui.menu`
- **Source** `guest/include/sly/menu.h`

Two unique rows at most. Use no rows while driving. Offer Remove only when Parked. Use at most 47 plain UTF-8 bytes for each label.

```cpp
if (in.header.phase == MenuLayout) {
    MenuResult menu{in.header};
    if (!(in.flags & Driving)) {
        if (!menu.add(Place)) return;
        if ((in.flags & Parked) && !menu.add(Remove)) return;
    }
    if (submitFrame(menu) != SLY_OK) return;
    return;
}
```

### `supportsMotion`

Check optional motion support during Register. For an accepted registration add DefineMotion to ability actions or road vehicle action. Reply once to MotionProfile with a zero-initialized MotionResult.

```text
bool slyforge::behavior::supportsMotion(const AbilityFrame& in) / supportsMotion(const VehicleFrame& in)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/motion.h`

Ability lower −250…0 cm, upper 0…350 cm, follow 0.04–0.8 s. Vehicle pitch delta ±30°, distance scale 0.75–1.5, door times 0.15–1.5 s, swing 0.25–1. Leave fields for the other role at zero.

```cpp
if (in.header.phase == Register) {
    out.action = AddToMenu;
    if (supportsMotion(in)) out.action |= DefineMotion;
}
```

### `StyleResult::polygon`

Append an ability icon layer. During Register check SupportsStyle and request DefineStyle on an accepted ability. Send the icon in Appearance.

```text
bool StyleResult::polygon(unsigned rgba, IconPoint... points)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability`
- **Source** `guest/include/sly/style.h`

Up to 20 layers. Use 3–7 corners with x within ±36 and y within ±34. The host checks coordinates and nonzero alpha. Zero trail lifetime disables particles.

```cpp
if (in.header.phase == Appearance) {
    StyleResult style{in.header};
    using P = IconPoint;
    if (!style.polygon(0x56e7d7ff, P{-16, 8}, P{0, -16}, P{16, 8})) return;
    if (submitFrame(style) != SLY_OK) return;
    return;
}
```

### `vehicle::knockOutGuard`

During GuardImpact request the remaining game health of an eligible patrol guard. The host supplies CanKnockOut for supported contacts. On false the reply stays unchanged for the project's fallback.

```text
bool slyforge::behavior::vehicle::knockOutGuard(const VehicleFrame& in, VehicleResult& out, float minKmh = 0.f)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.vehicle`
- **Source** `guest/include/sly/vehicle.h`

Requires Driving, no Parked flag, positive health and a positive finite damage coefficient. Impact must exceed the configured nonnegative threshold and meet minKmh. Older hosts omit the opt-in flag.

```cpp
if (in.header.phase == GuardImpact) {
    VehicleResult reply{in.header};
    vehicle::knockOutGuard(in, reply);
    if (submitFrame(reply) != SLY_OK) return;
    return;
}
```

### `sly_camera_get_state`

Read the camera at the start of the step plus the current override. Position in cm, Z up, vertical FOV in degrees.

```text
int sly_camera_get_state(sly_camera_view_t *out_view)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `camera.read`
- **Source** `guest/include/sly/sdk.h`

40 writable bytes. Wait for SLY_OK before reading the view.

```cpp
sly::camera::View view{};
if (sly::camera::state(view) != SLY_OK) return;
```

### `sly_camera_acquire`

Reserve the main view for this mod. Calling again returns your current lease.

```text
int sly_camera_acquire(sly_handle_t *out_lease)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `camera.write`
- **Source** `guest/include/sly/sdk.h`

One owner per world. SLY_E_CONFLICT if a different mod or SDK preview owns it. SLY_E_NOT_READY until a camera exists.

```cpp
sly_handle_t lease{};
if (sly::camera::acquire(lease) != SLY_OK) return;
```

### `sly_camera_set_view`

Set a fixed view until release. The host normalizes the forward and up axes.

```text
int sly_camera_set_view(sly_handle_t lease, const sly_camera_view_t *view)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `camera.write`
- **Source** `guest/include/sly/sdk.h`

Position within ±1,000,000 cm on each axis. Nonzero, nonparallel axes. FOV 20–110 degrees. Main single-player view only.

```cpp
sly_handle_t lease{};
if (sly::camera::acquire(lease) != SLY_OK) return;
sly::camera::View view{{0,-450,180},{0,1,-.2f},{0,0,1},60};
if (sly::camera::setView(lease, view) != SLY_OK) sly::camera::release(lease);
```

### `sly_camera_set_fov`

Adjust the vertical field of view. A fresh lease follows the game camera. A fixed view stays fixed.

```text
int sly_camera_set_fov(sly_handle_t lease, float degrees)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `camera.write`
- **Source** `guest/include/sly/sdk.h`

20–110 degrees inclusive. Invalid input leaves the last accepted view unchanged.

```cpp
sly_handle_t lease{};
if (sly::camera::acquire(lease) != SLY_OK) return;
if (sly::camera::setFov(lease, 65.f) != SLY_OK) sly::camera::release(lease);
```

### `sly_camera_release`

Restore normal camera control and invalidate this lease.

```text
int sly_camera_release(sly_handle_t lease)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `camera.write`
- **Source** `guest/include/sly/sdk.h`

Release once. A reload, fault or world change revokes it automatically.

```cpp
if (sly::camera::release(lease) == SLY_OK) lease = 0;
```

### `camera.preview`

Preview a vertical FOV while the development connection stays open.

```text
camera.preview({world, fovY}) → {active, fovY}
```

- **ABI** `JSON-RPC 2.0 / 3`
- **Kind** `ipc`
- **Permission** `dev.camera`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Explicit camera session in Test World only. Use a fresh world handle, 20–110 degrees. No automatic retry on timeout.

```text
SlyForge.Cli.exe camera-preview <pid> 65 5
```

### `camera.reset`

End your own preview. The CLI sends this when the preview ends.

```text
camera.reset({world}) → {active, fovY}
```

- **ABI** `JSON-RPC 2.0 / 3`
- **Kind** `ipc`
- **Permission** `dev.camera`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Use the same connection. Closing it also drops its lease.

```text
SlyForge.Cli.exe camera-preview <pid> 65 1
```

### `sly_runtime_log`

runtime.log writes a bounded line to the host diagnostic stream with the mod ID and severity. Pass a byte count excluding the terminator.

```text
int sly_runtime_log(unsigned level, const char *text, unsigned length)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `runtime.basic`
- **Source** `guest/include/sly/sdk.h`

1 to 160 printable ASCII bytes per line. Use SLY_LOG_INFO, SLY_LOG_WARNING or SLY_LOG_ERROR. Up to four lines per module per 60 host frames, then SLY_E_LIMIT. Service and teardown callbacks cannot log.

```cpp
if (sly::log(SLY_LOG_INFO, "Garage ready") != SLY_OK) return;
```

### `sly_runtime_get_api_version`

Writes the public ABI as major << 16 | minor. Returns 0 on success.

```text
int sly_runtime_get_api_version(unsigned *out_version)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `runtime.basic`
- **Source** `guest/include/sly/sdk.h`

4 writable bytes in guest memory. Invalid offsets return -3.

```cpp
unsigned version = 0;
if (sly_runtime_get_api_version(&version) != SLY_OK || version != SLY_ABI_VERSION) return SLY_E_UNSUPPORTED;
```

### `sly_ui_submit`

Submit a HUD or interactive menu from a standalone HUD mod. Use ui::submit in C++ to pass the canvas address and size. An empty non-modal canvas clears your own drawing.

```text
int sly_ui_submit(int offset, int size)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

Only in sly_mod_update. One successful 2440-byte Canvas per frame. A duplicate returns -6, invalid content -3. A modal menu needs ui.input and an available sample for this frame or returns -2.

```cpp
slyforge::ui::Canvas frame{};
if (sly_ui_submit(reinterpret_cast<int>(&frame), sizeof frame) != SLY_OK) return;
```

### `sly_ui_input`

Read mapped menu actions into an Input buffer. Use ui::input in C++ to pass the address and size. Missing input returns a sample with available set to zero.

```text
int sly_ui_input(int offset, int size)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `ui.input`
- **Source** `guest/include/sly/ui.h`

Only in sly_mod_update. Requires both ui.draw and ui.input. One successful 16-byte read per frame. Check SLY_OK, then available. No sample returns zeroed input. A duplicate returns -6, a bad buffer -3 and denied access -2.

```cpp
slyforge::ui::Input pad{};
if (sly_ui_input(reinterpret_cast<int>(&pad), sizeof pad) != SLY_OK || !pad.available) return;
```

### `ui::input`

Read pressed for new actions and held for continuous actions. Open on Toggle (hold L3 and tap L1). Release your modal menu on Back or lost availability. Use ui::submit each frame to keep the menu open.

```text
int slyforge::ui::input(ui::Input& out)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.input`
- **Source** `guest/include/sly/ui.h`

Only in sly_mod_update. Requires both ui.draw and ui.input. One successful 16-byte read per frame. Check SLY_OK, then available. No sample returns zeroed input. A duplicate returns -6, a bad buffer -3 and denied access -2.

```cpp
namespace ui = slyforge::ui;
static bool open = false;
static ui::Canvas menu{};
ui::Input pad{};
if (ui::input(pad) != SLY_OK || !pad.available || (pad.pressed & ui::Back))
    open = false;
else if (pad.pressed & ui::Toggle)
    open = !open;
menu.reset(open);
if (open) {
    menu.rect(160, 170, 320, 86, 0x10172bf5);
    menu.label(180, 184, 280, 20, "Harbor radio");
    menu.button(180, 218, ui::Back);
    menu.label(218, 220, 180, 14, "Close");
} else {
    menu.rect(32, 54, 166, 36, 0x10172bed);
    menu.button(40, 62, ui::LeftStick);
    menu.label(76, 64, 14, 14, "+");
    menu.button(90, 62, ui::Previous);
    menu.label(130, 64, 62, 14, "Menu");
}
if (ui::submit(menu) != SLY_OK) open = false;
```

### `ui::submit`

Publish your own Canvas. A non-modal canvas draws a HUD without taking control. Reset it and submit zero items to clear the drawing.

```text
int slyforge::ui::submit(const ui::Canvas& canvas)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

Only in sly_mod_update. One successful 2440-byte Canvas per frame. A duplicate returns -6, invalid content -3. A modal menu needs ui.input and an available sample for this frame or returns -2.

```cpp
namespace ui = slyforge::ui;
static ui::Canvas badge{};
badge.reset();
badge.rect(32, 54, 190, 48, 0x10172bed);
badge.label(44, 62, 166, 15, "Harbor radio");
badge.bar(44, 86, 166, 5, 65, 0x56e7d7ff);
if (ui::submit(badge) != SLY_OK) return;
```

### `ui::valid`

Check every active item locally before submitting the canvas. This C++ helper never submits or requests input.

```text
bool slyforge::ui::valid(const ui::Canvas& canvas)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

At most 32 items. Modal must be 0 or 1. An empty canvas must be non-modal.

```cpp
namespace ui = slyforge::ui;
ui::Canvas frame{};
frame.label(40, 60, 160, 16, "Dockside");
if (ui::valid(frame)) ui::submit(frame);
```

### `ui::Canvas::reset`

Start a new drawing without reallocating the canvas. The count resets to zero. Set interactive to true only while a menu has input focus.

```text
void slyforge::ui::Canvas::reset(bool interactive = false)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

Reset before drawing. Only the first count items are submitted. An interactive canvas needs at least one item and ui.input.

```cpp
namespace ui = slyforge::ui;
ui::Canvas frame{};
frame.reset();
if (ui::submit(frame) != SLY_OK) return;
```

### `ui::Canvas::add`

Append a complete Rect, Bar, Label or Button for drawing in insertion order. Use the named drawing methods for simpler calls.

```text
bool slyforge::ui::Canvas::add(const ui::Item& item)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

Up to 32 items. Keep all items inside 640 × 448. Use 0xRRGGBBAA with nonzero alpha. A failed addition leaves the canvas unchanged.

```cpp
namespace ui = slyforge::ui;
ui::Canvas frame{};
ui::Item tile{ui::Rect, 32, 54, 190, 48, 0, 0x10172bed, {}};
if (!frame.add(tile)) return;
if (ui::submit(frame) != SLY_OK) return;
```

### `ui::Canvas::rect`

Paint a solid rectangle from its top-left corner. Add it before labels to create a backdrop.

```text
bool slyforge::ui::Canvas::rect(int x, int y, int width, int height, unsigned rgba)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

Width and height must be positive. Keep all items inside 640 × 448. Use 0xRRGGBBAA with nonzero alpha. A failed addition leaves the canvas unchanged.

```cpp
namespace ui = slyforge::ui;
ui::Canvas frame{};
if (!frame.rect(32, 54, 190, 48, 0x10172bed)) return;
if (ui::submit(frame) != SLY_OK) return;
```

### `ui::Canvas::bar`

Draw a horizontal percentage bar. Put a darker rectangle behind it for the empty portion.

```text
bool slyforge::ui::Canvas::bar(int x, int y, int width, int height, int percent, unsigned rgba)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

Use an integer percentage from 0 to 100. Keep all items inside 640 × 448. Use 0xRRGGBBAA with nonzero alpha. A failed addition leaves the canvas unchanged.

```cpp
namespace ui = slyforge::ui;
ui::Canvas frame{};
frame.rect(44, 86, 166, 5, 0x33405eff);
if (!frame.bar(44, 86, 166, 5, 65, 0x56e7d7ff)) return;
if (ui::submit(frame) != SLY_OK) return;
```

### `ui::Canvas::label`

Write one line of text. Width limits the printed line. Use button for mapped prompts.

```text
bool slyforge::ui::Canvas::label(int x, int y, int width, int size, const char* text, unsigned rgba = 0xffffffffu)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

Use 1–47 printable ASCII characters without & markup. Size 8–32. Keep all items inside 640 × 448. Use 0xRRGGBBAA with nonzero alpha. A failed addition leaves the canvas unchanged. This host resolves %{input:Cross} and the other 15 digital buttons at draw time. The raw token counts toward the byte limit.

```cpp
namespace ui = slyforge::ui;
ui::Canvas frame{};
if (!frame.label(44, 62, 166, 15, "Harbor radio")) return;
if (ui::submit(frame) != SLY_OK) return;
```

### `ui::Canvas::button`

Draw a mapped button prompt. This only displays the symbol. Read actions separately with ui::input when the mod has ui.input.

```text
bool slyforge::ui::Canvas::button(int x, int y, unsigned action, unsigned rgba = 0xffffffffu)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `ui.draw`
- **Source** `guest/include/sly/ui.h`

Use Confirm, Back, Previous, Next or the display-only LeftStick. The prompt occupies 36 × 20 pixels. Keep all items inside 640 × 448. Use 0xRRGGBBAA with nonzero alpha. A failed addition leaves the canvas unchanged.

```cpp
namespace ui = slyforge::ui;
ui::Canvas frame{};
if (!frame.button(180, 218, ui::Back)) return;
frame.label(218, 220, 180, 14, "Close");
if (ui::submit(frame) != SLY_OK) return;
```

### `sly_hud_set_message`

Replace the current HUD message. Use length 0 to clear it. Returns 0 on success.

```text
int sly_hud_set_message(const char *text, unsigned length)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `hud.write`
- **Source** `guest/include/sly/sdk.h`

Up to 48 printable ASCII bytes without a terminator. Invalid text returns -3 and excess length returns -6. This host resolves %{input:Cross} and the other 15 digital buttons at draw time. The raw token counts toward the byte limit.

```cpp
sly::hud::message("Hello from SlyForge");
```

### `sly_mod_init`

Called when the host activates this instance. Return 0 to accept activation.

```text
int sly_mod_init(void)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `export`
- **Permission** `runtime.basic`
- **Source** `guest/include/sly/sdk.h`

Once per instance. A nonzero result rejects the module.

```cpp
extern "C" int sly_mod_init() { return SLY_OK; }
```

### `sly_mod_update`

Process a simulation interval in seconds. A behavior module handles one tagged request per callback.

```text
void sly_mod_update(float seconds)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `export`
- **Permission** `runtime.basic`
- **Source** `guest/include/sly/sdk.h`

100000 instructions per callback. Up to 128 host attempts per mod across callbacks in one outer tick. Do not retain frame pointers.

```cpp
extern "C" void sly_mod_update(float seconds) { (void)seconds; }
```

### `sly_mod_event`

Optional. Define SLY_EVENT once at file scope. The host signals world loaded after initialization and world unloading before shutdown. Both payload arguments are zero.

```text
void sly_mod_event(unsigned type, unsigned payload_offset, unsigned payload_length)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `export`
- **Permission** `runtime.basic`
- **Source** `guest/include/sly/sdk.h`

100000 instructions per callback. Host calls are denied during unloading. No cleanup callback is guaranteed after a trap.

```cpp
SLY_EVENT(unsigned type, unsigned, unsigned) {
    if (type == SLY_WORLD_LOADED) {
        // Initialize your local world state.
    } else if (type == SLY_WORLD_UNLOADING) {
        // Release local state without host calls.
    }
}
```

### `sly_mod_shutdown`

Release guest-owned state on orderly shutdown. Host revocation also runs if the module traps.

```text
void sly_mod_shutdown(void)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `export`
- **Permission** `runtime.basic`
- **Source** `guest/include/sly/sdk.h`

All host requests are denied during shutdown. Never depend on this callback after a trap.

```cpp
extern "C" void sly_mod_shutdown() {}
```

### `sly_mod_read_frame`

Read the current authorized simulation snapshot. Check header.kind and header.phase. ABI 2 adds Register, Eligibility, Activate, Deactivate, Propulsion, Interaction, Placement, GuardImpact and WaterContact. With hud.panel, Presentation (16) supplies a zero-time snapshot while equipped or driving. AbilityFrame includes slotIndex and display flags in context. VehicleFrame includes speedKmh, health and maxHealth. During ability Register check context for SupportsStyle before adding DefineStyle to a nonzero registration. Appearance (18) follows once at zero elapsed time. With ui.menu, MenuLayout (17) requests a vehicle menu using flags (Driving, Parked, MenuOpen), health, door distances and language. For behavior.2 use supportsMotion(frame) from sly/motion.h in Register. Add DefineMotion only to a nonzero registration. MotionProfile (19) requests one zero-time reply before activation. A vehicle with ui.menu can request DefineGarage if supportsGarage(frame) is true in Register. GarageProfile (20) then requests one card at zero elapsed time. With supportsParts(in), add DefineParts to an accepted registration. The host requests ModelLayout (21) once and ModelPose (22) during eligible simulation ticks. With DefineObject in Test World, read ObjectControl (23) into ObjectFrame before trying VehicleFrame. Local coordinates are metres with Y up. For water use supportsDeck(in) at Register to request DefineDeck. During ObjectControl check OnDeck and the other DeckState flags in held.

```text
int sly_mod_read_frame(void *dst, unsigned bytes)
```

- **ABI** `behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `behavior.jetpack / behavior.coupe / behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/behavior.h`

One successful read per update. AbilityFrame 64 bytes, VehicleFrame 76, ObjectFrame 60. ABI 1 uses JetpackFrame or CoupeFrame. Wrong size -3 leaves the frame available. Duplicate or denied -2.

```cpp
slyforge::behavior::JetpackFrame frame{};
if (sly_mod_read_frame(&frame, sizeof frame) != 0) return;
```

### `supportsParts`

During Register, check whether this host can animate rigid GLB parts. Include <sly/pose.h> after behavior.h. Add DefineParts to an accepted registration using out.action for a vehicle or out.actions for an ability. Keep the existing slot and any other options.

```text
bool slyforge::behavior::supportsParts(const AbilityFrame& in) / supportsParts(const VehicleFrame& in)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/pose.h`

Only on behavior.2 hosts that advertise SupportsParts in Register. Older hosts skip both pose phases. A request requires one ModelLayout reply before activation.

```cpp
if (in.header.phase == Register && out.action && supportsParts(in))
    out.action |= DefineParts;
```

### `PartLayout::add`

In ModelLayout after DefineParts, list the drawable GLB nodes that your mod will move. Choose Project → Generate C++ model header and include your generated header. Use a zero-based node index from your own model, never a mesh index or a joint slot.

```text
bool slyforge::behavior::PartLayout::add(unsigned node)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/pose.h`

One layout with 1–32 unique mesh nodes. Returns false on duplicate, full layout or index above 2147483647. The host checks the actual model. Restart the world when changing the layout.

```cpp
if (in.header.phase == ModelLayout) {
    PartLayout layout{in.header};
    if (!layout.add(model_body::node_rear_deck.index)) return;
    if (sly_mod_submit_frame(&layout, sizeof layout) != SLY_OK) return;
    return;
}
```

### `PoseResult::add`

In ModelPose, rotate a registered mesh node around any point and axis, then translate it. Use model space in metres, +Y up, +Z forward and right-handed degrees.

```text
bool slyforge::behavior::PoseResult::add(unsigned node, PoseVector pivot, PoseVector axis, float degrees, PoseVector offset = {})
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/pose.h`

One entry per declared node, at most 32. The host requires finite components, pivot and axis within ±1000, offset within ±100 m and angle within ±3600°. A nonzero rotation needs squared axis length at least 1e-10. The builder checks capacity, duplicate and index range only.

```cpp
if (in.header.phase == ModelPose) {
    PoseResult pose{in.header};
    const auto& part = model_body::node_rear_deck;
    if (!pose.add(part.index, {0.f, .8f, -1.02f},
                  {1.f, 0.f, 0.f}, 35.f, {0.f, .04f, 0.f})) return;
    if (sly_mod_submit_frame(&pose, sizeof pose) != SLY_OK) return;
    return;
}
```

### `PoseResult::hinge`

In ModelPose, pass a generated mesh node and a model-space point. Use a custom pivot or an attachment’s node.model_pivot. The hinge uses mesh.index and the point’s x, y and z.

```text
template<class Node, class Point> bool slyforge::behavior::PoseResult::hinge(const Node& mesh, const Point& pivot, PoseVector axis, float degrees, PoseVector offset = {})
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/pose.h`

Same constraints as PoseResult::add. Declare the drawable node in ModelLayout. Several nodes may share a pivot. The axis is in model space. This visual change leaves skin weights, physics and collisions unchanged.

```cpp
if (in.header.phase == ModelPose) {
    PoseResult pose{in.header};
    const auto& part = model_body::node_rear_deck;
    PoseVector pivot{0.f, .8f, -1.02f};
    if (!pose.hinge(part, pivot, {1.f, 0.f, 0.f}, 35.f)) return;
    if (sly_mod_submit_frame(&pose, sizeof pose) != SLY_OK) return;
    return;
}
```

### `PoseResult::move`

In ModelPose, apply only a model-space offset to a registered node. This example lifts a mesh by 12 cm. Send the desired offset each simulation tick.

```text
bool slyforge::behavior::PoseResult::move(unsigned node, PoseVector offset)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/pose.h`

Finite offsets up to ±100 m per component. Use each declared node once. Omit a node or send an empty PoseResult to clear its delta. To combine rotation and movement, supply the offset to add or hinge.

```cpp
if (in.header.phase == ModelPose) {
    PoseResult pose{in.header};
    if (!pose.move(model_body::node_rear_deck.index,
                   {0.f, .12f, 0.f})) return;
    if (sly_mod_submit_frame(&pose, sizeof pose) != SLY_OK) return;
    return;
}
```

### `supportsGarage`

Check for the optional garage card in Register. Include <sly/garage.h> after behavior.h. Keep AddToMenu on an older runtime. Combine DefineGarage with DefineMotion if both are available.

```text
bool slyforge::behavior::supportsGarage(const VehicleFrame& in)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `ui.menu`
- **Source** `guest/include/sly/garage.h`

Only for a behavior.2 vehicle with ui.menu. Request DefineGarage once on an accepted registration.

```cpp
if (in.header.phase == Register) {
    out.action = AddToMenu;
    if (supportsGarage(in)) out.action |= DefineGarage;
}
```

### `garage::car`

Create an outlined roadster icon with custom trim and paint. Include <sly/frames.h> after behavior.h for this typed example. Request DefineGarage via supportsGarage in Register. Submit this card once in GarageProfile. Matching category labels group vehicles from separate mods.

```text
GarageResult slyforge::behavior::garage::car(Header header, const char* category, const char* name, unsigned accent = 0xf3bd59ff, unsigned paint = 0x228fa5ff)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `ui.menu`
- **Source** `guest/include/sly/garage.h`

Plain UTF-8 category (1–31 bytes) and name (1–47 bytes). No & markup, controls or surrounding spaces. Use 0xRRGGBBAA colours with nonzero alpha. Invalid values stop activation. Categories affect the menu only.

```cpp
if (in.header.phase == GarageProfile) {
    auto card = garage::car(in.header, "Cars", "Harbor Taxi", 0x62d1eaff, 0xf0af32ff);
    if (submitFrame(card) != SLY_OK) return;
    return;
}
```

### `garage::icon`

Pick Car, Ship, Bike, Plane, Helicopter or Rocket as the menu icon. Include <sly/frames.h> after behavior.h for this typed example. Request DefineGarage via supportsGarage in Register. Submit the card once in GarageProfile. Choose a shared category to group vehicles across mods.

```text
GarageResult slyforge::behavior::garage::icon(Header header, garage::Shape shape, const char* category, const char* name, unsigned accent = 0xf3bd59ff, unsigned paint = 0x228fa5ff)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `ui.menu`
- **Source** `guest/include/sly/garage.h`

This changes the menu icon only. Use 1–31 UTF-8 bytes for the category and 1–47 for the vehicle name. No & markup, controls or surrounding spaces. Use 0xRRGGBBAA colours with nonzero alpha.

```cpp
if (in.header.phase == GarageProfile) {
    auto card = garage::icon(in.header, garage::Shape::Bike, "Bikes", "Harbor Rider");
    if (submitFrame(card) != SLY_OK) return;
    return;
}
```

### `GarageResult::polygon`

Paint a layer of your own garage icon. Include <sly/frames.h> after behavior.h for this typed example. Call in GarageProfile after requesting DefineGarage in Register. Add layers from back to front and submit the finished card once.

```text
bool GarageResult::polygon(unsigned rgba, IconPoint... points)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `ui.menu`
- **Source** `guest/include/sly/garage.h`

1–20 layers with 3–7 corners each. Use x from -36 to 36 and y from -34 to 34 relative to the centre, right and down. Supply 0xRRGGBBAA with nonzero alpha. The helper returns false on overflow, transparent colour or invalid coordinates.

```cpp
if (in.header.phase == GarageProfile) {
    GarageResult card{in.header, "Ships", "Harbor Boat", 0xffc362ff};
    using P = IconPoint;
    card.polygon(0xffc362ff, P{-30,4}, P{30,4}, P{19,17}, P{-17,17});
    card.polygon(0xe4fafaff, P{-2,-24}, P{-2,0}, P{-23,0});
    if (submitFrame(card) != SLY_OK) return;
    return;
}
```

### `vehicle::placement`

Choose parking sites during Placement. The game checks enabled sites in order, front, left and right. Clearance runs from the player to the nearest body edge. Use None to cancel.

```text
bool slyforge::behavior::vehicle::placement(const VehicleFrame& in, VehicleResult& out, vehicle::Sites sites, float clearanceCm)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.vehicle`
- **Source** `guest/include/sly/vehicle.h`

Use Sites::None, Front, Left, Right, FrontLeft, FrontRight, Sides or All. Clearance is 75–600 cm for active sites. Invalid requests return false without changing out.

```cpp
if (in.header.phase == Placement) {
    VehicleResult out{in.header};
    vehicle::placement(in, out, vehicle::Sites::FrontRight, 115.f);
    sly_mod_submit_frame(&out, sizeof out);
    return;
}
```

### `vehicle::interaction`

Decide when to offer the menu, let a player enter a parked vehicle or let a driver exit. Set menuOnFoot, enter, exit, doorDistanceCm and doorHeightCm. Use MenuLayout with ui.menu for button and label changes.

```text
bool slyforge::behavior::vehicle::interaction(const VehicleFrame& in, VehicleResult& out, vehicle::Access access = {})
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.vehicle`
- **Source** `guest/include/sly/vehicle.h`

Interaction only. Door distance and height limits each range from 0 to 300 cm. Entry requires positive health. The host checks input ownership and floor clearance. Invalid requests leave out unchanged.

```cpp
if (in.header.phase == Interaction) {
    VehicleResult out{in.header};
    vehicle::Access access{};
    access.doorDistanceCm = 145.f;
    access.doorHeightCm = 155.f;
    vehicle::interaction(in, out, access);
    sly_mod_submit_frame(&out, sizeof out);
    return;
}
```

### `vehicle::approach`

Tune the walk to the driver door after vehicle::interaction permits entry. Set reachCm, walkFraction and timeoutSeconds, then submit the same result. Older runtimes retain their usual walk.

```text
bool slyforge::behavior::vehicle::approach(const VehicleFrame& in, VehicleResult& out, vehicle::Approach settings)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.vehicle`
- **Source** `guest/include/sly/vehicle.h`

Interaction only. Requires Parked, AllowDoor and SupportsApproach. Reach 5–150 cm, speed fraction 0.1–1 and time 0.2–5 seconds. Unavailable or invalid settings return false without changing out.

```cpp
if (in.header.phase == Interaction) {
    VehicleResult out{in.header};
    if (vehicle::interaction(in, out) && (out.action & AllowDoor))
        vehicle::approach(in, out, {43.f, .55f, 2.f});
    sly_mod_submit_frame(&out, sizeof out);
    return;
}
```

### `vehicle::water`

Respond to WaterContact. KeepGoing declines sinking. Sink always uses a safe exit. SinkIfFatalAllowed requests driver death only while driving with FatalEnabled, otherwise it uses a normal sink.

```text
bool slyforge::behavior::vehicle::water(const VehicleFrame& in, VehicleResult& out, vehicle::Water mode, float seconds = 1.6f, float speedCmPerSecond = 130.f)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.vehicle`
- **Source** `guest/include/sly/vehicle.h`

Sinking requires SinkEnabled and depth at or above the configured threshold. Duration 0.1–5 seconds, speed 1–500 cm/s. KeepGoing adds no buoyancy. Invalid requests leave out unchanged.

```cpp
if (in.header.phase == WaterContact) {
    VehicleResult out{in.header};
    vehicle::water(in, out, vehicle::Water::Sink, 1.6f, 130.f);
    sly_mod_submit_frame(&out, sizeof out);
    return;
}
```

### `setApproach`

Choose the walk to the driver door. Call during Interaction after granting AllowDoor for a parked vehicle. Submit the same result. Returns false without changing it if unavailable or invalid.

```text
bool slyforge::behavior::setApproach(const VehicleFrame& in, VehicleResult& out, float reachCm, float walkFraction, float timeoutSeconds)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.vehicle`
- **Source** `guest/include/sly/behavior.h`

Guest C++ helper in include/behavior.h. Requires SupportsApproach. Reach 5–150 cm, speed fraction 0.1–1, time 0.2–5 seconds. Check collision clearance before reducing reach.

```cpp
if (in.header.phase == Interaction && (in.flags & Parked) && in.doorDistanceCm <= 145.f && in.doorHeightCm <= 155.f) {
    out.action |= AllowDoor;
    setApproach(in, out, 43.f, .55f, 2.f);
}
```

### `sly_mod_submit_frame`

Submit the computed response to the host adapter. Keep the request kind and phase. A zero action can veto activation or interaction. Invalid responses quarantine the module.

```text
int sly_mod_submit_frame(const void *src, unsigned bytes)
```

- **ABI** `behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `behavior.jetpack / behavior.coupe / behavior.ability / behavior.vehicle`
- **Source** `guest/include/sly/behavior.h`

Once following read. AbilityResult 24 bytes or VehicleResult 28. Only Presentation uses PanelResult (636 bytes, up to 12 items, include sly/panel.h). An empty list hides this instrument. Appearance uses StyleResult (460 bytes, sly/style.h) with up to 20 icon layers and optional trail. MenuLayout uses MenuResult (312 bytes, sly/menu.h). Set doorButton, title, prompt, notice and up to two unique rows (Place and, if parked, Remove). No rows while driving. Empty text uses localized defaults. GarageProfile uses GarageResult (496 bytes, sly/garage.h). Provide a category, name, accent and 1–20 polygon layers or use garage::car or garage::icon. MotionProfile uses MotionResult (40 bytes, sly/motion.h). Only set the fields for this role. Ability adjusts vertical follow. Vehicle adjusts relative pitch, distance and hinge motion. The optional pose.h extension to behavior.2 returns PartLayout (140 bytes) for ModelLayout and PoseResult (1420 bytes) for ModelPose. ABI 1 uses JetpackResult or CoupeResult. Invalid header -3, duplicate or denied -2. ObjectResult (32 bytes) uses m/s. Forward and lateral speed are limited to 50, air ascent to 25, yaw rate to 180 degrees per second, pitch and roll to 75 degrees in air or 20 on water. Water ascent must be zero. After opting into DefineDeck submit DeckResult (44 bytes) with an ObjectResult motion, a DeckAction and two walk inputs in [-1, 1].

```cpp
if (sly_mod_submit_frame(&result, sizeof result) != 0) return;
```

### `sly_mod_call`

Call a service on a direct required mod. Use Build → Required mods to request access. Returns 0 and writes one signed 32-bit result on success.

```text
int sly_mod_call(const char *provider, unsigned length, unsigned method, int value, int *out_result)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `import`
- **Permission** `services.call.<id>`
- **Source** `guest/include/sly/sdk.h`

Approved direct provider ID up to 64 bytes. Up to 8 service requests per mod across callbacks in the same outer tick. Denied -2, invalid arguments -3, limit -6, provider failure -8. No nested calls.

```cpp
int result = 0;
if (sly::call("outback-survey-jetpack", 1, 0, result) != SLY_OK) return;
```

### `sly_mod_service`

Implement this optional callback once at file scope using SLY_SERVICE. Document each method number, input, result and supported version for consumers.

```text
int sly_mod_service(unsigned method, int value)
```

- **ABI** `0.1 / behavior.1 / behavior.2`
- **Kind** `export`
- **Permission** `services.provide`
- **Source** `guest/include/sly/sdk.h`

One 32-bit method, argument and result. Up to 10000 instructions per call. Host operations are disabled inside the callback.

```cpp
SLY_SERVICE(unsigned method, int value) {
    return method == 1 ? value : -1;
}
```

### `session.hello`

Authenticate this pipe connection. The SDK keeps the token private and requests either lifecycle history or timing on a dedicated connection.

```text
session.hello({token, events?, profile?}) → {authenticated}
```

- **ABI** `JSON-RPC 2.0 / 1`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Windows Test World with --dev-inspect only. Local, read-only. The CLI handles authentication. Use the PID returned by discover.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `runtime.getProfile`

Inspect accumulated guest time, calls, linear memory and stop reasons in the current Test World. Request profile=true at session.hello on a separate connection.

```text
runtime.getProfile({world}) → {frame, ticks, elapsedNs, peakNs, overruns, budgetNs, hostCallLimit, serviceCallLimit, updateInstructionLimit, mods}
```

- **ABI** `JSON-RPC 2.0 / 2–4 + profile`
- **Kind** `ipc`
- **Permission** `dev.profile`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Read only. Supply the current world handle. Service time is charged to its caller. The time target is cooperative. Instruction counts show the limit only.

```text
SlyForge.Cli.exe profile <pid>
```

### `runtime.ping`

Check that the authenticated session responds.

```text
runtime.ping() → {pong}
```

- **ABI** `JSON-RPC 2.0 / 1`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Windows Test World with --dev-inspect only. Local, read-only. The CLI handles authentication. Use the PID returned by discover.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `runtime.getVersion`

Read the inspection protocol and development channel. This does not identify a guest ABI.

```text
runtime.getVersion() → {protocol, runtime, channel}
```

- **ABI** `JSON-RPC 2.0 / 1`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Windows Test World with --dev-inspect only. Local, read-only. The CLI handles authentication. Use the PID returned by discover.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `runtime.getCapabilities`

Read the session permissions, frame limit and allowed inspection methods.

```text
runtime.getCapabilities() → {read, write, maxFrame, methods}
```

- **ABI** `JSON-RPC 2.0 / 1`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Windows Test World with --dev-inspect only. Local, read-only. The CLI handles authentication. Use the PID returned by discover.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `engine.getState`

Read the most recent simulation snapshot. The serial identifies this instance, not the level number. Zero means no ready world.

```text
engine.getState() → {inWorld, frame, worldSerial}
```

- **ABI** `JSON-RPC 2.0 / 1`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Windows Test World with --dev-inspect only. Local, read-only. The CLI handles authentication. Use the PID returned by discover.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `world.getCurrent`

Pin the current world, frame, instance, record, menu state and spatial object count. Returns an opaque handle on this connection.

```text
world.getCurrent() → snapshot
```

- **ABI** `JSON-RPC 2.0 / 2`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Test World developer session. Snapshot expires on refresh, world change, reauthentication or disconnect. Units are centimetres and seconds.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `sly_world_get_current`

Request an opaque world handle with world.read. The handle expires on world unload. Corresponds to world.getCurrent.

```text
int sly_world_get_current(sly_handle_t *out_world)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `world.read`
- **Source** `guest/include/sly/sdk.h`

8 writable guest bytes. Requires a separate explicit world.read grant. Invalid offset -3, denied -2.

```cpp
sly_handle_t world = 0;
if (sly::currentWorld(world) != 0) return;
```

### `world.listEntities`

List 1 to 256 active spatial objects at a time. Start at cursor 0. Stop at null next. Read truncated on the snapshot before treating the list as complete.

```text
world.listEntities({world, cursor, count}) → {entities, next}
```

- **ABI** `JSON-RPC 2.0 / 2`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Test World developer session. Snapshot expires on refresh, world change, reauthentication or disconnect. Units are centimetres and seconds.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `sly_entity_get_state`

entity.getState returns 36 bytes for the controlled entity, including oid, cid, flags, position and velocity. Bits 1, 2 and 4 indicate controlled, driven mod vehicle and available velocity.

```text
int sly_entity_get_state(sly_handle_t entity, sly_entity_state_t *out_state)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `entity.read`
- **Source** `guest/include/sly/sdk.h`

Standalone mods need player.read and entity.read. Get a fresh private handle after switching players, entering a car or leaving one. A stale handle returns -4, missing access returns -2. Outputs stay unchanged on failure. Check SLY_ENTITY_HAS_VELOCITY before using velocity.

```cpp
sly_handle_t actor{};
sly::entity::State state{};
if (sly::player::entity(actor) != SLY_OK) return;
if (sly::entity::state(actor, state) != SLY_OK) return;
if (state.flags & SLY_ENTITY_DRIVEN_VEHICLE) {
    // The player is driving a mod vehicle.
}
```

### `sly_entity_get_position`

entity.getPosition copies the controlled entity's world position in centimetres, Z up. Returns -4 for stale or foreign handles and -2 without entity.read.

```text
int sly_entity_get_position(sly_handle_t entity, sly_vec3_t *out_position)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `entity.read`
- **Source** `guest/include/sly/sdk.h`

12 writable bytes, three finite floats. Request player.read to acquire the entity first. Outputs are unchanged on denial.

```cpp
sly_vec3_t position{};
if (sly::entity::position(entity, position) != SLY_OK) return;
```

### `entity.getTransform`

Read the world matrix on the pinned snapshot. 16 column-major floats. Translation occupies indices 12 to 14.

```text
entity.getTransform({entity}) → {matrix}
```

- **ABI** `JSON-RPC 2.0 / 2`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Test World developer session. Snapshot expires on refresh, world change, reauthentication or disconnect. Units are centimetres and seconds.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `sly_gadget_get_state`

Read ownership, slot bindings, held slots and an accepted action counter for one stock item in this edition. Temporary mission loans count as owned.

```text
int sly_gadget_get_state(unsigned item, sly_gadget_state_t *out_state)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `gadget.read`
- **Source** `guest/include/sly/sdk.h`

Provide 16 writable bytes. Requires a controlled player and a known regional item. Check the return status before reading. Passive items have no activation counter changes.

```cpp
sly_gadget_state_t s = {0};
if (sly_gadget_get_state(33u, &s) != SLY_OK) return;
if (!s.owned) return;
```

### `gadget::state`

Query the player's stock item. Bits 0 to 2 in assignedMask and heldMask identify the three action slots. Compare acceptedSerial between updates to detect accepted input.

```text
int sly::gadget::state(unsigned item, sly::gadget::State& out)
```

- **ABI** `0.1`
- **Kind** `helper`
- **Permission** `gadget.read`
- **Source** `guest/include/sly/sdk.h`

Read only. Reset your baseline on world changes. Acceptance does not guarantee a completed effect.

```cpp
sly::gadget::State s{};
if (sly::gadget::state(33u, s) != SLY_OK) return;
if (s.heldMask) sly::hud::message("Holding");
```

### `supportsObject`

Check free-object support on a Vehicle registration frame in Test World. Opt in with DefineObject for the declared air or water mode. Use the same header when replying. Include <sly/frames.h> after the project behavior.h for this typed example.

```text
bool slyforge::behavior::supportsObject(const VehicleFrame& in)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.vehicle`
- **Source** `guest/include/sly/object.h`

Use the dedicated Test World launch. ObjectControl reads a 60-byte ObjectFrame. Submit one 32-byte ObjectResult or, with negotiated DefineDeck, one 44-byte DeckResult. Water requires zero vertical speed. This does not register a road vehicle.

```cpp
using namespace slyforge::behavior;
VehicleFrame in{};
if (readFrame(in) != SLY_OK || !supportsObject(in)) return;
VehicleResult out{};
out.header = in.header;
out.action = AddToMenu | DefineObject;
if (submitFrame(out) != SLY_OK) return;
```

### `supportsDeck`

Check for a walkable water object during Test World registration. Keep the result and set DefineDeck alongside DefineObject only when accepted. After opting in, read the OnDeck, AtPort, AtStarboard, StationReady and ReturningToHelm bits in ObjectFrame.held. Include <sly/frames.h> after the project behavior.h for this typed example.

```text
bool slyforge::behavior::supportsDeck(const VehicleFrame& in)
```

- **ABI** `behavior.2`
- **Kind** `helper`
- **Permission** `behavior.vehicle`
- **Source** `guest/include/sly/object.h`

Water only. Submit one 44-byte DeckResult on ObjectControl after opting in. Choose Stay, LeaveHelm, TakeHelm or UseStation and keep walkRight and walkForward in [-1, 1]. Otherwise keep sending 32-byte ObjectResult replies.

```cpp
using namespace slyforge::behavior;
VehicleFrame in{};
if (readFrame(in) != SLY_OK || !supportsObject(in)) return;
VehicleResult out{};
out.header = in.header;
out.action = AddToMenu | DefineObject;
if (supportsDeck(in)) out.action |= DefineDeck;
if (submitFrame(out) != SLY_OK) return;
```

### `sly_player_get_entity`

player.getEntity returns an opaque handle for the currently controlled entity. Returns -5 without an active player and -2 without player.read.

```text
int sly_player_get_entity(sly_handle_t *out_entity)
```

- **ABI** `0.1`
- **Kind** `import`
- **Permission** `player.read`
- **Source** `guest/include/sly/sdk.h`

8 writable bytes. Handles are private to the instance and expire on control change, unload or replacement.

```cpp
sly_handle_t entity{};
if (sly::player::entity(entity) != SLY_OK) return;
```

### `player.getState`

Read the controlled spatial object, its centre and velocity. All fields are null when no valid actor is available.

```text
player.getState({world}) → {entity, position, velocity}
```

- **ABI** `JSON-RPC 2.0 / 2`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Test World developer session. Snapshot expires on refresh, world change, reauthentication or disconnect. Units are centimetres and seconds.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `camera.getState`

Read available first. A valid camera gives position, forward, up, mode and vertical FOV in degrees.

```text
camera.getState({world}) → view
```

- **ABI** `JSON-RPC 2.0 / 2`
- **Kind** `ipc`
- **Permission** `dev.read`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Test World developer session. Snapshot expires on refresh, world change, reauthentication or disconnect. Units are centimetres and seconds.

```text
SlyForge.Cli.exe discover
SlyForge.Cli.exe inspect <pid>
```

### `events.subscribe`

Read world and mod activity for this Test World process. The CLI negotiates monitoring when it connects.

```text
events.subscribe({topic}) → {subscription, stream}
```

- **ABI** `JSON-RPC 2.0 / 2–4 + events`
- **Kind** `ipc`
- **Permission** `dev.events`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Use topic lifecycle. One subscription per connection. A different stream means a new process generation.

```text
SlyForge.Cli.exe events <pid>
```

### `events.unsubscribe`

Stop this subscription without clearing the stream. The CLI releases each subscription after reading one page.

```text
events.unsubscribe({subscription}) → {unsubscribed}
```

- **ABI** `JSON-RPC 2.0 / 2–4 + events`
- **Kind** `ipc`
- **Permission** `dev.events`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

The handle expires at disconnect or reauthentication. Keep the stream and cursor for the next page.

```text
SlyForge.Cli.exe events <pid>
```

### `events.poll`

Read the next page. Use next as your cursor. If dropped is positive, refresh the current world and mark the gap.

```text
events.poll({subscription, cursor, count}) → {events, next, dropped, more}
```

- **ABI** `JSON-RPC 2.0 / 2–4 + events`
- **Kind** `ipc`
- **Permission** `dev.events`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Up to 16 records per page. The game keeps the latest 64. Use the same stream when resuming.

```text
SlyForge.Cli.exe events <pid> <stream> <cursor>
```

### `package.reload`

Replace the approved standalone guest at a simulation boundary. Check the returned status before reporting success.

```text
package.reload({world, modId, digest, stage}) → {applied, digest, frame, status}
```

- **ABI** `JSON-RPC 2.0 / 4`
- **Kind** `ipc`
- **Permission** `developer.deploy`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`

Windows Live test only. Keep the same manifest and registration. No dependencies or services. By default all assets stay fixed. With --dev-reload-assets and assets.read the bytes of declared private PNG, WAV and GLB files may change. A timeout requires a fresh test.

```text
SlyForge.Cli.exe reload <pid> <test-library> <package.sly3mod> <approved-digest> Europe
```

### `sly_mod_command`

Exchange a typed request and reply with the host. Prefer the C++ helpers below. This import requires an installed, approved library session.

```cpp
int sly_mod_command(unsigned opcode, const void *input, unsigned inputSize, void *output, unsigned outputSize)
```

- **Permission** `runtime.basic plus the requested operation`
- **Source** `guest/include/sly/sdk.h`
- **Validation** `Test-Commands.py`

At most 1024 bytes each way. A failed operation leaves output untouched. Rights are checked per request.

```cpp
double grip=1;
int status=sly_mod_command(23,"grip",4,&grip,sizeof grip);
```

### `settings.get`

Read a declared scalar from the active package. A fresh profile uses the default from manifest.json.

```cpp
int sly::settings::get(const char (&key)[N], double& value)
```

- **Permission** `runtime.basic`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

Up to 32 entries. Keys use 1–48 letters, digits, underscores or hyphens. Boolean values become 0 or 1. Unknown names return SLY_E_STALE_HANDLE.

```cpp
double grip=1;
if (sly::settings::get("grip",grip)!=SLY_OK) return;
```

### `command.getResult`

Resolve a request accepted in a previous simulation step. Check both the return code and the operation status.

```cpp
int sly::command::getResult(Ticket ticket, int& status)
```

- **Permission** `runtime.basic`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

One pending write per mod. Last eight results in this world only. Pending returns SLY_E_NOT_READY.

```cpp
int status{};
if (sly::command::getResult(ticket,status)==SLY_OK && status==SLY_OK) done=true;
```

### `guest.onEvent`

Subscribe a SLY_EVENT handler to Tick, GadgetChanged or VehicleChanged. Pass false to unsubscribe.

```cpp
int sly::guest::onEvent(Topic topic, bool subscribe = true)
```

- **Permission** `events.subscribe`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

Tick reports frame and microseconds. The two change events require equipment.write or vehicle.read and only describe this package. The normal world lifetime events remain automatic.

```cpp
SLY_EVENT(unsigned topic,unsigned value,unsigned detail) { /* handle scalar values */ }
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
```

### `input.getAction`

Read a mapped logical button or stick axis and its current value.

```cpp
int sly::input::getAction(Action action, Value& out)
```

- **Permission** `input.read`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

Actions Select through Square expose pressed and released edges. Axes LeftX through RightY return -1 to 1 without edges.

```cpp
sly::input::Value v{};
int rc=sly::input::getAction(sly::input::Cross,v);
```

### `input.getGlyph`

Resolve the current prompt family and a compact text label for a mapped action.

```cpp
int sly::input::getGlyph(Action action, Glyph& out)
```

- **Permission** `input.read`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

60-byte buffer including terminator. Directional controls return English direction names. A glyph without a text name returns SLY_E_UNSUPPORTED.

```cpp
sly::input::Glyph g{};
int rc=sly::input::getGlyph(sly::input::Cross,g);
```

### `language.getCurrent`

Read the active text language, including the language store when available.

```cpp
int sly::language::getCurrent(Locale& locale)
```

- **Permission** `localization.read`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

The language code is a terminated string of up to 31 bytes. Wait for SLY_OK.

```cpp
sly::language::Locale lang{};
int rc=sly::language::getCurrent(lang);
```

### `save.read`

Read a saved blob of exactly the supplied size. Missing keys return SLY_E_STALE_HANDLE.

```cpp
int sly::save::read(Key key, void* data, unsigned size)
```

- **Permission** `save.read`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

16 keys per package, 1–512 bytes per value, 1–31 lowercase letters, digits, underscores or hyphens per key. Write or remove once per 30 host frames.

```cpp
auto key=sly::save::key("score");
unsigned score=0;
sly::command::Ticket ticket{};
int rc=sly::save::read(key,&score,sizeof score);
```

### `save.write`

Copy the data into a pending save request. Poll the ticket after the step.

```cpp
int sly::save::write(Key key, const void* data, unsigned size, Ticket& ticket)
```

- **Permission** `save.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

16 keys per package, 1–512 bytes per value, 1–31 lowercase letters, digits, underscores or hyphens per key. Write or remove once per 30 host frames.

```cpp
auto key=sly::save::key("score");
unsigned score=0;
sly::command::Ticket ticket{};
int rc=sly::save::write(key,&score,sizeof score,ticket);
```

### `save.remove`

Remove one saved value from this package only. Poll the ticket after the step.

```cpp
int sly::save::remove(Key key, Ticket& ticket)
```

- **Permission** `save.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

16 keys per package, 1–512 bytes per value, 1–31 lowercase letters, digits, underscores or hyphens per key. Write or remove once per 30 host frames.

```cpp
auto key=sly::save::key("score");
unsigned score=0;
sly::command::Ticket ticket{};
int rc=sly::save::remove(key,ticket);
```

### `physics.raycast`

Find the first solid collision on a ray. Direction must be nonzero.

```cpp
int sly::physics::raycast(sly_vec3_t origin, sly_vec3_t direction, float distance, Hit& out)
```

- **Permission** `physics.read`
- **Source** `guest/include/sly/spatial.h`
- **Validation** `Test-SpatialApi.py`

Centimetres, Z up. Maximum radius 1000 and distance 100000. Up to 24 overlaps. Shared budget of eight queries per step.

```cpp
sly::physics::Hit hit{};
int rc=sly::physics::raycast({0,0,500},{0,0,-1},800,hit);
```

### `physics.overlap`

Find solid contacts of a sphere. Check count and truncated.

```cpp
int sly::physics::overlap(float radius, sly_vec3_t center, Contacts& out)
```

- **Permission** `physics.read`
- **Source** `guest/include/sly/spatial.h`
- **Validation** `Test-SpatialApi.py`

Centimetres, Z up. Maximum radius 1000 and distance 100000. Up to 24 overlaps. Shared budget of eight queries per step.

```cpp
sly::physics::Contacts contacts{};
int rc=sly::physics::overlap(25,{0,0,10},contacts);
```

### `physics.sweep`

Move a sphere along a segment and find the first contact. The hit point is its center.

```cpp
int sly::physics::sweep(float radius, sly_vec3_t from, sly_vec3_t to, Hit& out)
```

- **Permission** `physics.read`
- **Source** `guest/include/sly/spatial.h`
- **Validation** `Test-SpatialApi.py`

Centimetres, Z up. Maximum radius 1000 and distance 100000. Up to 24 overlaps. Shared budget of eight queries per step.

```cpp
sly::physics::Hit hit{};
int rc=sly::physics::sweep(25,{0,0,500},{0,0,-50},hit);
```

### `navigation.findPath`

Request a route on a resident navigation mesh. A verified route lists its waypoints. No route returns zero points.

```cpp
int sly::navigation::findPath(sly_vec3_t start, sly_vec3_t goal, unsigned agent, Path& out)
```

- **Permission** `navigation.read`
- **Source** `guest/include/sly/spatial.h`
- **Validation** `Test-SpatialApi.py`

PointAgent only. At most 64 points. Costs four of eight spatial queries. The empty test floor has no navigation mesh.

```cpp
sly::navigation::Path path{};
int rc=sly::navigation::findPath(start,goal,sly::navigation::PointAgent,path);
```

### `water.getDepth`

Read submersion and vertical depth in centimetres.

```cpp
int sly::water::getDepth(sly_vec3_t position, Depth& out)
```

- **Permission** `world.read`
- **Source** `guest/include/sly/spatial.h`
- **Validation** `Test-SpatialApi.py`

Dry positions return zero. Uses one of eight spatial queries per step.

```cpp
sly::water::Depth d{};
int rc=sly::water::getDepth({0,0,0},d);
```

### `world.getZone`

Find the first loaded zone containing a point in the current world.

```cpp
int sly::world::getZone(sly_handle_t world, sly_vec3_t position, Zone& out)
```

- **Permission** `world.read`
- **Source** `guest/include/sly/spatial.h`
- **Validation** `Test-SpatialApi.py`

Obtain the world handle from currentWorld. Check found before using oid and cid. Uses one of eight spatial queries.

```cpp
sly::world::Zone z{};
int rc=sly::world::getZone(world,{0,0,0},z);
```

### `gadget.inventory`

Read registration, enablement, eligibility and the native button assignment of this ability.

```cpp
int sly::gadget::inventory(Inventory& out)
```

- **Permission** `equipment.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

Only the current character is inspected. Slot -1 means unavailable or unbound.

```cpp
sly::gadget::Inventory item{};
int rc=sly::gadget::inventory(item);
```

### `gadget::registerItem`

Register the approved definition in the native character menu again. Its icon and text come from the package.

```cpp
int sly::gadget::registerItem(Ticket& ticket)
```

- **Permission** `equipment.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

One owned behavior.2 ability per package. Use the character selector in ability.json. Poll the ticket after the simulation step.

```cpp
sly::command::Ticket ticket{};
int rc=sly::gadget::registerItem(ticket);
```

### `gadget.equip`

Bind the ability to L1, L2 or R2. Unbound removes the binding.

```cpp
int sly::gadget::equip(Slot slot, Ticket& ticket)
```

- **Permission** `equipment.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

One owned behavior.2 ability per package. Use the character selector in ability.json. Poll the ticket after the simulation step.

```cpp
sly::command::Ticket ticket{};
int rc=sly::gadget::equip(sly::gadget::R2,ticket);
```

### `gadget.setEnabled`

Temporarily enable or disable this ability.

```cpp
int sly::gadget::setEnabled(bool enabled, Ticket& ticket)
```

- **Permission** `equipment.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

One owned behavior.2 ability per package. Use the character selector in ability.json. Poll the ticket after the simulation step.

```cpp
sly::command::Ticket ticket{};
int rc=sly::gadget::setEnabled(false,ticket);
```

### `gadget.unregister`

Remove this ability and its saved binding from the menu for this session.

```cpp
int sly::gadget::unregisterItem(Ticket& ticket)
```

- **Permission** `equipment.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

One owned behavior.2 ability per package. Use the character selector in ability.json. Poll the ticket after the simulation step.

```cpp
sly::command::Ticket ticket{};
int rc=sly::gadget::unregisterItem(ticket);
```

### `vehicle.getState`

Read the registered vehicle flags and planar speed in km/h.

```cpp
int sly::vehicle::getState(State& out)
```

- **Permission** `vehicle.read`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

For the current package only. Flags include Registered, Pending, InWorld, Driving and Transition.

```cpp
sly::vehicle::State state{};
int rc=sly::vehicle::getState(state);
```

### `vehicle::enter`

Ask the controlled player to board the owned vehicle. The player must be beside the driver door.

```cpp
int sly::vehicle::enter(Ticket& ticket)
```

- **Permission** `vehicle.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

Acceptance queues the normal native operation. Poll getState for actual presence. A busy garage or occupied vehicle can refuse the request.

```cpp
sly::command::Ticket ticket{};
int rc=sly::vehicle::enter(ticket);
```

### `vehicle::exit`

Request the normal driver exit from the owned vehicle. Wait until the transition finishes.

```cpp
int sly::vehicle::exit(Ticket& ticket)
```

- **Permission** `vehicle.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

Acceptance queues the normal native operation. Poll getState for actual presence. A busy garage or occupied vehicle can refuse the request.

```cpp
sly::command::Ticket ticket{};
int rc=sly::vehicle::exit(ticket);
```

### `vehicle::spawn`

Request the owned garage entry at the next safe parking site.

```cpp
int sly::vehicle::spawn(Ticket& ticket)
```

- **Permission** `vehicle.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

Acceptance queues the normal native operation. Poll getState for actual presence. A busy garage or occupied vehicle can refuse the request.

```cpp
sly::command::Ticket ticket{};
int rc=sly::vehicle::spawn(ticket);
```

### `vehicle.despawn`

Remove the owned parked vehicle when it is unoccupied.

```cpp
int sly::vehicle::despawn(Ticket& ticket)
```

- **Permission** `vehicle.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Commands.py`

Acceptance queues the normal native operation. Poll getState for actual presence. A busy garage or occupied vehicle can refuse the request.

```cpp
sly::command::Ticket ticket{};
int rc=sly::vehicle::despawn(ticket);
```

### `camera.acquire`

Reserve the current view for this mod. Follow clears any prior override. Free holds the current game pose until the next change or release.

```cpp
int sly::camera::acquire(Mode mode, sly_handle_t& lease)
```

- **Permission** `camera.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-CameraApi.py`

Requires an active camera. One owner at a time. Use camera::release(lease) to return control, also documented under camera::release.

```cpp
sly_handle_t lease{};
int rc=sly::camera::acquire(sly::camera::Free,lease);
```

### `camera.setView`

Queue a camera pose and vertical FOV. Poll the ticket after the simulation step.

```cpp
int sly::camera::setView(sly_handle_t lease, const View& view, Ticket& ticket)
```

- **Permission** `camera.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-CameraApi.py`

Use finite positions within ±1000000 cm, independent forward and up vectors, and a 20–110 degree FOV. The request fails if the lease has expired.

```cpp
sly::camera::View view{{35,-500,160},{0,1,0},{0,0,1},62};
sly::command::Ticket ticket{};
int rc=sly::camera::setView(lease,view,ticket);
```

### `vehicle.drive`

Set controls for one simulation step on this package’s occupied vehicle. The normal WASM driving model remains in use.

```cpp
int sly::vehicle::drive(float throttle, float brake, float steer, Ticket& ticket)
```

- **Permission** `vehicle.write`
- **Source** `guest/include/sly/commands.h`
- **Validation** `Test-Drive.py`

Throttle and steering range from -1 to 1. Negative throttle reverses. Positive steering turns right. Brake (0–1) takes priority. Menus, pauses and driver transitions can cancel a request.

```cpp
sly::command::Ticket ticket{};
int rc=sly::vehicle::drive(0.75f,0.f,0.2f,ticket);
```

### `assets.resolve`

Find this mod’s approved asset by name and role. Repeated lookups share a handle until release.

```cpp
int sly::assets::resolve(const char* id, Role role, Handle& out)
```

- **Permission** `assets.read`
- **Source** `guest/include/sly/assets.h`
- **Validation** `Test-Assets.py`

Up to three private GLB or PNG files and one behavior model. 1 MiB per file. Loading does not place or render the model. Use assets.read with assets.write for loading and release.

```cpp
sly::assets::Handle handle{};
int rc=sly::assets::resolve("body",sly::assets::Model,handle);
```

### `assets.getInfo`

Read the role and byte count. Once ready, inspect image dimensions or model geometry counts and bounds.

```cpp
int sly::assets::getInfo(Handle handle, Info& out)
```

- **Permission** `assets.read`
- **Source** `guest/include/sly/assets.h`
- **Validation** `Test-Assets.py`

Up to three private GLB or PNG files and one behavior model. 1 MiB per file. Loading does not place or render the model. Use assets.read with assets.write for loading and release.

```cpp
sly::assets::Info info{};
int rc=sly::assets::getInfo(handle,info);
```

### `assets.request`

Decode an approved resource into host memory at the simulation boundary. Check the ticket before using the metadata.

```cpp
int sly::assets::request(Handle handle, Ticket& ticket)
```

- **Permission** `assets.write`
- **Source** `guest/include/sly/assets.h`
- **Validation** `Test-Assets.py`

Up to three private GLB or PNG files and one behavior model. 1 MiB per file. Loading does not place or render the model. Use assets.read with assets.write for loading and release.

```cpp
sly::command::Ticket ticket{};
int rc=sly::assets::request(handle,ticket);
```

### `assets.release`

Drop decoded data for this resource. The handle expires even if the package still owns the original bytes.

```cpp
int sly::assets::release(Handle handle)
```

- **Permission** `assets.write`
- **Source** `guest/include/sly/assets.h`
- **Validation** `Test-Assets.py`

Up to three private GLB or PNG files and one behavior model. 1 MiB per file. Loading does not place or render the model. Use assets.read with assets.write for loading and release.

```cpp
int rc=sly::assets::release(handle);
```

### `ui.show`

Validate and mount a HUD document. A successful replacement retires the previous view.

```cpp
int slyforge::ui::show(Document document, View& out)
```

- **Permission** `ui.draw`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_documents.py`

One view per standalone mod, up to 32 widgets. Submit only once per update.

```cpp
slyforge::ui::View view{};
int rc=slyforge::ui::show(panel,view);
```

### `ui::setText`

Resolve a localized label and update the draft.

```cpp
int slyforge::ui::setText(View view, unsigned widget, const sly::language::Catalog& catalog, const char* key, const sly::language::Args& args = {})
```

- **Permission** `ui.draw, localization.read`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_documents.py`

Synchronous guest helper. Call present or focus to submit.

```cpp
int rc=slyforge::ui::setText(view,2,words,"fuel",{{"80"}});
```

### `ui::setValue`

Update the draft bar or numeric counter.

```cpp
int slyforge::ui::setValue(View view, unsigned widget, int value)
```

- **Permission** `ui.draw`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_documents.py`

Synchronous guest helper. Bars accept 0–100. Call present or focus to submit.

```cpp
int rc=slyforge::ui::setValue(view,3,80);
```

### `ui::focus`

Request the current input sample and highlight an interactive label.

```cpp
int slyforge::ui::focus(View view, unsigned widget, Input& out)
```

- **Permission** `ui.draw, ui.input`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_documents.py`

One update only. A host toggle is required. Handle SLY_E_NOT_READY by presenting a passive document.

```cpp
slyforge::ui::Input input{};
int rc=slyforge::ui::focus(view,5,input);
```

### `ui.present`

Publish the edited canvas as a passive HUD.

```cpp
int slyforge::ui::present(View view)
```

- **Permission** `ui.draw`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_documents.py`

One successful submission per update.

```cpp
int rc=slyforge::ui::present(view);
```

### `ui.hide`

Unmount the current document and release focus.

```cpp
int slyforge::ui::hide(View view)
```

- **Permission** `ui.draw`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_documents.py`

Use forget during unload if the host no longer accepts calls.

```cpp
int rc=slyforge::ui::hide(view);
```

### `language.resolve`

Look up a label in the active locale, then its primary language and the declared fallback. Substitute up to four arguments.

```cpp
int sly::language::resolve(const Catalog& catalog, const char* key, Text& out, const Args& args = {})
```

- **Permission** `localization.read`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_documents.py`

Use up to 32 entries. Keys and locales up to 31 bytes. Labels up to 47 printable ASCII characters without game markup.

```cpp
sly::language::Text text{};
int rc=sly::language::resolve(words,"fuel",text,{{"80"}});
```

### `package.validate`

Review identity, declared permissions, interactions and digest without installing.

```text
SlyForge.Cli package.validate <absolute-mods-root> <archive>
```

- **Permission** `local user`
- **Source** `guest/cli/Program.cs`
- **Validation** `package_deploy.py`

Desktop CLI only. Never callable from guest WASM. Use an isolated profile for tests.

```text
SlyForge.Cli package.validate <absolute-mods-root> <archive>
```

### `package.install`

Install the reviewed package. Enabling is a separate choice.

```text
SlyForge.Cli package.install <absolute-mods-root> <archive> <digest>
```

- **Permission** `local user`
- **Source** `guest/cli/Program.cs`
- **Validation** `package_deploy.py`

Desktop CLI only. Never callable from guest WASM. Use an isolated profile for tests.

```text
SlyForge.Cli package.install <absolute-mods-root> <archive> <digest>
```

### `package.enable`

Enable this approved digest after checking its dependencies.

```text
SlyForge.Cli package.enable <absolute-mods-root> <id> <digest>
```

- **Permission** `local user`
- **Source** `guest/cli/Program.cs`
- **Validation** `package_deploy.py`

Desktop CLI only. Never callable from guest WASM. Use an isolated profile for tests.

```text
SlyForge.Cli package.enable <absolute-mods-root> <id> <digest>
```

### `package.disable`

Revoke this package and its dependent grants.

```text
SlyForge.Cli package.disable <absolute-mods-root> <id>
```

- **Permission** `local user`
- **Source** `guest/cli/Program.cs`
- **Validation** `package_deploy.py`

Desktop CLI only. Never callable from guest WASM. Use an isolated profile for tests.

```text
SlyForge.Cli package.disable <absolute-mods-root> <id>
```

### `package.rollback`

Restore the previous revision, requiring a new review.

```text
SlyForge.Cli package.rollback <absolute-mods-root> <id> <current-digest>
```

- **Permission** `local user`
- **Source** `guest/cli/Program.cs`
- **Validation** `package_deploy.py`

Desktop CLI only. Never callable from guest WASM. Use an isolated profile for tests.

```text
SlyForge.Cli package.rollback <absolute-mods-root> <id> <current-digest>
```

### `package.remove`

Remove the reviewed version. Checks for dependent packages and preserves mod saves.

```text
SlyForge.Cli package.remove <absolute-mods-root> <id> <current-digest>
```

- **Permission** `local user`
- **Source** `guest/cli/Program.cs`
- **Validation** `package_deploy.py`

Desktop CLI only. Never callable from guest WASM. Use an isolated profile for tests.

```text
SlyForge.Cli package.remove <absolute-mods-root> <id> <current-digest>
```

### `entity.setPosition`

Move the controlled on-foot actor in world centimetres and preserve orientation. The engine sweeps the body for obstacles before applying the move.

```cpp
int sly::entity::setPosition(sly_handle_t actor, sly_vec3_t center, command::Ticket& ticket)
```

- **Permission** `player.read, entity.read, entity.write`
- **Source** `guest/include/sly/movement.h`
- **Validation** `Test-Movement.py`

Maximum 2,000 cm per move. Poll the ticket after the update. A blocked path or a scripted scene returns a conflict. The actor must be current at commit.

```cpp
sly::command::Ticket ticket{};
int rc=sly::entity::setPosition(actor,{250,0,76},ticket);
```

### `entity.setTransform`

Move and turn the current character in a single request. Position is the centre in cm. Yaw is an absolute rotation in radians around Z.

```cpp
int sly::entity::setTransform(sly_handle_t actor, Transform pose, command::Ticket& ticket)
```

- **Permission** `player.read, entity.read, entity.write`
- **Source** `guest/include/sly/movement.h`
- **Validation** `Test-Movement.py`

Upright rigid pose only. No scaling, roll or pitch. Supply a finite yaw within one turn either way. The same 2,000 cm distance and collision checks apply as setPosition.

```cpp
sly::command::Ticket ticket{};
int rc=sly::entity::setTransform(actor,{{150,250,76},1.57f},ticket);
```

### `player.teleport`

Move the on-foot player to a ground point in the current world. Check the floor and landing space before zeroing motion.

```cpp
int sly::player::teleport(Spawn spawn, command::Ticket& ticket)
```

- **Permission** `player.read, entity.read, player.write`
- **Source** `guest/include/sly/movement.h`
- **Validation** `Test-Movement.py`

The supporting surface must be within 60 cm vertically, with normal Z at least 0.75. Submerged centres, blocked targets and changes of control are rejected. Check command::getResult after the update.

```cpp
sly::command::Ticket ticket{};
int rc=sly::player::teleport({{650,300,10},0},ticket);
```

### `physics.applyImpulse`

Add a mass-normalized impulse to the velocity of the current on-foot actor. The normal controller and gravity keep running.

```cpp
int sly::physics::applyImpulse(sly_handle_t actor, sly_vec3_t deltaVelocity, command::Ticket& ticket)
```

- **Permission** `player.read, entity.read, physics.write`
- **Source** `guest/include/sly/movement.h`
- **Validation** `Test-Movement.py`

Up to 900 cm/s per vector, resulting speed up to 3,000 cm/s. A mod cannot replace another mod’s successful movement command in the same step.

```cpp
sly::command::Ticket ticket{};
int rc=sly::physics::applyImpulse(actor,{0,0,650},ticket);
```

### `ui.setText`

Resolve a translation key for a label and track its submission with a document ticket.

```cpp
int slyforge::ui::setText(View view, unsigned widget, const sly::language::Catalog& catalog, const char* key, Ticket& ticket, const sly::language::Args& args = {})
```

- **Permission** `ui.draw, localization.read`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_tickets.py`

Call present or focus to send the draft. ui::getResult(ticket, status) reports the first canvas submission result. A new edit to this widget or retiring the view invalidates the ticket. Labels allow 1–47 printable ASCII bytes without &.

```cpp
slyforge::ui::Ticket ticket{};
int rc=slyforge::ui::setText(view,2,words,"fuel",ticket,{{"80"}});
```

### `ui.setValue`

Edit a bounded gauge or counter and track its submission with a document ticket.

```cpp
int slyforge::ui::setValue(View view, unsigned widget, int value, Ticket& ticket)
```

- **Permission** `ui.draw`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_tickets.py`

Bars accept 0–100 and counters 0–999999999. Call present or focus, then ui::getResult(ticket, status) for the first canvas submission result. Editing this widget again or retiring the view invalidates the ticket.

```cpp
slyforge::ui::Ticket ticket{};
int rc=slyforge::ui::setValue(view,3,80,ticket);
```

### `ui.focus`

Request host input for an interactive label and return its highlighted selection and input sample in a renewable document lease.

```cpp
int slyforge::ui::focus(View view, unsigned widget, Lease& lease)
```

- **Permission** `ui.draw, ui.input`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_tickets.py`

Requires the host-selected owner and Toggle to open. Read lease.sample only after success. Renew with ui::renew(lease) or send a passive canvas with ui::release(lease) on the next update. Back, Toggle or loss of input ends focus.

```cpp
slyforge::ui::Lease lease{};
int rc=slyforge::ui::focus(view,5,lease);
```

### `render.getCapabilities`

Read the active renderer, scene width and height in pixels, sample count, color mode, supported lighting pass and budgets.

```cpp
int sly::render::getCapabilities(Capabilities& out)
```

- **Permission** `render.read`
- **Source** `guest/include/sly/lighting.h`
- **Validation** `Test-Lighting.py`

Requires an initialized graphics target. Reports the current OpenGL or Vulkan backend and the RGBA8 scene. The native forward pass selects up to four lights per object.

```cpp
sly::render::Capabilities caps{};
int rc=sly::render::getCapabilities(caps);
```

### `light.create`

Queue an unshadowed native point light for dynamically lit objects. After a successful getResult the ticket doubles as its handle.

```cpp
int sly::light::create(const Point& point, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **Source** `guest/include/sly/lighting.h`
- **Validation** `Test-Lighting.py`

Two lights per mod and eight across mods. Absolute coordinates up to 1,000,000 cm, Z up. Radius 10–1,200 cm. RGB channels 0–1 with at least one positive channel. Intensity above zero through 2. Baked surfaces stay unchanged.

```cpp
sly::light::Point point{{0,0,180},500,1,0.5f,0.2f,1};
sly::command::Ticket ticket{};
int rc=sly::light::create(point,ticket);
```

### `light.update`

Queue a new position, radius, RGB color and intensity for a point light owned by this guest.

```cpp
int sly::light::update(Handle handle, const Point& point, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **Source** `guest/include/sly/lighting.h`
- **Validation** `Test-Lighting.py`

Keep the original creation handle. Poll the new ticket with command::getResult. The same parameter limits as create apply. One pending command per session.

```cpp
sly::command::Ticket edit{};
int rc=sly::light::update(handle,point,edit);
```

### `light.release`

Queue removal of an owned point light. After a successful result its handle expires and the next lighting pass drops the contribution.

```cpp
int sly::light::release(Handle handle, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **Source** `guest/include/sly/lighting.h`
- **Validation** `Test-Lighting.py`

A second release returns SLY_E_STALE_HANDLE. Code replacement and guest teardown also clear all lights owned by this session.

```cpp
sly::command::Ticket removal{};
int rc=sly::light::release(handle,removal);
```

### `gadget.register`

Add this package’s ability to the active character’s native Select menu with an approved icon and localized caption. Check gadget::result on a later update and use gadget::inventory(handle, entry) to read the binding.

```cpp
int sly::gadget::registerGadget(const char* id, const char* icon, const char* textKey, Handle& out)
```

- **Permission** `equipment.write`
- **Source** `guest/include/sly/equipment.h`
- **Validation** `Test-GadgetRegistration.py`

One behavior.2 ability per package. Use the full runtime.key and declare character and menu in ability.json. Each icon or caption key must match a declared entry. Replacement, unregistration and code reload retire the handle. Tick callbacks also need events.subscribe.

```cpp
sly::gadget::Handle item{};
int rc=sly::gadget::registerGadget("sky-lift:ability","bolt","lift",item);
```

### `vehicle.getGarage`

Read this approved model, its current placement and the controlled actor or seated driver.

```cpp
int sly::vehicle::getGarage(Garage& out)
```

- **Permission** `vehicle.read`
- **Source** `guest/include/sly/garage_control.h`
- **Validation** `Test-GarageControl.py`

Only this behavior.2 vehicle can use its handles. A missing placement or actor gives zero. Refresh after changing characters, placements, worlds or modules.

```cpp
sly::vehicle::Garage garage{};
int rc=sly::vehicle::getGarage(garage);
```

### `vehicle.spawn`

Park this package’s vehicle at an offset and yaw relative to the player.

```cpp
int sly::vehicle::spawn(Handle model, Pose pose, Setup setup, command::Ticket& ticket)
```

- **Permission** `vehicle.write`
- **Source** `guest/include/sly/garage_control.h`
- **Validation** `Test-GarageControl.py`

Use getGarage for the model. The forward half-disc extends 1,200 cm. Ground snap and unevenness limits are at most 125 cm and 35 cm. Requires an empty garage and an allowed and unobstructed site.

```cpp
sly::vehicle::Garage g{};
sly::command::Ticket t{};
if (sly::vehicle::getGarage(g)==SLY_OK)
    sly::vehicle::spawn(g.model,{450,80,0,.45f},{110,35},t);
```

### `vehicle.enter`

Start the driver's door interaction with the current on-foot character.

```cpp
int sly::vehicle::enter(Handle vehicle, Handle actor, Seat seat, command::Ticket& ticket)
```

- **Permission** `vehicle.write`
- **Source** `guest/include/sly/garage_control.h`
- **Validation** `Test-GarageControl.py`

Requires this mod’s parked car, the authored door and Seat::Driver. Check Driving after Transition clears.

```cpp
sly::vehicle::Garage g{};
sly::command::Ticket t{};
if (sly::vehicle::getGarage(g)==SLY_OK && g.vehicle && g.actor)
    sly::vehicle::enter(g.vehicle,g.actor,sly::vehicle::Seat::Driver,t);
```

### `vehicle.exit`

Start leaving this car with its seated driver and recheck the door landing at ground contact.

```cpp
int sly::vehicle::exit(Handle vehicle, Handle actor, command::Ticket& ticket)
```

- **Permission** `vehicle.write`
- **Source** `guest/include/sly/garage_control.h`
- **Validation** `Test-GarageControl.py`

Only the current driver can exit. A blocked landing can cancel the interaction. Check Driving after Transition clears and refresh the actor handle.

```cpp
sly::vehicle::Garage g{};
sly::command::Ticket t{};
if (sly::vehicle::getGarage(g)==SLY_OK && g.vehicle && g.actor)
    sly::vehicle::exit(g.vehicle,g.actor,t);
```

### `ui::getResult`

Read the first canvas submission result for a document edit. The poll leaves status intact until a result is available.

```cpp
int slyforge::ui::getResult(const Ticket& ticket, int& status)
```

- **Permission** `ui.draw`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_tickets.py`

Use a UI ticket from setText or setValue. Replacing the widget edit or retiring its view invalidates the ticket.

```cpp
int status{};
int poll=slyforge::ui::getResult(ticket,status);
```

### `ui::renew`

Request another frame of modal input for the selected control.

```cpp
int slyforge::ui::renew(Lease& lease)
```

- **Permission** `ui.draw, ui.input`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_tickets.py`

Renew during the next update. Loss of input, Back or Toggle ends focus. Always check the return code before reading the sample.

```cpp
int rc=slyforge::ui::renew(lease);
```

### `ui::release`

Present the current view without capturing input.

```cpp
int slyforge::ui::release(const Lease& lease)
```

- **Permission** `ui.draw, ui.input`
- **Source** `guest/include/sly/document.h`
- **Validation** `hud_tickets.py`

Requires the latest live lease. Old views and superseded selections return a stale handle error.

```cpp
int rc=slyforge::ui::release(lease);
```

### `gadget::result`

Check the outcome of an explicit native menu registration using its typed handle.

```cpp
int sly::gadget::result(Handle handle, int& status)
```

- **Permission** `equipment.write`
- **Source** `guest/include/sly/equipment.h`
- **Validation** `Test-GadgetRegistration.py`

Poll during a later update. The first return value describes the poll. Read status only on SLY_OK. The host keeps the latest eight command results.

```cpp
int status{};
int poll=sly::gadget::result(item,status);
```

### `gadget::inventory`

Read the native assignment and availability of a specific registered gadget.

```cpp
int sly::gadget::inventory(Handle handle, Inventory& out)
```

- **Permission** `equipment.write`
- **Source** `guest/include/sly/equipment.h`
- **Validation** `Test-GadgetRegistration.py`

The handle must belong to this package and its current registration. Replacing or unregistering it retires the handle.

```cpp
sly::gadget::Inventory inventory{};
int rc=sly::gadget::inventory(item,inventory);
```

### `level.register`

Register a version 1 map of cooked terrain, spawn points and portals. After a successful commit use the ticket itself as the level handle.

```cpp
int sly::level::registerLevel(const Descriptor& map, command::Ticket& ticket)
```

- **Permission** `level.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/level.h`
- **Validation** `Test-Levels.py`

One descriptor per module per world. Up to four non-overlapping zones, eight spawns and eight directed portals. Use save.read for persisted checkpoints. The map shares the active world.

```cpp
sly::level::Descriptor map{1,43,1,1,0};
map.zone[0]={2200,-1500,440,500,0x21b187};
map.spawn[0]={0,1250,1250,0};
int rc=sly::level::registerLevel(map,ticket);
```

### `level.enter`

Record the current supported position and travel to a spawn. Load the destination zone automatically.

```cpp
int sly::level::enter(Handle level, unsigned spawn, command::Ticket& ticket)
```

- **Permission** `level.write, physics.write, player.write, player.read, entity.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/level.h`
- **Validation** `Test-Levels.py`

Use a free on-foot player with valid support outside these zones. Landing checks apply. The first successful move in a frame wins.

```cpp
int rc=sly::level::enter(level,0,ticket);
```

### `level.loadZone`

Stream a zone into the current world, including visible geometry and native collision planes.

```cpp
int sly::level::loadZone(Handle level, unsigned zone, command::Ticket& ticket)
```

- **Permission** `level.write, physics.write, player.read, entity.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/level.h`
- **Validation** `Test-Levels.py`

The zone index starts at zero. One map can have active terrain at a time. Loading an active zone is idempotent. Placement around the player is blocked.

```cpp
int rc=sly::level::loadZone(level,1,ticket);
```

### `level.unloadZone`

Remove a zone and its collision planes. Keep the patch for the next load in the same world.

```cpp
int sly::level::unloadZone(Handle level, unsigned zone, command::Ticket& ticket)
```

- **Permission** `level.write, physics.write, player.read, entity.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/level.h`
- **Validation** `Test-Levels.py`

Unload after using a portal to leave the zone. Attempts to remove the current zone or ground beneath the player fail. Scene objects are managed separately.

```cpp
int rc=sly::level::unloadZone(level,0,ticket);
```

### `level.usePortal`

Check the player against the origin radius and transfer to the declared destination. Load missing terrain on demand.

```cpp
int sly::level::usePortal(Handle level, unsigned portal, command::Ticket& ticket)
```

- **Permission** `level.write, physics.write, player.write, player.read, entity.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/level.h`
- **Validation** `Test-Levels.py`

A directed portal requires two different spawns. Its entry radius ranges from 40 to 800 cm. A failed transfer rolls back the destination load.

```cpp
int rc=sly::level::usePortal(level,0,ticket);
```

### `level.setCheckpoint`

Save a spawn and an unsigned progress value in the package’s private profile. Read them with level::inspect after registering the same map.

```cpp
int sly::level::setCheckpoint(Handle level, unsigned spawn, unsigned value, command::Ticket& ticket)
```

- **Permission** `level.write, save.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/level.h`
- **Validation** `Test-Levels.py`

Requires being in the map with the target zone loaded. One saved checkpoint per mod. Shares the 30-frame write interval. Add save.read for future sessions.

```cpp
int rc=sly::level::setCheckpoint(level,1,37,ticket);
```

### `level.exit`

Return the same player to the stored position and retire every active terrain zone in the map.

```cpp
int sly::level::exit(Handle level, command::Ticket& ticket)
```

- **Permission** `level.write, physics.write, player.write, player.read, entity.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/level.h`
- **Validation** `Test-Levels.py`

If the destination has become unsafe, the operation fails and the current zones remain active. The registered descriptor and patches remain valid until world unload or module replacement.

```cpp
int rc=sly::level::exit(level,ticket);
```

### `entity.spawn`

Create a mod-owned scene object at a rigid world pose. Use a loaded package GLB as a visible prefab or zero for an empty parent. The successful ticket is the entity.

```cpp
int sly::entity::spawn(assets::Handle prefab, scene::Pose world, command::Ticket& ticket)
```

- **Permission** `entity.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/scene.h`
- **Validation** `Test-SceneApi.py`

16 objects per mod and 64 per world. Positions in cm up to ±1,000,000 with Z up. XYZ angles in degrees from −360 to 360. A nonzero prefab also requires mesh.write and a successful assets.request.

```cpp
sly::command::Ticket entity{};
int rc=sly::entity::spawn(0,{{1400,0,180},{}},entity);
```

### `entity.despawn`

Remove an owned entity, both mesh levels and its native collision box. Child objects keep their last world pose.

```cpp
int sly::entity::despawn(scene::Handle entity, command::Ticket& ticket)
```

- **Permission** `entity.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/scene.h`
- **Validation** `Test-SceneApi.py`

Only a successful spawn ticket from this session is accepted. Despawning a parent invalidates its direct attachment bindings. Old entity, mesh and binding handles become stale.

```cpp
sly::command::Ticket removal{};
int rc=sly::entity::despawn(entity,removal);
```

### `entity.attach`

Attach a child to the target root or a unique active GLB node. The completed ticket is a binding. The child follows changes to the parent, including an animated rigid socket.

```cpp
int sly::entity::attach(scene::Handle entity, scene::Handle target, const char* socket, scene::Pose local, command::Ticket& ticket)
```

- **Permission** `entity.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/scene.h`
- **Validation** `Test-SceneApi.py`

Both objects must belong to this session. An empty name selects the root. Node names match exactly up to 48 bytes. Rejects cycles and duplicate parents. Local positions up to ±10,000 cm.

```cpp
sly::command::Ticket binding{};
int rc=sly::entity::attach(child,parent,"top",{{0,0,10},{}},binding);
```

### `entity.detach`

Remove an owned attachment and keep the child at its current world position and rotation.

```cpp
int sly::entity::detach(scene::Handle binding, command::Ticket& ticket)
```

- **Permission** `entity.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/scene.h`
- **Validation** `Test-SceneApi.py`

Pass the completed attach ticket. Once removed the binding is stale. An attached child cannot be moved independently before detach completes.

```cpp
sly::command::Ticket edit{};
int rc=sly::entity::detach(binding,edit);
```

### `mesh.bind`

Bind a loaded GLB to one owned object. Each instance has its own drawable geometry and materials. The completed ticket is the new mesh lease.

```cpp
int sly::mesh::bind(scene::Handle entity, assets::Handle model, command::Ticket& ticket)
```

- **Permission** `mesh.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/scene.h`
- **Validation** `Test-SceneApi.py`

Opaque package GLBs only. Keep vertices within 10 metres of the model origin. Release named child bindings before replacement. Rebinding clears the old detail policy and part poses.

```cpp
sly::command::Ticket mesh{};
int rc=sly::mesh::bind(entity,model,mesh);
```

### `mesh.setLod`

Switch to a second loaded GLB at the chosen camera distance and optionally hide the object farther away.

```cpp
int sly::mesh::setLod(scene::Handle mesh, assets::Handle distantAsset, float switchCm, float hideCm, command::Ticket& ticket)
```

- **Permission** `mesh.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/scene.h`
- **Validation** `Test-SceneApi.py`

Distances from 10 to 100,000 cm. Pass zero for both distantAsset and switchCm to disable the second model. A nonzero hideCm must exceed switchCm. The distant model uses its rest pose. Collision stays active.

```cpp
sly::command::Ticket edit{};
int rc=sly::mesh::setLod(mesh,distant,1800,6000,edit);
```

### `mesh.setPartPose`

Rotate a drawable GLB node around its authored origin and offset it in model space. Apply the absolute delta to every primitive on that node.

```cpp
int sly::mesh::setPartPose(scene::Handle mesh, unsigned node, scene::Pose delta, command::Ticket& ticket)
```

- **Permission** `mesh.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/scene.h`
- **Validation** `Test-SceneApi.py`

Use the current mesh lease and the original GLB node index. Offset up to ±2,000 cm in native axes. Angles in degrees. An empty pose restores the part. Collision remains rigid.

```cpp
sly::command::Ticket edit{};
int rc=sly::mesh::setPartPose(mesh,0,{{0,0,0},{45,0,0}},edit);
```

### `texture.override`

Temporarily replace one texture role of an owned material with a loaded package image. The successful ticket is the lease.

```cpp
int sly::texture::override(material::Handle target, material::Handle image, material::Role role, command::Ticket& ticket)
```

- **Permission** `render.material.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

One override per role. Supply a nonzero, loaded PNG with matching dimensions. Keep both image handles alive until restoration.

```cpp
sly::command::Ticket lease{};
int rc=sly::texture::override(surface,image,sly::material::BaseColor,lease);
```

### `texture.release`

Restore the previous image for one temporary texture override while leaving other roles in place.

```cpp
int sly::texture::release(material::Handle lease, command::Ticket& ticket)
```

- **Permission** `render.material.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

Use a successful override ticket from this session. Releasing the temporary image or the material expires the lease.

```cpp
sly::command::Ticket restore{};
int rc=sly::texture::release(lease,restore);
```

### `terrain.applyPatch`

Replace a zone’s height and RGB layers. Rebuild loaded geometry and physics together or defer both until the zone loads.

```cpp
int sly::terrain::applyPatch(const Patch& patch, command::Ticket& ticket)
```

- **Permission** `level.write, physics.write, player.read, entity.read, terrain.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/level.h`
- **Validation** `Test-Levels.py`

36 columns, X fastest. Height offset −200 to 600 cm. RGB zero inherits the zone color. Supply the revision from level::inspect. Occupied zones are protected. Limit of 256 distinct rendered zone meshes per process.

```cpp
sly::level::State s{};
int rc=sly::level::inspect(level,s);
if (rc==SLY_OK) {
    sly::terrain::Patch p{level,1,s.revision[1]};
    p.heights[14]=60; p.rgb[14]=0x2868db;
    rc=sly::terrain::applyPatch(p,ticket);
}
```

### `physics.bindCollider`

Create or replace a solid oriented box in the native collision world. It follows the entity transform and can be found with a physics raycast.

```cpp
int sly::physics::bindCollider(scene::Handle entity, scene::Box box, command::Ticket& ticket)
```

- **Permission** `physics.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/scene.h`
- **Validation** `Test-SceneApi.py`

One box per owned entity. Local center up to ±2,000 cm. Each half extent must be between 1 and 2,000 cm. Pass an all-zero box to unbind. This shape has no dynamic mass or simulation controls.

```cpp
sly::command::Ticket edit{};
int rc=sly::physics::bindCollider(entity,{{0,0,35},{55,40,35}},edit);
```

### `animation.listClips`

List authored GLB clip handles, names, categories, durations and loop flags on a loaded model or binding. Test with Sly3-Release/runtime/tests/Test-Animation.py.

```cpp
int sly::animation::listClips(Handle rig, unsigned cursor, Page& out)
```

- **Permission** `animation.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/animation.h`
- **Validation** `Test-AnimationWorld.py`

Start at zero. Each page contains up to 10 clips. A zero next cursor ends the list. Releasing the model invalidates the handles.

```cpp
sly::animation::Page page{};
if (sly::animation::listClips(model, 0, page) != SLY_OK || !page.count) return;
```

### `animation.getJoint`

Resolve one active GLB node by its case-sensitive authored name on a committed binding. Test with Sly3-Release/runtime/tests/Test-Animation.py.

```cpp
int sly::animation::getJoint(Handle binding, const char* name, Handle& out)
```

- **Permission** `animation.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/animation.h`
- **Validation** `Test-AnimationWorld.py`

Use 1 to 47 printable ASCII bytes. Duplicate names return SLY_E_CONFLICT. Replacing the mesh invalidates the old joints.

```cpp
sly::animation::Handle joint{};
if (sly::animation::getJoint(binding, "tip", joint) != SLY_OK) return;
```

### `animation.getPose`

Read the evaluated column-major world matrix, active clip and instance, playhead and blend progress. Test with Sly3-Release/runtime/tests/Test-Animation.py.

```cpp
int sly::animation::getPose(Handle joint, Pose& out)
```

- **Permission** `animation.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/animation.h`
- **Validation** `Test-AnimationWorld.py`

Native centimetres, +Z up. A stale joint leaves the destination unchanged. The pose describes the simulation step before visual part offsets.

```cpp
sly::animation::Pose pose{};
if (sly::animation::getPose(joint, pose) != SLY_OK) return;
float heightCm = pose.world[14];
```

### `animation.bindRig`

Bind the active GLB hierarchy and validated skin to a spawned scene entity that uses that model. Test with Sly3-Release/runtime/tests/Test-Animation.py.

```cpp
int sly::animation::bindRig(Handle entity, Handle model, command::Ticket& binding)
```

- **Permission** `animation.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/animation.h`
- **Validation** `Test-AnimationWorld.py`

The committed ticket identifies the binding. One binding per entity, up to 8 per module, 64 joints per skin and 4 influences per vertex. Engine-owned actors are excluded.

```cpp
sly::command::Ticket binding{};
if (sly::animation::bindRig(entity, model, binding) != SLY_OK) return;
```

### `animation.play`

Blend from the evaluated pose to a compatible clip on the entity. Test with Sly3-Release/runtime/tests/Test-Animation.py.

```cpp
int sly::animation::play(Handle entity, Handle clip, float blendSeconds, command::Ticket& instance)
```

- **Permission** `animation.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/animation.h`
- **Validation** `Test-AnimationWorld.py`

Supply 0 to 5 seconds and a clip from the bound model. Poll command::getResult before using the instance. One-shot clips hold their last pose.

```cpp
sly::command::Ticket instance{};
if (page.count && sly::animation::play(entity, page.clips[0].handle, 0.25f, instance) != SLY_OK) return;
```

### `animation.setState`

Enter a named clip state through the authored transition graph, using the destination blend time. Test with Sly3-Release/runtime/tests/Test-Animation.py.

```cpp
int sly::animation::setState(Handle entity, const char* state, command::Ticket& ticket)
```

- **Permission** `animation.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/animation.h`
- **Validation** `Test-AnimationWorld.py`

The source clip's extras.slyforge.next list limits allowed transitions. Unknown states are invalid. The committed ticket identifies the new instance.

```cpp
sly::command::Ticket ticket{};
if (sly::animation::setState(entity, "drop", ticket) != SLY_OK) return;
```

### `animation.stop`

Release an active instance and fade from its current pose to the bound rest pose. Test with Sly3-Release/runtime/tests/Test-Animation.py.

```cpp
int sly::animation::stop(Handle instance, float blendSeconds, command::Ticket& ticket)
```

- **Permission** `animation.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/animation.h`
- **Validation** `Test-AnimationWorld.py`

Use 0 to 5 seconds. The retired instance becomes stale when the stop commits. The entity and its rig stay bound.

```cpp
sly::command::Ticket ticket{};
if (sly::animation::stop(instance, 0.2f, ticket) != SLY_OK) return;
```

### `material.get`

Read effective texture handles, override mask, binding count and linear factors for one owned material.

```cpp
int sly::material::get(Handle material, Parameters& out)
```

- **Permission** `render.material.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

Current instance only. A released handle returns SLY_E_STALE_HANDLE and leaves the output unchanged.

```cpp
sly::material::Parameters params{};
int rc=sly::material::get(surface,params);
```

### `material.create`

Queue an owned material. After command::getResult confirms success, keep the creation ticket as its handle.

```cpp
int sly::material::create(const Factors& factors, command::Ticket& ticket)
```

- **Permission** `render.material.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

Eight materials per mod and 64 per world. Every factor must be finite and in [0,1].

```cpp
sly::material::Factors factors{};
sly::command::Ticket surface{};
int rc=sly::material::create(factors,surface);
```

### `material.setFactors`

Change linear RGBA, metallic, roughness, emission gain and normal strength on all parts using the material.

```cpp
int sly::material::setFactors(Handle material, const Factors& factors, command::Ticket& ticket)
```

- **Permission** `render.material.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

Each factor is in [0,1]. Opaque mesh parts use a 0.5 alpha cutout. The highlight uses a fixed sky direction.

```cpp
sly::material::Factors f{};
f.blue=0.25f;
f.metallic=0.7f;
sly::command::Ticket edit{};
int rc=sly::material::setFactors(surface,f,edit);
```

### `material.setRoughness`

Change only the roughness factor of an owned material. The green ORM channel multiplies this factor.

```cpp
int sly::material::setRoughness(Handle material, float factor, command::Ticket& ticket)
```

- **Permission** `render.material.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

Finite range [0,1]. The shader clamps the final roughness to at least 0.07 for numerical stability.

```cpp
sly::command::Ticket edit{};
int rc=sly::material::setRoughness(surface,0.35f,edit);
```

### `material.setTexture`

Bind a loaded PNG to BaseColor, Normal, ORM or Emissive. Pass zero to remove a permanent map.

```cpp
int sly::material::setTexture(Handle material, Role role, Handle image, command::Ticket& ticket)
```

- **Permission** `render.material.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

All active maps share dimensions up to 1024 × 1024. Atlas storage is 16 bytes per input pixel, up to 32 MiB per mod and 128 MiB globally. Release an override before editing its role.

```cpp
sly::command::Ticket edit{};
int rc=sly::material::setTexture(surface,sly::material::BaseColor,image,edit);
```

### `material.bindToMesh`

Apply a material to the primary model of an owned scene entity or current mesh lease. The successful ticket is the binding lease.

```cpp
int sly::material::bindToMesh(Handle material, Handle mesh, unsigned part, command::Ticket& ticket)
```

- **Permission** `render.material.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

Zero-based GLB mesh part. One active binding per part, 16 per mod and 128 globally. Replacement or despawn invalidates the binding.

```cpp
sly::command::Ticket binding{};
int rc=sly::material::bindToMesh(surface,entity,0,binding);
```

### `material.release`

Restore a single part by releasing its binding lease, or remove a material with all associated bindings and overrides.

```cpp
int sly::material::release(Handle materialOrLease, command::Ticket& ticket)
```

- **Permission** `render.material.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/material.h`
- **Validation** `Test-Materials.py`

Pass a current creation handle or binding lease. The renderer retires private texture storage after pending draws.

```cpp
sly::command::Ticket removal{};
int rc=sly::material::release(surface,removal);
```

### `render.setEffect`

Apply Tint or Vignette to the main scene before the HUD. A successful ticket owns the effect layer.

```cpp
int sly::render::setEffect(Effect effect, const EffectSettings& settings, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

Normalized RGB, strength 0–0.8. Another owner returns SLY_E_CONFLICT. Use releaseLayer with the latest successful ticket.

```cpp
sly::command::Ticket ticket{};
int rc=sly::render::setEffect(sly::render::Vignette,{{0,0,0},.5f},ticket);
```

### `render.setWeather`

Blend from the current weather into Clear, Rain, Mist or Storm. Rain streaks, atmospheric color and distance fog update together.

```cpp
int sly::render::setWeather(Weather profile, float seconds, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

Transition 0–60 seconds. A successful result starts the transition. Explicit fog takes priority over weather fog. Storm adds no flashing lights.

```cpp
sly::command::Ticket ticket{};
int rc=sly::render::setWeather(sly::render::Rain,3.f,ticket);
```

### `render.setEnvironment`

Set the sky gradient, sun color, ambient and directional light contribution, exposure and sky reflection strength for guest water.

```cpp
int sly::render::setEnvironment(const Environment& profile, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

RGB, opacity, ambient, sunlight and reflection use 0–1. Rotation ±360 degrees, exposure 0–2. The native forward pass may select the unshadowed light. Static geometry retains its baked lighting.

```cpp
sly::command::Ticket ticket{};
int rc=sly::render::setEnvironment({},ticket);
```

### `render.setTime`

Set the hour for the visual day cycle. It moves the sun and changes sky color, forward lighting and guest water reflections.

```cpp
int sly::render::setTime(float hours, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

Use 0 ≤ hours < 24. This is a fixed visual override. To advance time, submit another hour after the last result. Game clocks and mission timers are unchanged.

```cpp
sly::command::Ticket ticket{};
int rc=sly::render::setTime(18.5f,ticket);
```

### `render.setFog`

Apply a distance fog override to the main scene. Density zero disables fog until this lease ends.

```cpp
int sly::render::setFog(const Fog& profile, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

Normalized RGB and density 0–1. Distances in cm, 1 ≤ near < far ≤ 1,000,000. Individual native surfaces retain their fog factors.

```cpp
sly::command::Ticket ticket{};
int rc=sly::render::setFog({{.7f,.8f,.9f},300,5000,.7f},ticket);
```

### `render.setSky`

Project a loaded, declared equirectangular PNG behind world geometry. The renderer keeps an independent copy after a successful result.

```cpp
int sly::render::setSky(sly_handle_t image, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

Use assets.read and assets.write to resolve and request a 2:1 image up to 1024 × 512. Wait for the load result. Keep the handle live through the sky result. The host samples the RGB panorama on a 96 × 54 grid.

```cpp
sly::command::Ticket ticket{};
int rc=sly::render::setSky(image,ticket);
```

### `shader.validate`

Compile a postColor graph to three RGB transform rows for the active desktop renderer. Failed validation identifies the offending node. The current preview stays intact.

```text
shader.validate({backend, graph}) → {valid, backend, diagnostics, rows?}
```

- **Permission** `developer.trusted`
- **ABI** `JSON-RPC 2.0 / 2`
- **Source** `Sly3-Release/runtime/shader_api.cpp`
- **Validation** `Test-ShaderPass.py`

Requires SLYFORGE_DEV_SHADER=1, --dev-inspect and session.hello with shader true in an unpaused isolated Test World. Use opengl or vulkan. One scene input, 1–12 nodes, bounded coefficients. No source or bytecode.

```text
python .\guide\Shader-preview.py <pid> --backend opengl --graph .\gray.json
```

### `shader.installPass`

Install the validated color transform at a simulation boundary for subsequent game pictures and screenshots. The completed ticket is also the pass handle.

```text
shader.installPass({world, backend, graph}) → {active, frame, backend, ticket, pass, status}
```

- **Permission** `developer.trusted`
- **ABI** `JSON-RPC 2.0 / 2`
- **Source** `Sly3-Release/runtime/shader_api.cpp`
- **Validation** `Test-ShaderPass.py`

One active pass in an authenticated developer shader session. Requires a fresh world handle and the active backend. A rejected replacement preserves the previous pass. Close the session after a timeout.

```text
python .\guide\Shader-preview.py <pid> --backend vulkan --seconds 1.5
```

### `shader.releasePass`

Release this connection’s active pass. The original presentation path resumes on subsequent draws.

```text
shader.releasePass({world, pass}) → {active, frame}
```

- **Permission** `developer.trusted`
- **ABI** `JSON-RPC 2.0 / 2`
- **Source** `Sly3-Release/runtime/shader_api.cpp`
- **Validation** `Test-ShaderPass.py`

Use the latest successful pass and a current world handle. Pausing, world changes, disconnect and reauthentication revoke the preview. A repeated release returns a stale handle error.

```text
python .\guide\Shader-preview.py <pid> --backend opengl --seconds 1
```

### `water.setParameters`

Create or update a visual water patch centered on an owned scene entity. Waves and crest foam animate in world space with sky reflections.

```cpp
int sly::water::setParameters(sly_handle_t surface, const Parameters& settings, sly::command::Ticket& ticket)
```

- **Permission** `render.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

Use entity.write to spawn the anchor. Two patches per guest, four total. Extents 10–5,000 cm. See Environment.md for wavelength, height, speed and color limits. Collision, swimming and getDepth are unchanged.

```cpp
sly::command::Ticket ticket{};
int rc=sly::water::setParameters(surface,{},ticket);
```

### `vfx.spawn`

Start a deterministic Sparks, Smoke or Fireflies emitter at a world position. The successful ticket is the emitter handle.

```cpp
int sly::vfx::spawn(Effect effect, const Parameters& pose, sly::command::Ticket& ticket)
```

- **Permission** `effects.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

Four emitters per guest, 16 per world, 1–48 particles each. Positions in cm, Z up. See Environment.md for lifetime, speed and size limits.

```cpp
sly::command::Ticket ticket{};
int rc=sly::vfx::spawn(sly::vfx::Fireflies,{{0,0,180}},ticket);
```

### `vfx.update`

Replace the position, color and motion parameters of an owned emitter. Its original spawn handle stays valid.

```cpp
int sly::vfx::update(Handle emitter, const Parameters& settings, sly::command::Ticket& ticket)
```

- **Permission** `effects.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

The same bounds as spawn apply. Keep the update ticket separate from the emitter handle. Foreign and stopped emitters return SLY_E_STALE_HANDLE.

```cpp
sly::command::Ticket ticket{};
int rc=sly::vfx::update(emitter,{{0,0,240},{.1f,.4f,1}},ticket);
```

### `vfx.stop`

Stop an owned emitter, remove its visible particles and release its slot when the ticket succeeds.

```cpp
int sly::vfx::stop(Handle emitter, sly::command::Ticket& ticket)
```

- **Permission** `effects.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/environment.h`
- **Validation** `Test-Environment.py`

Use the successful spawn handle once. A second stop returns SLY_E_STALE_HANDLE. Code replacement and unload clear all owned emitters.

```cpp
sly::command::Ticket ticket{};
int rc=sly::vfx::stop(emitter,ticket);
```

### `interaction.register`

Display the mapped button glyph and label of the nearest owned anchor. Read focus and the edge count with interaction::getState.

```cpp
int sly::interaction::registerPrompt(Handle entity, Anchor anchor, Action action, command::Ticket& prompt)
```

- **Permission** `interaction.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

Eight prompts per module. Local offset up to 500 cm, radius above zero through 600 cm. Use 1–31 printable ASCII characters without &. Confirm, Back, Previous and Next observe input without capturing it. See Test-Gameplay.py.

```cpp
sly::interaction::Anchor anchor{{0,0,45},180,"Inspect"};
int rc=sly::interaction::registerPrompt(actor,anchor,slyforge::ui::Next,prompt);
```

### `interaction.remove`

Remove the owned prompt and release its focus so another nearby prompt may appear.

```cpp
int sly::interaction::remove(Handle prompt, command::Ticket& ticket)
```

- **Permission** `interaction.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

Use the successful registration ticket. Removing the underlying scene entity invalidates the prompt. Active interaction objectives fail on target loss. See Test-Gameplay.py.

```cpp
int rc=sly::interaction::remove(prompt,ticket);
```

### `damage.apply`

Subtract health from an owned scene entity. A lethal hit removes its model, collider and prompts and can satisfy a Defeat task.

```cpp
int sly::damage::apply(Handle target, unsigned amount, Category category, command::Ticket& ticket)
```

- **Permission** `gameplay.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

Targets start with 100 health. Send 1–100 points of Impact or Hazard. getHealth reports the latest category. A destroyed entity returns stale. Campaign characters are excluded. See Test-Gameplay.py.

```cpp
int rc=sly::damage::apply(actor,35,sly::damage::Impact,ticket);
```

### `ai.setGoal`

Move an owned, unattached actor along the native navigation mesh or straight to a goal on the flat Test World floor. Poll ai::getProgress for arrival or blockage.

```cpp
int sly::ai::setGoal(Handle actor, Point destination, float speed, command::Ticket& ticket)
```

- **Permission** `ai.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

Speed 1–900 cm/s. Levels need a loaded walkable region (up to 64 points). On the Test World floor keep X and Y within ±24000 cm and actor Z at 0–300 cm. Aim at Z=0 or actor height (±1 cm). Reissue blocked orders. See Test-Gameplay.py.

```cpp
int rc=sly::ai::setGoal(actor,{8120,1600,180},120,ticket);
```

### `ai.followPath`

Move an owned, unattached actor along checked segments. Levels use the native mesh and blocking polygons. The flat Test World floor uses straight segments without obstacle avoidance.

```cpp
int sly::ai::followPath(Handle actor, const spatial::Path& path, float speed, command::Ticket& ticket)
```

- **Permission** `ai.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

Supply 2–64 points at 1–900 cm/s. Start within 1 cm horizontally and 300 cm vertically. On the Test World floor keep X and Y within ±24000 cm and actor Z at 0–300 cm. Use one plane for all points, ground or actor height (±1 cm). See Test-Gameplay.py.

```cpp
int rc=sly::ai::followPath(actor,path,120,ticket);
```

### `actor.inspect`

Read the exact live placement in an edited level. Use the record, source OID and proxy instance printed by Studio.

```cpp
int sly::actor::inspect(Key key, State& state)
```

- **Permission** `world.read / entity.read`
- **ABI** `command.1`
- **Source** `guest/include/sly/actor.h`
- **Validation** `actor_binding_test.cpp`

Use only an unambiguous active placement from this package’s level parts. Wait for SLY_OK before reading the output. Missing targets, players and stale keys are rejected.

```cpp
sly::actor::State state{};
if (sly::actor::inspect(self, state) != SLY_OK || !state.active) return;
```

### `actor.alert`

Ask a newly placed guard to notice the player using its native AI. The host checks both actors again before applying the request.

```cpp
int sly::actor::alert(Key key, float radiusCm, command::Ticket& ticket)
```

- **Permission** `world.read / entity.read / player.read / ai.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/actor.h`
- **Validation** `actor_binding_test.cpp`

Use 1 to 5,000 cm on a new guard owned by this package. Requires a valid native detection entry. Poll the ticket on a later update. Existing actors remain read-only.

```cpp
sly::command::Ticket ticket{};
int rc = sly::actor::alert(self, 400.f, ticket);
```

### `npc.update`

Follow a leader, patrol or guard an arena. Pursue an owned target, wind up and submit damage within reach. Read agent.hit after the host confirms a strike.

```cpp
int sly::npc::update(Agent& agent, const Behavior& behavior, const Orders& order, float seconds)
```

- **Permission** `entity.write / gameplay.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/npc.h`
- **Validation** `npc_arena.py`

Use completed spawn tickets from this guest. Pass elapsed seconds from 0 to 1. Direct XY poses keep Z fixed and cap each movement step at 0.1 seconds. Allow one command per guest update. See [NPC Arena](NPCs.md).

```cpp
int rc = sly::npc::update(helper, escort, {enemy, &playerPosition}, seconds);
```

### `boss.update`

Drive an owned boss through health-based phases. Each row selects a movement profile, attack and optional transition pause. Read fight.phase and fight.changed after each turn.

```cpp
template<unsigned N> int sly::boss::update(Fight& fight, const Phase (&phases)[N], const npc::Orders& order, float seconds)
```

- **Permission** `entity.write / gameplay.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/boss.h`
- **Validation** `npc_arena.py`

Use 1–100 rows with descending HP thresholds starting at 100. Pause for 0–60 seconds. A new phase cancels an unsubmitted windup. The same movement and command limits as npc.update apply. See [NPC Arena](NPCs.md).

```cpp
int rc = sly::boss::update(rival, phases, {helper.actor}, seconds);
```

### `mission.start`

Start one authored mission per module with a title, task labels, dependencies and optional restored completion mask. Read progress through mission::getState.

```cpp
int sly::mission::start(const Definition& definition, command::Ticket& mission)
```

- **Permission** `mission.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

One to eight tasks. Nonzero id and required mask, earlier dependencies only. Interact, Defeat and Arrive use owned subjects and their corresponding grants. Store only progress with separate save permissions. See Test-Gameplay.py.

```cpp
sly::mission::Definition job{73,1,1,0,"Harbour",{{prompt,sly::mission::Interact,0,"Inspect"}}};
int rc=sly::mission::start(job,mission);
```

### `mission.setTask`

Activate the selected objective after prerequisites, update the HUD, retry a failed objective or resolve a custom predicate.

```cpp
int sly::mission::setTask(Handle mission, unsigned task, TaskState state, command::Ticket& ticket)
```

- **Permission** `mission.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

Zero-based task index. One active task. Active, Failed and Succeeded transitions are checked. Only Custom tasks accept manual success. Other tasks require the bound gameplay event. See Test-Gameplay.py.

```cpp
int rc=sly::mission::setTask(mission,0,sly::mission::Active,ticket);
```

### `mission.complete`

Finalize a successful or failed mission, dismiss its HUD and retain the result until the next start or unload.

```cpp
int sly::mission::complete(Handle mission, Outcome outcome, command::Ticket& ticket)
```

- **Permission** `mission.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

No active task. Success requires all required tasks complete. Failure requires a failed task. Saving is explicit with save::write and save.write permission. Campaign progress stays separate. See Test-Gameplay.py.

```cpp
int rc=sly::mission::complete(mission,sly::mission::Success,ticket);
```

### `mission.abort`

Cancel an active mod mission and dismiss its objective HUD. The result remains readable for retry or cleanup.

```cpp
int sly::mission::abort(Handle mission, command::Ticket& ticket)
```

- **Permission** `mission.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/gameplay.h`
- **Validation** `Test-Gameplay.py`

Only running missions. No controls are captured. Independently issued prompts and scene actors remain owned until removed or unloaded. See Test-Gameplay.py.

```cpp
int rc=sly::mission::abort(mission,ticket);
```

### `audio.play`

Queue a loaded PCM WAV on the game mixer. A successful ticket identifies the new voice.

```cpp
int sly::audio::play(sly_handle_t clip, Bus bus, bool loop, Voice& voice)
```

- **Permission** `audio.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Resolve a WAV with assets.read and load it with assets.write first. Four direct voices per guest and 16 concurrent voices in the world.

```cpp
sly::audio::Voice voice{};
int rc=sly::audio::play(clip,sly::audio::Effects,true,voice);
```

### `audio.setEmitter`

Place an owned voice in world space with linear distance falloff and camera-relative stereo panning.

```cpp
int sly::audio::setEmitter(Voice voice, Position position, float radius, sly::command::Ticket& ticket)
```

- **Permission** `audio.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Also requires camera.read. Coordinates are in centimetres, Z up, within ±1,000,000. Radius is 1 through 1,000,000 cm.

```cpp
sly::command::Ticket edit{};
int rc=sly::audio::setEmitter(voice,{100,0,40},750,edit);
```

### `audio.setGain`

Change the gain of one bus in this module, including its current and future voices.

```cpp
int sly::audio::setGain(Bus bus, float gain, sly::command::Ticket& ticket)
```

- **Permission** `audio.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Effects, Music and Speech each accept gain 0 through 1. The game master volume and mute still apply.

```cpp
sly::command::Ticket edit{};
int rc=sly::audio::setGain(sly::audio::Music,0.6f,edit);
```

### `audio.stop`

Stop an owned voice immediately or start a linear fade and release the voice when it reaches silence.

```cpp
int sly::audio::stop(Voice voice, float seconds, sly::command::Ticket& ticket)
```

- **Permission** `audio.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Seconds must be 0 through 10. A second nonzero fade conflicts. Zero stops an active fade immediately.

```cpp
sly::command::Ticket edit{};
int rc=sly::audio::stop(voice,0.25f,edit);
```

### `dialogue.start`

Show a guest-authored conversation using the mapped game controls and HUD. The successful ticket is the session handle.

```cpp
int sly::dialogue::start(const Script& script, Session& session)
```

- **Permission** `dialogue.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

One active conversation or cinematic across guests. Choose localized copy before submission. Up to five reachable nodes, two choices per node, ASCII without ampersands. Optional speech needs audio.write and a loaded WAV.

```cpp
sly::dialogue::Script scene{1,1,{{0,"Guide","Welcome.","",0,{}}}};
sly::dialogue::Session conversation{};
int rc=sly::dialogue::start(scene,conversation);
```

### `dialogue.choose`

Follow an offered branch or end the conversation. The controller can also select a branch.

```cpp
int sly::dialogue::choose(Session session, unsigned option, sly::command::Ticket& ticket)
```

- **Permission** `dialogue.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Zero-based options. Choices must refer to a later node or dialogue::End. A queued choice expires if controller input moves past its node.

```cpp
sly::command::Ticket edit{};
int rc=sly::dialogue::choose(conversation,0,edit);
```

### `dialogue.close`

Dismiss this conversation and release its controller focus and speech voice.

```cpp
int sly::dialogue::close(Session session, sly::command::Ticket& ticket)
```

- **Permission** `dialogue.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

The host leaves the underlying camera alone. Closing an inactive session returns SLY_E_STALE_HANDLE.

```cpp
sly::command::Ticket edit{};
int rc=sly::dialogue::close(conversation,edit);
```

### `timeline.play`

Start an authored camera sequence with subtitles, optional animation and music. The successful ticket identifies the sequence.

```cpp
int sly::timeline::play(const Track& track, Sequence& sequence)
```

- **Permission** `cinematic.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Requires camera.write and a free camera. Up to ten keys in 300 seconds. Optional bindings need animation.write or audio.write.

```cpp
sly::timeline::Track track{};
track.id=1; track.count=1; track.duration=3;
track.keys[0]={0,{0,0,180},90,0,60,sly::timeline::Cut,"Arrival",1};
sly::timeline::Sequence sequence{};
int rc=sly::timeline::play(track,sequence);
```

### `timeline.seek`

Rebuild the camera, bound animation pose, music offset and subtitle at a time in this sequence.

```cpp
int sly::timeline::seek(Sequence sequence, float seconds, sly::command::Ticket& ticket)
```

- **Permission** `cinematic.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Use 0 through the authored duration. Event bits stay set on rewind. Keep the loaded music handle valid until the sequence ends.

```cpp
sly::command::Ticket edit{};
int rc=sly::timeline::seek(sequence,1.5f,edit);
```

### `timeline.skip`

Resolve the onSkip event mask and release the camera, input, animation and soundtrack.

```cpp
int sly::timeline::skip(Sequence sequence, sly::command::Ticket& ticket)
```

- **Permission** `cinematic.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Only authored event bits may be in the mask. Read timeline::getState and compare its event mask with the previously observed mask.

```cpp
sly::command::Ticket edit{};
int rc=sly::timeline::skip(sequence,edit);
```

### `timeline.stop`

Abort playback and restore camera control and the previous bound animation time without adding skip events.

```cpp
int sly::timeline::stop(Sequence sequence, sly::command::Ticket& ticket)
```

- **Permission** `cinematic.write`
- **ABI** `command.1`
- **Source** `guest/include/sly/story.h`
- **Validation** `Test-StoryLive.py`

Already reported events stay set. The latest sequence outcome remains readable until replacement or module teardown.

```cpp
sly::command::Ticket edit{};
int rc=sly::timeline::stop(sequence,edit);
```

### `debug.attach`

Attach to the required guest and list its observed source checkpoints.

```text
debug.attach({instance}) → {session, sites}
```

- **Permission** `developer.debug`
- **ABI** `JSON-RPC 2.0 / 2 + debug`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`
- **Validation** `Test-DevDebug.py`

Windows Test World with --dev-inspect --dev-debug and one independent C++ HUD project using <sly/debug.h>. Use token and debug=true on the same connection. No service or event exports.

```text
SlyForge.Cli.exe debug <pid> debugsample
```

### `debug.setBreakpoint`

Stop on the next visit to a checkpoint observed in this guest. Use debug.inspect to read the stop.

```text
debug.setBreakpoint({session, source, line}) → {breakpoint, location}
```

- **Permission** `developer.debug`
- **ABI** `JSON-RPC 2.0 / 2 + debug`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`
- **Validation** `Test-DevDebug.py`

One active checkpoint per session. Use a basename and compiled line from debug.attach. Setting another replaces the previous breakpoint. Uninstrumented lines are rejected.

```text
SlyForge.Cli.exe debug <pid> debugsample break=main.cpp:10 inspect
```

### `debug.pause`

Pause the selected update task at its next cooperative checkpoint. The simulation continues.

```text
debug.pause({session}) → {ticket, location, simulationFrame, reason}
```

- **Permission** `developer.debug`
- **ABI** `JSON-RPC 2.0 / 2 + debug`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`
- **Validation** `Test-DevDebug.py`

The request waits up to one second for a completed yield. On a timeout the runtime releases the session. A paused task returns the existing stop.

```text
SlyForge.Cli.exe debug <pid> debugsample pause inspect
```

### `debug.step`

Run from a suspended checkpoint to the next one using into, over or out.

```text
debug.step({session, mode}) → {location, simulationFrame, reason}
```

- **Permission** `developer.debug`
- **ABI** `JSON-RPC 2.0 / 2 + debug`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`
- **Validation** `Test-DevDebug.py`

Step depth follows SLY_DEBUG_CALL. Step out needs a parent task. An active breakpoint can stop a step earlier. Intermediate native code and ordinary lines cannot be stepped.

```text
SlyForge.Cli.exe debug <pid> debugsample pause into inspect over inspect out inspect
```

### `debug.inspect`

Read the suspended source location and the scalar watches supplied at that checkpoint.

```text
debug.inspect({session, frame}) → {location, simulationFrame, reason, variables}
```

- **Permission** `developer.debug`
- **ABI** `JSON-RPC 2.0 / 2 + debug`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`
- **Validation** `Test-DevDebug.py`

Use frame 0 only. Up to eight named int, unsigned, finite float or bool watches. With a breakpoint armed, the request can wait up to one second for a hit. No raw memory access.

```text
SlyForge.Cli.exe debug <pid> debugsample pause inspect
```

### `debug.resume`

Continue the guest update task from the suspended line.

```text
debug.resume({session}) → {status}
```

- **Permission** `developer.debug`
- **ABI** `JSON-RPC 2.0 / 2 + debug`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`
- **Validation** `Test-DevDebug.py`

Resume keeps the current breakpoint armed until detach. The task runs on its next scheduled update. World and input state may have changed.

```text
SlyForge.Cli.exe debug <pid> debugsample pause inspect resume
```

### `debug.detach`

Clear the breakpoint, release a paused task and invalidate the debug handle.

```text
debug.detach({session}) → {status}
```

- **Permission** `developer.debug`
- **ABI** `JSON-RPC 2.0 / 2 + debug`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`
- **Validation** `Test-DevDebug.py`

The CLI detaches at the end of each run. Disconnect, a new handshake, world expiry or timeout also release the task.

```text
SlyForge.Cli.exe debug <pid> debugsample pause inspect
```

### `profile.capture`

Read recent simulation intervals, simulation-thread CPU time, scheduled guest time, callback counts and import traffic.

```text
profile.capture({frames}) → {worldSerial, frames, budgetNs, gpuNs}
```

- **Permission** `developer.profile`
- **ABI** `JSON-RPC 2.0 / 2–4 + capture`
- **Source** `Sly3-Release/runtime/dev_rpc.cpp`
- **Validation** `Test-DevDebug.py`

Use capture=true in session.hello. Request 1–120 consecutive completed ticks in the current world. CPU samples use the Windows thread clock, which can read zero or be unavailable. GPU timestamps are unavailable and return null.

```text
SlyForge.Cli.exe capture <pid> 12
```
