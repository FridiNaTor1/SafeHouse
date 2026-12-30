# SlyForge reference format v1

The JSON is UTF-8. File paths and catalog keys are case-sensitive. All examples, comments, source and signatures are plain text. Render with textContent, including strings such as <sly/sdk.h>. Never evaluate snippets.

- `schema` is 1 and `revision` is the input Git commit. `root` is the repository-relative guide and sample directory (`downloads/slyforge-sdk`). `includeRoot` is the separate repository-relative Guest Kit source directory (`tools/SlyForgeSDK/guest/include`). For older indexes without `includeRoot`, use `root` followed by `/samples/sdk/include`.
- `stats` counts `files`, `headers`, `publicHeaders`, `detailHeaders`, `symbols`, `api`, `headerApi`, `examples`.
- `groups[]` holds `id`, `title`, `summary`. Text fields here and in header metadata are objects with `en` and `nl`. IDs are core, behavior, ui, world, render, gameplay and internals.
- `headers[]` also indexes the two support files. Keys include `path` (relative to `includeRoot`), `kind` (public, detail, rust or support), `group`, `title`, `summary`, `usage`, optional `limits` (en/nl), `include` (the recommended directive or empty), `guide` (relative to `root`), `related[]` and `includes[]` (other paths relative to `includeRoot`), `source`, `symbols[]`, `api[]` (catalog names) and `examples[]`.
- `symbols[]` gives `name`, `qualified`, `kind`, `signature`, `line`, `endLine`, `comment`, `api[]`, `access` (public, internal or private) and `condition` (source guard or empty). Use the path, qualified name and line to identify overloads. Multiple fields can share a line. Source line spans are 1-based and inclusive. Public functions and constructors outside the catalog have an extra `note` (en/nl) explaining the declaration. These source notes carry no runtime test or platform guarantee.
- `examples[]` gives `kind` (sample, guide or fragment), `title` (en/nl), `path` (relative to root), `line`, `endLine`, `code`. Authored fragments have empty paths and zero line numbers. Excerpts may depend on surrounding declarations.
- `api[]` at the root is the original array from guide/API-CATALOG.json with additional `header` (same key as headers[].path), `lines[]` (declaration lines), `descriptionNl` (Dutch quick explanation) and `limitNl` (Dutch limit and availability details). Preserve punctuation, e.g. ui.focus and ui::focus select distinct overloads. IPC and CLI operations have no guest header. Original `source` points into the SDK's development layout. Use `header` to link to a shipped file. `status` and `proof` are metadata from the catalog. They do not establish platform support.
- Platform or host availability cannot be inferred from a C++ guard alone. Preserve the full permission and ABI strings. Slash-separated permissions can be alternatives or simultaneous requirements depending on the operation.

## Regeneration

Use Python 3.10 or later with the standard library. Run from the generator directory. Replace SDK_ROOT with the local `downloads/slyforge-sdk` directory in a checkout that also contains `tools/SlyForgeSDK/guest/include`. The generator reads both trees directly and stores the revision supplied on the command line. It needs no network, Git client or compiler. The destination directory must already exist outside both input directories.

```text
python -B export_sdk.py SDK_ROOT --revision 7efe07b2c6ee8760a3eb3e0a2af22b30e7129031 -o index.json
python -B export_sdk.py SDK_ROOT --revision 7efe07b2c6ee8760a3eb3e0a2af22b30e7129031 -o index.json --check
python -B test_export_sdk.py SDK_ROOT --revision 7efe07b2c6ee8760a3eb3e0a2af22b30e7129031 --reference index.json
```

The second command checks the exact JSON bytes without writing. The tests compare the text of each included source file, symbol spans, declaration inventory, catalog fields, selected overloads and code excerpts. They check numeric limits and API identifiers in Dutch against the English entries. Source and example line endings are normalized to LF.

The sample tree at `root/samples/sdk/include` contains 35 files in this revision. Each file also exists in the Guest Kit with identical content. The generator rejects a sample file missing from the kit or a difference in source text after newline and UTF-8 BOM normalization.

## Voyage headers

The full Guest Kit adds `sly/atlas.h`, `sly/ship.h` and `sly/plot.h`. Show their `limits`, declaration notes, source and examples even when their catalog lists are empty. Use `includeRoot` and `path` for header links. Keep guide and sample links under `root`. The guides explain related commands or assets. The three headers and their notes describe the voyage operations themselves.

These headers contribute 215 declarations, including 28 public callables and six distinct overloads of `sly::atlas::mount`. The five new examples are authored fragments for wasm32 guests. The tests check SDK identifiers, field names and call argument counts. For host checks, review `Sly3-Release/runtime/world_map.cpp` (map ownership, grants, shapes, steering), `Sly3-Release/runtime/host.cpp` (HUD grants) and `Sly3-Release/game/ship3.cpp` (repairs) at the same revision.

## Updating the SDK

The declaration reader covers the C, C++ and Rust constructs used in this kit. It retains conditional branches, public and private members, type aliases, enum values, named constants, macros and the garage icon list. Function-local variables and local implementation types remain visible in the source. When the kit changes, review the new declarations and catalog prose, update bilingual metadata, then revise counts only after checking the new inventory. Use the actual source revision for all three commands.

In this snapshot 34 public headers, two detail headers and two support files yield 1,856 indexed declarations. The 204 guest records link to 218 callable declarations. Another 66 public callables have bilingual notes. The other 34 catalog records document developer IPC and CLI operations. There are 49 example placements, including 44 distinct code blocks across all files. Nine fragments are authored specifically for the reference. The original 238 catalog examples are available separately. These checks cover source and documentation consistency. Compilation and in-game behavior require separate testing.
