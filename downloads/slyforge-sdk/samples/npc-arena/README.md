# NPC Arena for Test World

Open the project for your own disc edition in [SlyForge Studio](../../Studio.md). Keep the entire project folder together, including the two original GLB models in `files/assets/mod`.

| Edition | Editable project | C++ entry point | Ready to import |
| --- | --- | --- | --- |
| Europe (PAL) | [PAL](PAL) | [main.cpp](PAL/src/main.cpp) | [NPC Arena PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/NPC-Arena-PAL.sly3mod) |
| USA | [USA](USA) | [main.cpp](USA/src/main.cpp) | [NPC Arena USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/NPC-Arena-USA.sly3mod) |

1. Copy your edition's folder to a writable location. Open **NPC Arena.slyn**, build it, then choose the flat **Test World**.
2. Watch Pip, the teal companion, take on Cinder. Press **L1** or the mapped key to recall Pip. Press it again to send Pip back.
3. Watch the HUD as Cinder reaches 70 and 30 HP. Edit a phase threshold in the project, rebuild, and restart Test World to compare.

[How to edit the controllers and attach code to a single guard in a level](../sdk/NPCs.md) · [More C++ projects](../README.md)
