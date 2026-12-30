# NPC Arena

Open [NPC Arena.slyn](NPC%20Arena.slyn) for either Europe (PAL) or USA. Build, review the requested permissions and start **Test World**. The project creates two characters and controls their behaviour on the test floor.

Watch Pip, the teal companion, take on Cinder. Press **L1** to recall Pip. Press it again to send Pip back into combat. Watch the HUD when Cinder reaches 70 and 30 HP.

## Edit the fight

Read [main.cpp](src/main.cpp) and change one phase threshold. Build again and compare the same fight. The local headers [npc.h](include/npc.h) and [boss.h](include/boss.h) describe the character and boss controllers. Keep the [Pip](files/assets/mod/pip.glb) and [Cinder](files/assets/mod/cinder.glb) models in the project folder.

[All examples](../../README.md)
