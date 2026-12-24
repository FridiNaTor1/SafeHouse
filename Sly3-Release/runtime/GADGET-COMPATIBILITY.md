# Ability packages and Alpha compatibility

The Windows mod runtime uses `SLY_RUNTIME=ON`, `SLY_RUNTIME_WASM=ON` and `SLY_RUNTIME_BEHAVIOR=ON`. Its default is `SLY_LEGACY_GADGETS=OFF`. Pass that setting explicitly when reusing an existing CMake cache that opted into legacy support.

The Survey Jetpack is a format 3 package. Its `behavior.2` module supplies the ability actions, fuel and heat calculations, vertical speed, camera profile, trail, icon and HUD. The host checks ownership, applies approved results and runs game physics. Missing or failed callbacks cannot switch an ability to native flight.

## Older packages

Alpha data-only gadgets and early `behavior.1` gadgets depend on native actions. Use `-DSLY_LEGACY_GADGETS=ON` only for compatibility builds that need them. Classic builds without a WASM ability host keep the Alpha path by default. Even a compatibility build dispatches `behavior.2` actions to the package.

The package reader still recognizes the original `:jetpack` key, permission and filenames to validate the old wire format. Guest-only registration refuses those gadgets. Existing automated replays match the historical `jetpack:`, `jetpack-audio:` and `jetpack model:` trace labels. These messages report the actual package key or asset and have no effect on action selection.

## Check a release build

Check that `gadget.cpp`, `modgadget.cpp` and `shop.cpp` compile with `SLY_RUNTIME_BEHAVIOR=1` and `SLY_LEGACY_GADGETS=0`. The preprocessed files must omit `legacy::updateResource`, `legacy::applyMotion`, `legacy::DefaultTrail`, `legacy::paintIcon` and the Alpha definition reader. Run `node tools/SlyForgeSDK/guest/tests/behavior/ability.js <path-to-main.wasm>` against the extracted sample to exercise the guest independently.
