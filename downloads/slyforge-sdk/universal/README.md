# SlyForge mods for Europe and USA

Each row offers one package for both Sly 3 editions. Use your own European (PAL) or USA game data and a SafeHouse build with SlyForge mod support.

| Mod | Install | Edit in Studio | C++ | First try |
| --- | --- | --- | --- | --- |
| [Astra Jetpack Pro](../samples/astra-jetpack-pro/README.md) | [Package](../samples/astra-jetpack-pro/dist/astra-jetpack-pro.sly3mod) | [Project](../samples/astra-jetpack-pro/Astra%20Jetpack%20Pro.slyn) | [main.cpp](../samples/astra-jetpack-pro/src/main.cpp) | Hold L1 in Test World to fly. |
| [Survey Jetpack](Samples/jetpack/README.md) | [Package](Packages/outback-survey-jetpack.sly3mod) | [Project](Samples/jetpack/Survey%20Jetpack.slyn) | [main.cpp](Samples/jetpack/src/main.cpp) | Release L1 to cool down and land to refuel. |
| [Canal Coupe](Samples/canal-coupe/README.md) | [Package](Packages/canal-coupe.sly3mod) | [Project](Samples/canal-coupe/Canal%20Coupe.slyn) | [main.cpp](Samples/canal-coupe/src/main.cpp) | Press L3 + R3 to open the garage. |
| [Canal Taxi](Samples/canal-taxi/README.md) | [Package](Packages/canal-taxi.sly3mod) | [Project](Samples/canal-taxi/Canal%20Taxi.slyn) | [main.cpp](Samples/canal-taxi/src/main.cpp) | Select the taxi in the garage and press Cross. |
| [NPC Arena](Samples/npc-arena/README.md) | [Package](Packages/npc-arena.sly3mod) | [Project](Samples/npc-arena/NPC%20Arena.slyn) | [main.cpp](Samples/npc-arena/src/main.cpp) | In Test World, press L1 to recall Pip. |
| [Pip vs Cinder](Samples/pip-vs-cinder/README.md) | [Package](Packages/pip-vs-cinder.sly3mod) | [Project](Samples/pip-vs-cinder/Pip%20vs%20Cinder.slyn) | [C++](Samples/pip-vs-cinder/include/duel.h) | Hold L3 and tap L1 in a level or Test World. Hold Up to switch between playing and watching. |

**Play.** Open a package link and choose **Download raw file** on GitHub. In SafeHouse, choose **Sly 3 → Mods → Import mod**, select the `.sly3mod`, review the permissions and enable it. Try one jetpack at a time.

**Edit.** Download the `.slyn` project into an empty folder and open it in [SlyForge Studio](../Studio.md). Select your installation and press **F5** for Test World. If you use the loose C++ files, copy the complete project folder. Use a new mod ID for a separate variant.

**Already installed?** Back up your changes before replacing a mod with the same ID. For an original Alpha Coupe or Survey Jetpack, use the [matching PAL or USA package](../samples/README.md) for the initial upgrade.

**Check downloads.** Compare your file’s SHA-256 with [SHA256SUMS.txt](SHA256SUMS.txt). To verify the full checkout, run `sha256sum -c universal/SHA256SUMS.txt` from `downloads/slyforge-sdk`.

[Survey model and sound credits](../../../tools/SlyForgeSDK/samples/gadgets/README.md) · [Vehicle model](../../../tools/SlyForgeSDK/samples/vehicles/CanalCoupe.model.json) · [Arena model generator](../../../tools/SlyForgeSDK/guest/samples/npc-arena/export.py)
