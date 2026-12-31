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

Kies **Project → Spelvoorbeelden → C++-mods**. Selecteer een beschikbaar voorbeeld, zoals Canal Coupe, Canal Taxi of Survey Jetpack. De bewerkbare kopie behoudt de pakket-ID en de vermelde edities. Een pakket met dezelfde ID kan als update worden behandeld. Voor een aparte mod-ID begin je via **Project → Modvoorbeelden** met de bron **Zelfstandig · PAL + USA**.

## Werken met de projectverkenner

- Met **Ctrl+;** zoek je op naam of pad. Typ **@sly_mod_update** om naar de updatefunctie te springen. Zoek met **@turnSeconds** naar de stuurinstelling in Canal Coupe. Rechtsklik op een bestand en kies **Zoek symbool in dit bestand** om alleen daar te zoeken. Kies het codepictogram voor je project of het boek voor de SDK-headers. Druk op **Enter** om een resultaat te openen.
- Kies **+ → Nieuwe C++-klasse**. Vul een naam in. Je ziet vooraf waar de header en het bronbestand komen. Studio maakt beide samen aan. Onderaan het nieuwe bronbestand staat een voorbeeld van de aanroep.
- Rechtsklik op een header om de include in je actieve bronbestand te zetten. Met **Ctrl+Z** maak je dat ongedaan. De twee pijlen onderaan wisselen tussen de bijbehorende header en het bronbestand.
- Rechtsklik op een bestand en kies **Vastmaken**. De punaise bovenaan toont je vastgemaakte bestanden voor dit project.

## Ontbrekende rechten controleren

Bouw met **Ctrl+Shift+B**. Studio herkent specifieke aanroepen zoals de camera uitlezen. Kies **Rechten bekijken** onderaan de projectverkenner of ga naar **Build → Rechten en mods**. Bij een voorstel kies je **Rechten aanvinken**. Controleer de selectie, klik op **Toepassen** en bouw opnieuw. Studio herkent ook bekende opdrachtnummers en serviceaanroepen in de gebouwde WASM. Controleer zelf opdrachten die tijdens het spelen worden gekozen. Een voorstel wijzigt je manifest pas na het toepassen. De speler geeft apart toestemming bij het activeren van het pakket.

## Een level toevoegen

1. Maak een C++-project en open **Build → Rechten en mods → Game API**. Zoek op **level.write**. Voor een portaal heb je ook **physics.write**, **player.write**, **player.read** en **entity.read** nodig.
2. Open **SDK-headers → Wereld en missies → level.h**. Open je eigen **src/main.cpp** en voeg de header bovenaan toe.

```cpp
#include <sly/level.h>
```

3. Zoek in Game API naar **level.enter**. De C++-aanroep heet **sly::level::enter**. Je hebt een geregistreerd level en een geldig startpunt nodig. Controleer het resultaat van de opdracht tijdens een volgende update.
4. In **Samples/sdk/Levels.md** in de Studio-map vind je een volledig voorbeeld met twee zones. Probeer het in de testwereld.

## Controleer de verplaatsing bij een volgende update

Deze functies horen in een zelfstandig C++-project met HUD en `<sly/level.h>`. Registreer eerst je level met een geldig startpunt 0. Behoud `runtime.basic` en `hud.write` van het startproject naast de vijf rechten voor de verplaatsing. Plaats de functies buiten je callbacks.

```cpp
#include <sly/level.h>

static sly::command::Ticket travel{};
static bool waiting = false;

int enterFirstSpawn(sly::level::Handle level) {
    if (waiting) return SLY_E_NOT_READY;
    int rc = sly::level::enter(level, 0, travel);
    waiting = (rc == SLY_OK);
    return rc;
}

void checkArrival() {
    if (!waiting) return;
    int status{};
    int rc = sly::command::getResult(travel, status);
    if (rc == SLY_E_NOT_READY) return;
    waiting = false;
    if (rc == SLY_OK && status == SLY_OK)
        sly::hud::message("Arrived");
    else
        sly::hud::message("Travel failed");
}
```

Roep `enterFirstSpawn(level)` één keer aan als de speler wil vertrekken. `SLY_OK` betekent dat de opdracht in de wachtrij staat. Roep `checkArrival()` vanaf de volgende `sly_mod_update` bij elke update aan. Wacht met andere schrijfopdrachten tot je antwoord hebt. Wis de wachtstatus bij het verlaten van de wereld.

**Mislukt de verplaatsing?** Controleer eerst de retourcode van de aanvraag. Bij het opvragen van het resultaat betekent `SLY_E_NOT_READY` dat je even moet wachten. Lees `status` alleen als het opvragen lukte. Begin te voet op een vrije ondergrond en controleer of het startpunt bij het geregistreerde level hoort. De meldingen vereisen ook een vrije HUD-regel.

## Waar vind ik de code?

- **commands.h** bevat opdrachten, lokale instellingen, invoer en gebeurtenissen.
- **scene.h**, **animation.h** en **material.h** verbinden objecten, skeletten, clips en materialen.
- **gameplay.h** en **story.h** sturen interacties, AI, taken, dialogen en geluid van je mod.
- **equipment.h** is voor het gadgetmenu van je personage. **garage_control.h** is voor voertuigmods.
- **ui.h** en **document.h** zijn voor eigen menu’s en HUD-elementen.
- Met **F12** ga je naar een definitie. Bewaar eigen headers in de map **include** van je project.

## Testen en delen

De mod vraagt rechten aan in **manifest.json**. De speler keurt die bij het activeren goed. De testwereld gebruikt een eigen profiel. De bewerkbare projecten staan in **Samples**. De opdrachtregel gebruikt **SlyForge.Cli.exe** in de Studio-map. **SDK · IPC** bevat functies voor ontwikkeltools. Voor onderbrekingspunten gebruik je **debug.h** en een aparte testsessie met debugtoegang.
