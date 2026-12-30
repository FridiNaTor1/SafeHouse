# Bouw een mod in C of C++

SlyForge compileert de C- en C++-bestanden in je modmap naar WebAssembly. Een geschikte SafeHouse-runtime laadt `binaries/main.wasm` uit je `.sly3mod`. De runtime stelt specifieke functies beschikbaar en controleert de aangevraagde rechten in `manifest.json`.

## Van een codewijziging naar een release

- **Code**. Open een C++-bestand. Zet de cursor op een onbekende SDK-naam en druk op **Ctrl+.** voor een voorstel voor de spelling of een ontbrekende include. Controleer het voorbeeld en herstel met **Ctrl+Z**. **F12** opent een definitie. SDK-headers zijn alleen-lezen.
- **Events**. Kies in **Projectoverzicht** bij een ondersteund startbestand **Events koppelen**. Kies een functie en controleer de C++-code en vereiste rechten. Voeg in de functie je eigen logica toe en bouw de mod. De beschikbare gebeurtenissen hangen af van het type mod.
- **Live ontwikkelen**. Start een losse testwereld en laat het spel doorlopen. Sla de wijziging op en controleer de build, rechten en controlecode voor je die verstuurt. Ook bij automatisch volgen van bestanden keur je elke wijziging zelf goed. Controleer na de wissel het framenummer.
- **Releasebeheer**. Controleer de mod-ID, versie en afhankelijkheden. Vul de wijzigingen in en kies een nieuwe uitvoermap. Controleer het pakket en de SHA-256-controlecode. Deel het gecontroleerde pakket zelf. Eerdere releases blijven behouden.

### Een privébestand vervangen tijdens de test

Registreer het bestand vooraf en vraag `assets.read` aan. Met een geschikte Windows-runtime kun je nieuwe inhoud goedkeuren voor een bestaande PNG, GLB of WAV onder `files/assets/mod/`. Hou naam en type gelijk. Zoek het bestand opnieuw op en laad het in de nieuwe module, ook na een codewijziging. Start een nieuwe test als de bestandslijst verandert of als je een geregistreerd voertuig- of gadgetmodel wijzigt. Gebruik een aparte speeltest voor afhankelijkheden, services en levelwijzigingen.

## Begin met C of C++

- **Project → Nieuwe C++-mod** en **Ctrl+N → C++-mod** openen dezelfde keuze. Met **Lege C++-mod** krijg je de SDK en lege functies in `src/main.cpp`. Kies **Eerste bericht** voor de oefening met `src/message.cpp` en `include/message.hpp`.
- **Ctrl+N → Alle sjablonen → Code en HUD** biedt ook **C · WebAssembly**. Dit voorbeeld toont **C guest online** vanuit `src/main.c`. **C++ · WebAssembly** bevat het bericht, twee bronbestanden en een header. In een gemengd project opent de editor eerst `src/main.cpp`.
- **Project → Modvoorbeelden** bevat bewerkbare projecten met een eigen naam, auteur en mod-ID. Kies bij de bron **Zelfstandig · PAL + USA** om zonder bestaand pakket te beginnen.

Je kunt zonder speldata bewerken en bouwen. Kies voor een speeltest je geïnstalleerde editie via **Start → Gamegegevens**. Controleer het buildlog na **Ctrl+Shift+B** en test met **F5**.

Een nieuwe C- of C++-mod levert standaard **één .sly3mod voor PAL en USA**. F5 gebruikt één geïnstalleerde editie. Test hetzelfde pakket op beide edities voordat je het deelt. Open je een bestaand project of importeer je een voorbeeld, dan behoudt het zijn oorspronkelijke edities. Bij bewerkte originele levelbestanden geldt alleen de editie van dat level.

Controleer spel-ID’s per editie. In Lua geeft `context.region` de waarde `Europe` of `USA`. In C++ kan een mod met een actieve atlaskaart de editie opvragen met `sly::atlas::edition(map, edition)`. Gebruik pas een bijbehorende ID na `SLY_OK` en een bekende waarde (`Edition::Europe` of `Edition::Usa`). Sla de bewerking over bij een onbekende editie. Deze functie vereist een geldige kaart. Een los gadgetvoorbeeld leest de ID uit de catalogus van de gekozen editie.

Start PowerShell in de SDK-map en kies een nieuwe doelmap.

```powershell
$project = Join-Path $HOME 'MijnEersteCMod\Voorbeeld.slyn'
.\SlyForge.Cli.exe new c $project
.\SlyForge.Cli.exe build $project
```

Gebruik in C de functies uit `sly/sdk.h`. Voor de gegenereerde modelheaders heb je het C++-sjabloon nodig. Rust vereist voorlopig een losse compiler en het juiste doelplatform. De gewone projectbouwer verwerkt C en C++.

## Controleer de compiler en inspecteer je build

**Instellingen → C++-gereedschap controleren…** bouwt een tijdelijk voorbeeld in C en C++. De controle verifieert de tools, koppelt WebAssembly en controleert het pakket. Je kunt in de SDK-map ook `.\SlyForge.Cli.exe doctor` uitvoeren. Hiervoor heb je geen speldata nodig.

**Build → Bouw en inspecteer WASM…** toont imports, exports en geheugenlimieten. Vergelijk de bestandshashes in `build/build-report.json`. De stackgrootte is een instelling van de linker. Het rapport meet geen live geheugengebruik. Gebruik headers uit je project of de SDK. Bouw alleen broncode die je vertrouwt.

## Maak een zichtbare wijziging

1. Kies **Ctrl+N → C++-mod → Eerste bericht**. Geef het project een naam en kies een bovenliggende map. Studio opent `src/message.cpp`. Ontbreekt dit bestand? De standaardkeuze **Lege C++-mod** bevat alleen `src/main.cpp`. Gebruik voor deze oefening **Eerste bericht** in een nieuwe map.
2. Vervang het volledige bestand door dit voorbeeld. De tekst mag maximaal 48 afdrukbare ASCII-tekens bevatten.

```cpp
#include <sly/sdk.h>
#include "message.hpp"

int show_message() {
    return sly::hud::message("Haventest");
}
```

3. Laat `src/main.cpp` en `include/message.hpp` staan. De header declareert `show_message()`. De runtime roept `sly_mod_init()` aan in `main.cpp`. Die functie controleert de API-versie en roept je functie aan.
4. Druk op **Ctrl+Shift+B** om op te slaan, te compileren en te controleren. Bekijk het **Buildlog**. Druk na een geslaagde build op **F5**. Je ziet **Haventest** op straat in Venetië. Kies **Testwereld** voor de oefenvloer. Wil je de intro behouden, schakel dan **Build → Vrij rondlopen in Venetië (F5)** uit.
5. Sluit de test en kies **Debug → Start test met inspectie** voor livegegevens. Lees op het tabblad **Testwereld** de positie van de speler. Beweeg het personage, vernieuw en vergelijk de coördinaten. Bij gewoon F5 blijft inspectie uit.

## C++ lezen en fouten verbeteren

Klap **SDK-headers → Basis en debug** open voor de publieke headers, zoals `sdk.h`. Die kun je alleen lezen. Plaats eigen headers in `include/` en eigen code in `src/`. Rechtsklik op een include of symbool voor **Header openen** of **Ga naar definitie**. **F12** of **Ctrl+klik** werkt ook. **Alt+Links** brengt je terug naar je vorige cursorpositie.

Met **Ctrl+Spatie** krijg je suggesties. **Ctrl+]** springt naar het bijbehorende haakje. Kijk onder **Fouten** voor meldingen over het huidige document. Met **F8** en **Shift+F8** ga je naar de volgende of vorige melding. Bekijk een voorgestelde correctie met **Ctrl+.** of gebruik **Herstel**. **Ctrl+Z** maakt de wijziging ongedaan. De taalserver controleert wat je typt. Bouw met **Ctrl+Shift+B** om alle bestanden en de koppeling ertussen te controleren.

## Modelonderdelen gebruiken in C++

1. Open een C++-mod en kies **Project → C++-modelheader genereren…**. Kies een model uit je project of een GLB op schijf. Controleer de aantallen en de voorbeeldnaam.
2. Vul `body` in als naam en laat **Voeg de #include toe aan src/main.cpp** aan staan. Bewaar het project. SlyForge opent `include/model_body.hpp`.
3. Typ in `src/main.cpp` de tekst `model_body::` en druk op **Ctrl+Spatie**. Zoek naar `node_`, `attachment_`, `joint_`, `mesh_`, `skin_` en `clip_`. Je ziet alleen onderdelen die het model bevat.

Bij de Canal Coupe kun je zo de X-afstand tussen de bestuurdersstoel en het scharnier berekenen.

```cpp
constexpr auto seat = model_body::attachment_driver_seat.node.model_pivot;
constexpr auto hinge = model_body::attachment_left_door_hinge.node.model_pivot;
constexpr float offset_x = hinge.x - seat.x;
```

`pivot` is relatief aan het bovenliggende onderdeel. `model_pivot` houdt ook rekening met de bovenliggende transformaties. Beide geven de rustpositie in glTF-coördinaten. Het `slot` van een gewricht hoort bij een skin. Een knooppuntnummer geldt binnen deze GLB. Voor laden, afspelen en bewegen in de game is ondersteuning in de runtime nodig. Bij een externe GLB leest SlyForge alleen de modelgegevens. Bewaar het model zo nodig bij je project en genereer de header opnieuw wanneer je het wijzigt. Zet eigen logica in een apart bestand. SlyForge weigert een handmatig gewijzigde header te overschrijven.

## Een onderdeel in de game bewegen

Gebruik een voertuig of uitrusting met `Register` en de nieuwe runtime. Kijk bij **Game API → Bibliotheken → pose.h**. Dit voorbeeld kantelt de achterklep van de Canal Coupe. Maak eerst een kopie van je project.

Maak een losse kopie met `SlyForge.Cli.exe copy coupe.slyn ../MijnTest/MijnTest.slyn`. Kies een nieuwe map. De kopie krijgt een eigen herstelgeschiedenis en behoudt dezelfde mod-ID. Activeer maar een variant tegelijk.

1. Genereer `model_body.hpp` uit de GLB van de auto. Via de CLI gebruik je `SlyForge.Cli.exe model-header coupe.slyn files/assets/models/vehicles/body.glb body --include`. Laat het GLB-pad en de argumenten erna weg om de beschikbare modellen te zien.
2. Zet `#include <sly/pose.h>` na `#include "behavior.h"`. Voeg in de bestaande `Register`-tak na de gewone toewijzing `if (supportsParts(in)) out.action |= DefineParts;` toe. Voor uitrusting gebruik je `out.actions`.
3. Zet deze twee blokken in `sly_mod_update` direct na het succesvol inlezen van het frame. Laat de bestaande besturing eronder staan.

```cpp
constexpr auto& deck = model_body::node_rear_deck;
if (in.header.phase == ModelLayout) {
    PartLayout layout{in.header};
    if (!layout.add(deck.index)) return;
    if (sly_mod_submit_frame(&layout, sizeof layout) != SLY_OK) return;
    return;
}
if (in.header.phase == ModelPose) {
    PoseResult pose{in.header};
    if (!pose.add(deck.index, {0.f, .8f, -1.02f}, {1.f, 0.f, 0.f}, 30.f)) return;
    if (sly_mod_submit_frame(&pose, sizeof pose) != SLY_OK) return;
    return;
}
```

4. Druk op **F5**, plaats het voertuig en controleer de achterklep. Vervang `30.f` door een veranderende hoek. Met `pose.move(deck.index, {0.f, .12f, 0.f})` in plaats van `pose.add` til je het onderdeel 12 cm op in modelruimte.

Kies maximaal 32 unieke, zichtbare meshknopen van je eigen model. Meerdere delen kunnen hetzelfde scharnier gebruiken. Afstanden zijn in meter met Y omhoog. De rotatie komt vóór de verplaatsing. Elke stap begint bij de gewone pose. Laat een onderdeel weg om de afwijking te wissen. Start de test opnieuw na het wijzigen van de lijst. Alleen het beeld verandert. Botsingen, interactiepunten en gewichten van het skelet blijven gelijk.

## Een HUD ontwerpen en C++ koppelen

1. Kies **Ctrl+N → Spelmenu en HUD** of **Ctrl+N → Alle sjablonen → Code en HUD → HUD-ontwerper · C++**. Kies een nieuwe projectmap. Met **HUD-ontwerper** in de scriptwerkbalk keer je terug naar het ontwerp.
2. Selecteer **Energy** op het canvas of in de lagenlijst. Sleep het onderdeel of gebruik de handgrepen en de velden in de inspector. Met **Ctrl+D** dupliceer je, met **Del** verwijder je. **Ctrl+Z** maakt een wijziging ongedaan en **Ctrl+Y** voert ze opnieuw uit.
3. Voeg een knop toe. Kies **Volgende** als actie. Rechtsklik op de knop en kies **C++-functie toevoegen · Volgende**. SlyForge bewaart je project en opent de functie in `src/hud_events.cpp`. Bij de ID `button1` heet ze `on_button1`.
4. Druk op **F5** en keur de mod goed voor je test. Als je vrij kunt bewegen, houd je **L3** ingedrukt en tik je op **L1**. Op pc gebruik je de twee toetsen die je in beeld ziet. Een nieuwe functie laat het menu open. Vervang `(void)event;` door `event.close = true;` in de nieuwe functie en test opnieuw. **Volgende** (doorgaans R1) sluit nu het menu. **Terug** sluit het altijd. Bestaande functies houden hun gedrag.

De actie bepaalt welke invoer de functie uitvoert. Het knopsymbool toont de ingestelde toets of controllerknop. Je kunt er in de game niet met de muis op klikken. De linkerstick is alleen een aanduiding. Bij meerdere koppelingen aan dezelfde actie lopen de functies in tekenvolgorde en delen ze de sluitvlag. Wijzigingen in `event.item` gelden één beeld. Bewaar blijvende waarden in je eigen C++.

**Actie loskoppelen** behoudt je functie. Koppel dezelfde ID opnieuw om ze te hergebruiken. Voor een passieve HUD koppel je alle acties los en schakel je de interactieve modus uit. Zo vraagt de mod geen menu-invoer meer. Je kunt `src/main.cpp` en `src/hud_events.cpp` buiten de SDK blijven bewerken. De ontwerper bewaart de indeling in `include/hud_design.hpp` en weigert handmatige wijzigingen daarin te overschrijven. Zelfgeschreven menu’s zoals Pulse Workshop blijven in de code-editor.

Het canvas is 640 × 448 en bevat maximaal 32 onderdelen. Per label kun je 1–47 afdrukbare ASCII-tekens gebruiken, behalve `&`. Knopsymbolen zijn 36 × 20. Controleer de tekstbreedte en de knopweergave ook in de game.

## Maak een menu met Pulse Workshop

1. Kies **Project → Modvoorbeelden → Pulse Workshop** en vul een naam, mod-ID en menutitel in. Je kunt ook **Ctrl+N → Alle sjablonen → Code en HUD → Interactief menu · C++** gebruiken. Beide routes maken een bewerkbaar PAL- en USA-project.
2. Wijzig in `src/main.cpp` de titel (`Title`), kleur (`Aqua`) of positie (`Left`, `Top`). Druk op **F5** of kies **Testwereld**. Controleer de rechten en geef toestemming voor deze test. Met een geschikte runtime hoef je SafeHouse zelf niet opnieuw te bouwen.
3. Houd tijdens het vrij rondlopen **L3** ingedrukt en tik op **L1**. Op het toetsenbord volg je de twee toetsen op het paneel. Ze volgen je SafeHouse-instellingen. Kies met **omhoog/omlaag** een rij voor kleur, tempo of formaat. Bekijk de opties met **links/rechts** of **L1/R1**. **Bevestigen** bewaart je keuze voor deze sessie. **Terug** annuleert.

Je kunt hetzelfde project maken in PowerShell. Voer dit uit vanuit de SDK-map. De map `Pulse` moet nog vrij zijn.

```powershell
$project = "$HOME\Pulse\Pulse.slyn"
.\SlyForge.Cli.exe sample ui-workshop $project
if ($LASTEXITCODE -eq 0) { .\SlyForge.Cli.exe build $project }
```

Open de `.slyn` om verder te werken. Wil je het pakket spelen? Controleer de `.sly3mod` uit `dist` via **Project → Modbibliotheek**. Kies **Installeren → Toestaan en activeren → Test actieve mods**.

## Teken zonder de besturing te blokkeren

Open **Build → Rechten en mods**. Voor een passieve HUD volstaat `ui.draw` om te tekenen. Voor menubesturing heb je ook `ui.input` nodig. Pulse Workshop vraagt `runtime.basic`, `hud.write`, `ui.draw` en `ui.input` aan. Controleer die lijst in `manifest.json`.

Je mod bepaalt de indeling, instellingen en acties. Lees in `sly_mod_update` de toegewezen menuacties met `ui::input` en verstuur één tekenvlak met `ui::submit`. Er passen **32 elementen** op **640 × 448**. De runtime tekent de elementen, regelt de focus en geeft alleen toegewezen acties door.

Meerdere mods kunnen tegelijk hun eigen tekenvlak tonen. Per regio mag één mod het gedeelde tekstbericht gebruiken, ook als hij het alleen wist. Gebruik voor een zelfstandig paneel `ui::submit` en verwijder alle aanroepen van `sly::hud::message` en `sly::hud::clear`. Sluit een menu met **Terug** en gebruik opnieuw **L3 + L1** voor het volgende beschikbare menu.

## Code aanpassen tijdens het spelen

1. Open een zelfstandige C++-mod en kies **Live test**. Controleer de mod, regio, rechten en hash. Start de test en laat de Testwereld draaien zonder te pauzeren.
2. Pas in **Scripts** een regel C++ aan. Wijzig bijvoorbeeld **ExtraDegrees** in het cameravoorbeeld. Klik in dezelfde werkbalk op **Herladen**. Controleer de nieuwe build en kies **Code herladen**.
3. In het **Buildlog** zie je na bevestiging het procesnummer en het frame. Ga terug naar de game en ren opnieuw om de beeldhoek te vergelijken.

De nieuwe module begint met nieuwe variabelen. Bij een bouwfout, annulering of geweigerde initialisatie blijft de vorige versie actief. Ontbreekt de bevestiging, sluit dan de test en start opnieuw. Start opnieuw na aanpassingen in het manifest, de registratie of assets buiten de goedgekeurde privébestanden. Gebruik **F5** voor mods die andere mods gebruiken of zelf services aanbieden. Je geïnstalleerde mods blijven ongewijzigd.

## Volg wat er in de game gebeurt

Start een **Live test** en open onderaan **Gebeurtenissen**. Zoek op de mod-ID of `reload.applied` om te zien in welk frame je wijziging actief werd. Bij `reload.rejected` vind je meer uitleg in het buildlog. Als een mod door een fout tijdens het spelen stopt, verschijnt `mod.failed`. Als je de lijst wist, blijft de leespositie behouden.

De game onthoudt 64 meldingen. Zie je bij terugkeer dat er meldingen ontbreken, herhaal dan de actie met dit tabblad open. Een gewone test met F5 start zonder deze monitor.

## Zoek functies en controleer rechten

**Ctrl+Spatie** toont suggesties in de C++-editor. Bekijk ondersteunde functies in **Game API**. Het startproject gebruikt `runtime.basic` en `hud.write`. Open `manifest.json` en kies **Rechten en mods** om toegang en afhankelijkheden te controleren. Geeft een functie `SLY_E_DENIED` terug? Controleer eerst de aangevraagde en goedgekeurde rechten.

**Instellingen → Platform Developer** dient om SafeHouse zelf te bouwen. Een C++-bestand in de map `native/` van een ouder project blijft projectbron. Gebruik het C++-sjabloon en de bijbehorende SDK-headers voor een WebAssembly-mod.

## Kies de juiste header

**Game API → Bibliotheken** toont de headers voor je project. De SDK-headers staan in `GuestSDK/include/sly`.

- `sdk.h` bevat callbacks, wereld- en camerafuncties en aanroepen tussen mods. Met `ui.h` teken je een eigen HUD en lees je menuacties.
- `behavior.h` bepaalt hoe vaardigheden en voertuigen updates krijgen. Met `motion.h` stel je camera's en scharnieren in. `panel.h` tekent een statuspaneel. `style.h` bepaalt het icoon en het spoor van een vaardigheid.
- Staat `frames.h` in Bibliotheken? Voeg dan `#include <sly/frames.h>` toe na `behavior.h`. Vervang de bestaande aanroepen door `readFrame(in)` en `submitFrame(out)` uit `slyforge::behavior`. Lees één keer per update, controleer de fase en stuur één passend antwoord met de oorspronkelijke header. Controleer of beide functies `SLY_OK` teruggeven.
- `vehicle.h` regelt plaatsing, in- en uitstappen en gedrag in water. `menu.h` bepaalt de voertuigacties. Met `garage.h` geef je voertuigkaarten een categorie, naam en icoon.

Open het voertuigmenu met **L3 + R3**. Wijzig voor de Coupe `garage::car` in `src/main.cpp` om de kaart aan te passen. De runtime verzamelt de kaarten van actieve voertuigen met `ui.menu`. Een vliegtuigicoon wijzigt alleen de kaart. Vliegen vereist aparte logica. Voor gegevensuitwisseling met een andere mod leg je een afhankelijkheid vast en roep je een service aan zoals bij het Dashboard hieronder.

## Wijzig een regel van de Jetpack of Canal Coupe

1. Kies **Project → Modvoorbeelden** en filter op **Import uit .sly3mod**. Kies **Survey Jetpack · C++** of **Canal Coupe · C++**. Selecteer het bijbehorende originele voorbeeldpakket in formaat v1 of v3. Studio levert de C++-bron en neemt de ondersteunde edities over. Kies een eigen naam en controleer je mod-ID. Open een bestaand bronproject via **Ctrl+O** en zijn `.slyn`.
2. Zoek in `src/main.cpp` naar `canFly` voor de Jetpack of `motion.openSeconds` voor de Coupe. Verander bijvoorbeeld de tijd voor het openen van de deur van `.85f` naar `1.2f`.
3. Bouw en druk op **F5**. Open bij de Coupe het voertuigmenu terwijl je vrij rondloopt, plaats de auto en stap in bij het bestuurdersportier. Vergelijk de openingsduur met het origineel. De game verwerkt nog steeds botsingen en tekent het voertuig.

## Verbind de Jetpack met het Dashboard

1. Kies **Project → Modvoorbeelden → Jetpack en dashboard · C++**. Selecteer het originele Survey Jetpack-pakket en kies een bovenliggende map voor beide projecten.
2. Bouw eerst de **Jetpack**. Installeer deze via **Pakket** in de modbibliotheek, controleer de rechten en activeer de mod.
3. Open `Dashboard/Dashboard.slyn`. Het manifest vermeldt de afhankelijkheid van de Jetpack en `services.call.outback-survey-jetpack`. De Jetpack vraagt `services.provide` aan.
4. Kies in Dashboard **Testwereld**. Vlieg met de Jetpack om de brandstofmeter te controleren. In `src/main.cpp` vraagt `sly::call` methode 1 van de Jetpack op. De aanroep verstuurt één geheel getal en ontvangt één geheel getal. Controleer de status vóór je het resultaat gebruikt.

## Probeer een camera-effect

1. Kies **Project → Modvoorbeelden → Dynamische beeldhoek**. Geef je mod een eigen naam en ID. Kies het aantal extra graden en maak het project in een nieuwe map. Dit voorbeeld werkt met PAL en USA en vereist geen pakket.
2. Open **src/main.cpp**. Met **ExtraDegrees** bepaal je hoeveel breder het beeld wordt tijdens het lopen. Druk op **F5**, ren en stop. De beeldhoek keert terug naar normaal.
3. Bekijk de vier extra rechten in **Rechten en mods**. Met **player.read** en **entity.read** meet je beweging. Met **camera.read** lees je de beginhoek. Met **camera.write** kan één mod de camera besturen. Een bezette camera geeft **SLY_E_CONFLICT** terug. Geef de camera vrij zodra het effect stopt.
4. Wil je een beeldhoek proberen zonder code te wijzigen? Sluit de test en kies **Debug → Start test met camerapreview**. Sta stil, kies 20–110° in **Testwereld** en klik op **Preview 8 s**. Met **Herstel** stop je eerder. Een andere mod kan de camera al gebruiken. De framegegevens tonen de laatste opname.

Voor een vaste camera gebruik je **sly::camera::setView** met een positie in centimeter, de kijkrichting, de bovenkant en een verticale hoek in graden. Geef de camera vrij om de speler weer te volgen. Deze preview werkt in het hoofdbeeld voor één speler.

## Deel de juiste bestanden

Met **Pakket** maak je de speelbare `.sly3mod`. Installeer die via **Project → Modbibliotheek** in een geschikte SDK-versie. Deel met een andere auteur de volledige map met `slyforge.project.json`, `manifest.json`, `src`, `include`, eventuele assets en de bijbehorende `.slyn`. Open die `.slyn` om verder te werken. Ontbreken de projectmarkering of bronbestanden? Herstel dan vóór de volgende build de volledige map.

[Terug naar Aan de slag](./SDK.nl.md) · [Lua, JSON en Splice opzoeken](./API.nl.md)
