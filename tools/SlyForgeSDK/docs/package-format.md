# Mod package format v1

The Studio writes a standard ZIP containing a UTF‑8 `mod.json` and the asset or source files referenced by the project. Build and inspection share the same validation rules. The reader also opens v1 SafeHouse packages with their original file overlays.

## Manifest

```json
{
  "format": "slymod",
  "formatVersion": 1,
  "apiVersion": 1,
  "id": "harbor-cutter",
  "name": "Harbor Cutter",
  "version": "1.0.0",
  "author": "Harbor Forge",
  "description": "Adds a cutter with two cannon mounts.",
  "game": "sly3",
  "regions": ["Europe"],
  "cover": "art/cover.png",
  "dependencies": [{"id": "harbor-assets", "version": ">=1.2"}],
  "changes": [
    {"target": "harbor-forge.cutter", "operation": "add"},
    {"target": "pirates.harbor.water", "property": "/material/normalMap", "operation": "replace"}
  ]
}
```

Omit optional fields that are unused. Set `regions` to an empty array for a package that applies to all regions of its target game. Manifest and API versions are independent of the mod version. An optional integer `priority` orders unrelated packages from low to high. Dependencies take precedence over priority.

Dependency versions support a single comparison. A bare version means a minimum version. An omitted version, an empty string or `*` accepts any installed version.

## Files and conflicts

- ZIP paths use forward slashes and are relative to the manifest. Assets can be stored in named folders such as `assets/`, `art/`, or `scripts/`. A cover path refers to a file in the same archive.
- `files/` holds path-based SafeHouse overlays. The core compares these by canonical relative path, so two replacements of `files/Textures/64x64_abcd.png` share the key `file:textures/64x64_abcd.png`.
- A property claim uses the key `target#property`. Omit the property to claim the whole target. A JSON Pointer claim such as `/material` includes descendants such as `/material/normalMap`. Separate properties can coexist.
- Profile choices identify the winning mod for each conflict key. Duplicate registrations for the same target or property, missing dependencies and dependency cycles produce errors. The caller applies the ordered plan only when its error list is empty.

The reader accepts one enclosing ZIP directory. It enforces limits of 512 MiB for the archive and total expanded data, 128 MiB per file, 512 KiB for the manifest and 8,192 entries. It rejects absolute paths, traversal, case collisions and archive links.
