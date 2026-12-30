# Pip vs Cinder 1.1

## Nederlands

Je bestuurt de groene zweefrobot Pip. Win drie rondes tegen Cinder. De eerste ronde vraagt twee rake tegenstoten, de tweede drie en de laatste vier. Elke ronde begin je weer met volle energie. Na drie treffers tegen Pip verlies je de wedstrijd.

**Spelen vanuit Studio.** Open `Pip vs Cinder.slyn` in een lege projectmap, kies je Europese of Amerikaanse spelinstallatie en start de gewone **Testwereld** met **F5**. Wacht tot de titel verschijnt. Houd L3 ingedrukt en tik op L1 om de ring te betreden. Met de standaardtoetsen houd je **Tab** vast en tik je op de toets **1** boven de letters. Op AZERTY kan die toets als **&** verschijnen. Bij aangepaste toetsen volg je de symbolen op het scherm. Start het voorbeeld afzonderlijk als een andere mod de camera of deze combinatie gebruikt. Met dezelfde toetsen kun je de ring ook in een gewone wereld oproepen.

| Actie | Standaardknop |
| --- | --- |
| Start de wedstrijd | L3 + L1 |
| Verplaats Pip | Linkerstick of richtingsknop naar links of rechts |
| Ontwijk | R1 zodra **ONTWIJK NU** verschijnt |
| Sla terug | Tik één keer op Kruis bij **SLA NU** |
| Wissel tussen spelen en kijken | Houd Omhoog een halve seconde vast |
| Herstart vanaf ronde 1 | L1 |
| Verlaat de arena en herstel de camera | Cirkel |

Na winst of verlies kun je vijf seconden lang met L1 opnieuw beginnen. Daarna krijg je vanzelf de normale camera en besturing terug. Start een nieuw gevecht met L3 + L1.

Wacht tot de gele balk rood wordt. R1 laat Pip even uit de aanvalslijn springen. De gele balk rechts onderaan toont wanneer je opnieuw kunt ontwijken. Je kunt ook achteruit stappen. Vanaf ronde twee gebruikt Cinder afwisselend een stoot en een ruimere draaiaanval. Stap zo nodig terug naar rechts voordat je slaat. Een vroege aanval wordt geblokkeerd. Kruis ingedrukt houden geeft geen extra slagen.

**Pakket gebruiken.** Importeer `pip-vs-cinder.sly3mod` in SafeHouse via **Sly 3 → Mods**. Controleer de machtigingen en activeer de mod in je afzonderlijke testprofiel. Open de vlakke Testwereld of een level. In een spelversie met de Arena-tab naast de Garage kun je daar kiezen of je zelf speelt of beide robots laat vechten. Je kunt tijdens het gevecht wisselen door Omhoog een halve seconde vast te houden. De standaardcombinatie L3 + L1 werkt ook zonder die tab. Beide regio's gebruiken hetzelfde pakket. De mod vraagt geen toegang tot opgeslagen spellen. Pip, Cinder en de ring bestaan alleen tijdens de arena. Het gevecht eindigt als de mod de invoerfocus verliest.

**In een missie.** De ring zoekt een vlakke plek bij je personage. Bij water, muren of hoogteverschil kan hij boven de grond zweven. Als de camera geen vrij zicht vindt, verplaats je dan een stukje en probeer opnieuw. De missie loopt door, dus kies een rustig moment. Bij een onderbreking of als je personage te ver beweegt, sluit de arena.

**Zelf aanpassen.** Open `include/duel.h`. Verhoog in de eerste regel van `rounds` de wachttijd van `1.05f` naar `1.35f` om Cinder langer te laten opladen. Bewaar je project en start opnieuw met F5. `include/hud.h` bevat de Nederlandse en Engelse tekst. `src/main.cpp` koppelt de bediening, camera, modellen en treffers aan de SDK. Na het bouwen staat het pakket in `dist`. Kies een andere mod-ID als je jouw versie naast dit voorbeeld wilt houden.

## English

You control Pip, the green hoverbot. Beat Cinder in three rounds. You need two counter hits in round one, three in round two and four in the final round. Each round restores your health. Three hits against Pip end the match.

**Play from Studio.** Open `Pip vs Cinder.slyn` in an empty project folder, select your European or US game installation and press **F5** for the regular **Test World**. Wait for the title. Hold L3 and tap L1 to enter the ring. With the default keyboard mapping, hold **Tab** and tap the **1** key above the letters. On AZERTY it may appear as **&**. Follow the on-screen symbols if you remapped the keys. Test this example on its own if another mod uses the same chord or camera. The same controls also open the ring in a regular world.

| Action | Default control |
| --- | --- |
| Start the match | L3 + L1 |
| Move Pip | Left stick or D-pad left and right |
| Dodge | R1 when **DODGE NOW** appears |
| Counter | Tap Cross once at **STRIKE NOW** |
| Switch between playing and watching | Hold Up for half a second |
| Restart from round one | L1 |
| Leave the ring and restore the camera | Circle |

After a win or loss, press L1 within five seconds for a rematch. Otherwise the normal camera and controls return automatically. Start a new match with L3 + L1.

Wait for the yellow bar to turn red. R1 moves Pip out of harm's way for a moment. The yellow meter at the bottom right shows when you can dodge again. You can also back away. From round two, Cinder alternates a ram with a wider spin. Move right to get back into punching range if needed. Cinder blocks early attacks. Holding Cross won't repeat a punch.

**Use the package.** In SafeHouse, import `pip-vs-cinder.sly3mod` under **Sly 3 → Mods**. Review the permissions, enable it in your separate test profile and open the flat Test World or a level. On hosts with an Arena tab beside the Garage, select play or watch there. Hold Up for half a second mid-fight to hand control to or take control from the AI. The L3 + L1 shortcut also works without this tab. One package supports both regions. The mod requests no save access. Pip, Cinder and the ring only exist during the match. Losing input focus ends the fight.

**During a mission.** The ring looks for level ground beside your character and can hover above water, walls or uneven ground. If the camera cannot get a clear view, move a little and try again. The mission keeps running, so choose a quiet moment. An interruption or a large change in your character's position closes the arena.

**Make a change.** Open `include/duel.h`. In the first row of `rounds`, change `1.05f` to `1.35f` to lengthen Cinder's windup. Save the project and run it again with F5. `include/hud.h` contains the English and Dutch text. `src/main.cpp` connects the controls, camera, models and hits to the SDK. Build to export the package to `dist`. Use a new mod ID to keep your variant alongside this example.

The stage model `files/assets/mod/sly-arena-v1.glb` also opts this interactive HUD mod into the Arena tab on compatible hosts. Keep that asset ID if you keep the play and watch controls. The model is visual only. It adds no collision to the world.

## Credits

Pip and Cinder are unchanged SlyForge originals from NPC Arena. The practice ring is an original procedural GLB for this example. The guest uses SlyForge ABI 0.1 with the command API, modal HUD input, temporary camera control, model placement and damage to its own two robots. The host requires player and entity read grants for scene placement. The arena uses no stock game models or music.
