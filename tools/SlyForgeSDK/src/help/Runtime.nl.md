# C++-functies en rechten

Gebruik **Game API** om een functie te vinden. Zoek op een taak, een naam uit C++ of een recht. **Deze mod** toont de functies die passen bij je huidige manifest. **Alle talen** bevat ook functies waarvoor je nog rechten moet kiezen.

## De huidige toets of knop in de HUD tonen

Kies een knop bij **Events koppelen** of selecteer tekst in een label van de **HUD Designer** en voeg een knop in. Typ in een C++-tekst `%{input:` om de lijst te openen. Bevestig met Enter of Tab. Dit werkt in HUD-meldingen en op het tekenvlak.

```cpp
sly::hud::message("Druk op %{input:Cross} om door te gaan");
```

De game bepaalt tijdens het tekenen het pictogram of de toetsnaam op basis van het actieve apparaat, de ingestelde knoppen en de gekozen pictogramstijl. Een druk op de knop uitlezen vereist `input.read`. Een melding tonen gebruikt `hud.write` en een label op het tekenvlak gebruikt `ui.draw`. In het logboek blijft de knopnaam leesbare tekst. Een oudere gameversie kan de ruwe code tonen. De volledige code telt mee voor de limiet van 48 bytes per melding of 47 bytes per label.

Gebruik de juiste hoofdletters voor `Cross`, `Circle`, `Square`, `Triangle`, `L1`, `R1`, `L2`, `R2`, `L3`, `R3`, `Up`, `Right`, `Down`, `Left`, `Start` en `Select`. Onbekende namen blijven staan. Gebruik `%%{input:Cross}` om de code zelf te tonen.

## Begin met een werkend project

Open **Spelvoorbeelden → C++-mods** en kies Canal Coupe, Canal Taxi of Survey Jetpack. Studio maakt een bewerkbare kopie voor je spelregio. Geef je eigen uitgave een eigen mod-ID. Met hetzelfde ID kan je pakket als update van de voorbeeldmod worden behandeld.

## Werken met de projectverkenner

- Met **Ctrl+;** zoek je op naam of pad. Typ **@sly_mod_update** om naar de updatefunctie te springen. Zoek met **@turnSeconds** naar de stuurinstelling in Canal Coupe. Rechtsklik op een bestand en kies **Zoek symbool in dit bestand** om alleen daar te zoeken. Kies het codepictogram voor je project of het boek voor de SDK-headers. Druk op **Enter** om een resultaat te openen.
- Kies **+ → Nieuwe C++-klasse**. Vul een naam in. Je ziet vooraf waar de header en het bronbestand komen. Studio maakt beide samen aan. Onderaan het nieuwe bronbestand staat een voorbeeld van de aanroep.
- Rechtsklik op een header om de include in je actieve bronbestand te zetten. Met **Ctrl+Z** maak je dat ongedaan. De twee pijlen onderaan wisselen tussen de bijbehorende header en het bronbestand.
- Rechtsklik op een bestand en kies **Vastmaken**. De punaise bovenaan toont je vastgemaakte bestanden voor dit project.

## Ontbrekende rechten controleren

Bouw met **Ctrl+Shift+B**. Studio herkent specifieke aanroepen zoals de camera uitlezen. Kies **Rechten bekijken** onderaan de projectverkenner of ga naar **Instellingen → Rechten en mods**. Bij een voorstel kies je **Rechten aanvinken**. Controleer de selectie, klik op **Toepassen** en bouw opnieuw. Studio herkent ook bekende opdrachtnummers en serviceaanroepen in de gebouwde WASM. Controleer zelf opdrachten die tijdens het spelen worden gekozen. Een voorstel wijzigt je manifest pas na het toepassen. De speler geeft apart toestemming bij het activeren van het pakket.

## Een level toevoegen

1. Maak een C++-project en open **Rechten en mods → Game API**. Zoek op **level.write**. Voor een portaal heb je ook **physics.write**, **player.write**, **player.read** en **entity.read** nodig.
2. Open **SDK-headers → Wereld en missies → level.h**. Open je eigen **src/main.cpp** en voeg de header bovenaan toe.

```cpp
#include <sly/level.h>
```

3. Zoek in Game API naar **level.enter**. De C++-aanroep heet **sly::level::enter**. Je hebt een geregistreerd level en een geldig startpunt nodig. Controleer het resultaat van de opdracht tijdens een volgende update.
4. In **Samples/sdk/Levels.md** in de Studio-map vind je een volledig voorbeeld met twee zones. Probeer het in de testwereld.

## Waar vind ik de code?

- **commands.h** bevat opdrachten, lokale instellingen, invoer en gebeurtenissen.
- **scene.h**, **animation.h** en **material.h** verbinden objecten, skeletten, clips en materialen.
- **gameplay.h** en **story.h** sturen interacties, AI, taken, dialogen en geluid van je mod.
- **equipment.h** is voor het gadgetmenu van je personage. **garage_control.h** is voor voertuigmods.
- **ui.h** en **document.h** zijn voor eigen menu’s en HUD-elementen.
- Met **F12** ga je naar een definitie. Bewaar eigen headers in de map **include** van je project.

## Testen en delen

De mod vraagt rechten aan in **manifest.json**. De speler keurt die bij het activeren goed. De testwereld gebruikt een eigen profiel. De bewerkbare projecten staan in **Samples**. De opdrachtregel gebruikt **SlyForge.Cli.exe** in de Studio-map. **SDK · IPC** bevat functies voor ontwikkeltools. Voor onderbrekingspunten gebruik je **debug.h** en een aparte testsessie met debugtoegang.
