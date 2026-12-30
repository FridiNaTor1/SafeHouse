# Maak je eerste mod

**Voor je speelt** — Kies **PAL** of **USA** bij **Start → Gamegegevens**. Is de lijst leeg? Kies de uitgepakte map met `extraction_manifest.json`. Je kunt de HUD alvast bekijken zonder de game te starten.

## Maak een snelheidsmeter die op beweging reageert

1. Open **HUD en camera**. Kies **Snelheidsmeter**. Wissel tussen **Stilstaan** en **Rennen** en vergelijk de waarden. Het voorbeeld gebruikt gesimuleerde beweging.
2. Bekijk de rechten. De meter leest de speler en het bijbehorende object via `player.read` en `entity.read`. Hij tekent de meter met `ui.draw`. Je kunt de camera uit laten.
3. Vul een naam en auteur in. Kies de bovenliggende map. Studio maakt een projectmap met bewerkbare bronbestanden. Volg in `src/main.cpp` een functie met **F12** om te zien waar de snelheid vandaan komt.
4. Sla op, bouw met **Ctrl+Shift+B** en controleer het buildlog. Start de gekozen speeltest met **F5**. Controleer de rechten voordat je doorgaat. Sta stil, ren en stop. De snelheid hoort mee te stijgen en te dalen.

**Blijft de meter leeg?** Controleer of je de speler kunt besturen. Kijk daarna of de drie rechten in `manifest.json` staan en zijn goedgekeurd voor de test. [Lees hoe je rechten en spelresultaten controleert](./Runtime.nl.md).

## Wijzig een HUD-bericht in C++

1. Kies **Ctrl+N → C++-mod → Eerste bericht**. Studio opent `src/message.cpp`. Vervang de regel met `return` in `show_message()` door deze regel.

```cpp
return sly::hud::message("Mijn eerste mod");
```

2. Sla op en bouw de mod. Open `src/main.cpp` en zoek de aanroep van `show_message()` in `sly_mod_init()`. Zo verschijnt je tekst bij het starten van de mod.
3. Start met **F5**. Zoek **Mijn eerste mod** in het gekozen level. Kies vrij rondlopen in Venetië als je de intro wilt overslaan.

**Gelukt maar geen bericht?** Zoek `sly_hud_set_message` op in **Game API**. Controleer `hud.write` en beperk de tekst tot 48 afdrukbare ASCII-bytes. Gebruik bij een conflict met een andere mod de test met alleen je eigen mod.

Liever een formulier? Kies **HUD-bericht maken** in **Gameplay en HUD** en test het gekozen level. [Bekijk hoe Lua-hooks werken](./Scripts.nl.md).

## Je werkruimte indelen

- Kies **Beeld → Vensterindelingen** of klik op het paneelicoon naast **Vergroot editor**. Kies **Level**, **Modellen**, **Materialen**, **Code**, **Omgeving**, **Spelscène** of **Foutopsporing**. SlyForge opent de bijbehorende editor en past de paneelgroottes aan. Bij foutopsporing krijgt de uitvoer meer ruimte.
- Versleep de rand van een paneel. SlyForge onthoudt de maten per indeling. **Standaardmaten herstellen** zet de maten terug. **Oorspronkelijke indeling** zet de gekozen indeling voor dit scherm uit. Klap **Materiaal en UV** op een klein scherm open wanneer je die gereedschappen nodig hebt.
- Zoek bij **Levels** op code of nummer. Selecteer een regel en druk op **Enter** voor de 3D-editor. **Ctrl+F** gaat naar het zoekveld. In een geladen level opent die toets de objectlijst.
- Met **Instellingen → Sneltoetsen** wijzig je 14 opdrachten. Klik op een toetsvak en druk de nieuwe combinatie in. Los eventuele conflicten op en klik op **Toepassen**. Deze uitleg gebruikt de standaardtoetsen. Model Builder, de 3D-leveleditor en de debugger houden hun lokale besturing.
- Bewerk je ook in VS Code, sla daar dan eerst op. Bij een melding over externe wijzigingen kun je je lokale werk als kopie bewaren of de versie op schijf heropenen. Controleer de waarschuwing voor je iets verwerpt.

## Bekijk de game tijdens het bewerken

- Met het pijltje naast **Test mod (F5)** kies je tussen **Venetië · vrij rondlopen** en **Normale levelstart**. Druk daarna op **F5**. Levelwijzigingen, Splice en RC-tests behouden hun eigen level.
- Klik tijdens het spelen op **Live game** om het spelvenster in SlyForge te zien. Klik op het beeld om terug te keren naar de game. Sluit je het voorbeeld, dan blijft de game draaien. Het **Offlinevoorbeeld** toont je lokale project.
- Wil je een C++-mod inspecteren? Kies **Debug → Start test met inspectie** en geef lokale toegang. Open **Live game**. Klik op **Speler** voor de huidige speler of op **Object kiezen** voor een nieuwe lijst. Kies binnen tien seconden een rij. Je kunt vooraf filteren op OID of CID. Herhaal voor een nieuwe opname.
- De lijst en de posities horen bij het vermelde framenummer. De game loopt door. Een gewone **F5**-test deelt geen inspectiegegevens.

Bij minimaliseren of verlies van het livebeeld wist SlyForge de lijst en annuleert het de actieve objectkeuze. Herstel het venster en klik opnieuw op **Speler** of **Object kiezen** voor een nieuw frame.

### Probeer een andere beeldhoek

1. Kies **Debug → Start test met camerapreview** en geef voor deze test toegang tot de camera.
2. Open **Live game**. Kies bij **Beeldhoek** een waarde tussen 20° en 110° en klik op **Preview 8 s**. Een lagere waarde zoomt in.
3. Klik op **Herstel** om eerder terug te keren. Ook na het aftellen of bij verlies van het livebeeld herstelt de game de oorspronkelijke hoek. Kies na het opnieuw verbinden **Speler** om de actuele gegevens te lezen.

Deze tijdelijke weergave laat je modinstellingen intact. Bij gewoon spelen en bij inspectie zonder cameratoegang blijft de schuifregelaar verborgen.

## Pas een bestaand level aan

1. Kies **Start → Level bewerken** en open `v_ext` voor Venetië. Selecteer een object en druk op **F** om het in beeld te brengen.
2. Druk op **W** om te verplaatsen, **E** om te draaien of **R** om te schalen. Druk op **Ctrl+S** en sla het project op.
3. Open dat level opnieuw en controleer het object. Druk vanuit het levelproject op **F5** om het resultaat in de game te bekijken.

[Plaats objecten, wijzig de stroming of bekijk originele scripts](./Worlds.nl.md). Je **Projectscène** bevat de modellen die je zelf plaatst. Een bestaand level pas je aan in de leveleditor.

## Bouw een model of bewerk een personage

- Via **Start → Model bouwen** bewerk je onderdelen. Wil je oefenen op een bestaand object? Kies **Project → Modvoorbeelden → Werkplaats aan de kade**, selecteer de deur in **Projectscène** en kies **Model bewerken…**.
- **Assets → Personages** toont de spelrecords. Een statische 3D-preview toont één houding. Open voor animatiebewerking een model met een skelet en clips.
- [Bekijk een GLB, plaats een voertuig of vervang een spelmodel](./Models.nl.md). [Bewerk een materiaal of vervang een textuur](./Shaders.nl.md).

## Pas de Jetpack of Canal Coupe aan

Open **Project → Spelvoorbeelden → C++-mods** voor de vlieg- of rijlogica. Deze kopie behoudt de oorspronkelijke mod-ID. Wil je met een eigen ID en zonder invoerpakket starten? Kies **Project → Modvoorbeelden** en filter op **Zelfstandig · PAL + USA**. [Open de C++-handleiding](./Wasm.nl.md).

Voor instellingen zoals brandstof en stijgkracht kies je **Project → Modvoorbeelden → Outback Survey Jetpack**. [Pas de HUD, geluiden en vertalingen aan](./Gadgets.nl.md).

## Opslaan, testen en delen

- **Later bewerken** — Bewaar met **Ctrl+S**. Open de `.slyn` opnieuw met **Ctrl+O**. Bewaar bij C++ de volledige projectmap met `slyforge.project.json`, `src` en `include`.
- **C++-mod spelen** — Met **Bouwen** maak je een `.sly3mod` in `dist`. Via **Pakket** kun je die installeren of kopiëren. [Controleer rechten en afhankelijkheden](./Wasm.nl.md).
- **Level-, texture- of Lua-mod spelen** — Kies **Exporteer mod**. Test levelwijzigingen met dezelfde editie en originele spelbestanden.
- **Project delen** — Ook een projectarchief kan eindigen op `.sly3mod`. In `mod.json` staat `slymod` voor een SDK-archief of `safehouse-mod` voor een speelbaar pakket. Een los model of script blijft in de editor tot je het aan de game koppelt.

## Herstel je werk

Kies na een onderbreking **Herstellen** om je wijzigingen te bekijken. Druk op **Ctrl+S** als je ze wilt opslaan. Met **Later** blijft de herstelkopie beschikbaar via **Bestand → Herstellen → Niet-opgeslagen project**. Je vindt er ook de concepten van de modelbouwer.

- Na een korte pauze maakt SlyForge een herstelkopie. Het tijdstip in de statusbalk geeft de laatste voltooide kopie aan. Je laatste toetsaanslagen kunnen ontbreken.
- Is het origineel in een ander venster gewijzigd, kies dan **Kopie opslaan**. Kies een bovenliggende map. Open de kopie via **Recente projecten** en vergelijk ze met het origineel. Bij een C++-mod bevat de kopie de bewerkbare bronbestanden en een eigen project-ID.
- Wanneer je een ouder project voor het eerst opslaat, vraagt SlyForge toestemming om de projectgegevens bij te werken. Bewaar het bestand `.slyn.pre-v2-….bak`. Om terug te keren, kopieer je het naar een aparte map en geef je de kopie de oorspronkelijke `.slyn`-naam. Kopieer bij C++ eerst de volledige projectmap met `slyforge.project.json`. Bewaar ook je eigen reservekopie van de losse bestanden. Die krijgen bij het openen voorrang.

## Zoek een functie of gereedschap

Druk op **Ctrl+K** voor gereedschap, **F1** voor de [API-referentie](./API.nl.md) of **Ctrl+F1** om hier terug te keren. Gebruik in de handleiding **Ctrl+F** om te zoeken. Kies boven de tekst een sectie of gebruik **Enter** en **Shift+Enter** in het zoekveld. Wis het filter daar met **Esc**. Kies **Kopieer code** bij het gewenste voorbeeld.
