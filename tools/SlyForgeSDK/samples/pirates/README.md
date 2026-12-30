# Pirates ship workshop

This example moves the stock **Boat galleon medium** and changes its maximum health in Sly 3's Pirates sea world. Build the patch locally using your SafeHouse extraction. The example folder contains source only.

## First playable ship edit

Use the PAL Sly 3 installation (`SCES-53409`). Open `p_at_sea` (world record `32`), switch to **Objects**, and search for `44989` in `p_boat_galleon_medium`. The ship's native class is `SHIP`, class ID `0x58`. For a placement-only edit in the SDK, enter `125` for Δ X, then choose **Queue move**. Y and Z stay at zero. Use **F5** for an isolated test or **Export world mod…** for a SafeHouse package.

The PowerShell 7 recipe reads [stock-ship.json](stock-ship.json) for the displacement and maximum-health settings. It edits the stock `1968` list, which contains port and starboard capacity in that order. The sample increases capacity from `100 / 100` to `150 / 175`. It leaves the native current-health initialization in place. Supply paths to your native SafeHouse executable and extracted game data. For a development executable that relies on DLLs in a separate runtime directory, pass `-RuntimeDllDir` as well.

```powershell
pwsh -NoProfile -File .\Build-StockShipPatch.ps1 `
  -Runtime 'C:\SafeHouse\bin\Sly3-Release.exe' `
  -PalData 'C:\SafeHouse\installations\sly3-pal'
```

The script records the original position and health limits, then saves the changed world part to a private editor project and exports `pirates-stock-ship.sly3mod`. It reads both edits back in a fresh editor session, confirms the package's region and world fingerprint, and checks that the original part's SHA-256 stayed the same. Import a successful result through **Map Editor → Installed mod packages → Import mod…**. AI and mission logic can move a ship again after the world starts, so the editor readback verifies its authored position. The temporary directory contains the package and complete logs.

## Author a custom hull in the SDK

Run the [original asset generator](../models/build_samples.py), import its `harbor-skiff.glb` and place it in a scene. The sample hull, deck, mast and flag are independent meshes. For your own design, add the named cannon mount and muzzle nodes in the modelling tool and export the complete rig as GLB. Keep an unmodified copy to compare bind poses, scale and orientation. [Model guide](../../src/help/Models.en.md)

[`ship-design.draft.json`](ship-design.draft.json) is a prospective SDK authoring file. The shown mount, muzzle and animation names are declarations you would add to your own asset. The current `.sly3mod` loader understands already-converted game parts. It does not import this draft, inject a GLB hull or add custom cannons or health values from the JSON.

## Native fields for the future adapter

| Design field | Sly 3 binding to validate |
| --- | --- |
| World and template | `p_at_sea`, record `32`. Resolve a `SHIP` root by world, group and OID. Some ship OIDs also appear as `PROXY` records. |
| Hull | A native Sly 3 model/object writer must serialize the visual model while preserving the stock actor, navigation and collision bindings. `FImportModel` for Sly 3 currently returns the engine's unsupported result. |
| Per-side health | `1964/1965` set current HP, `1967/1968` maximum HP and `1970/1971` the saved cannon-health share. Each setter takes two values in `(port HP, starboard HP)` order. For the existing `1968` list of the stock template, the editor uses `listset:1968:0=150` and `listset:1968:1=175`. |
| Cannon mount | `1989` takes side, relative cannon OID, muzzle child OID and firing animation state-machine OID. The cannon is an ALO. The muzzle and animation resolve below that cannon. The stock logic allows up to six per side. |
| Stock shots | `1980` references the projectile proxy and `1982` is the range option. `FFireCannon` requires a resolved projectile proxy, cannon and muzzle, and an armed cannon state. The medium galleon probe found five stock mounts per side. |

The future compiler should resolve the authored model nodes and validate their hierarchy, side, count and relative object bindings against the chosen game's extraction. A replacement should preserve the stock actor and collision first. A spawn action should instantiate a compatible native ship template in a loaded Pirates world, resolve its own child references, then register it with the existing ship initialization. Any future in-game menu should offer only compiled, region-compatible IDs. A failed validation should leave the live world and installed packages intact.

See [native ship options and cannon setup](../../../../Sly3-Release/game/ship3.cpp), [Sly 3 model adapter states](../../../../Sly3-Release/editor_game3.cpp) and the [SafeHouse overlay format](../../../../docs/MODDING.md).
