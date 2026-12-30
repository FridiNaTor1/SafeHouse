# Scripts, missiegegevens en Splice

## Begin met een werkend script

Open **Scripts** in een nieuw project. Kies **Lua-voorbeeld · Venice Watch** om `scripts/Runtime.lua` toe te voegen met een speelbare wereldhook. Kies **Open origineel Splice-script…** om een projectkopie te maken van een scriptgroep uit het geopende level. Zonder geopend level begin je in Venetië (`v_ext`).

Met **Nieuw leeg script…** kies je zelf het bestandstype. Met **Importeer bron…** kopieer je een bestaand bestand naar je project.

### Maak een in-game HUD-bericht via een formulier

Kies in een lege scriptwerkruimte **HUD-bericht maken…**. Selecteer een speelbaar level en vul maximaal 80 afdrukbare ASCII-tekens in. De SDK schrijft de wereldhook in `scripts/Runtime.lua` en kiest dat level voor Playtest. Druk op **F5** om je bericht te zien. Daarna kun je het project opslaan of de .sly3mod exporteren.

### Importeer Lua-bibliotheken in je project

Rechtsklik op **Scripts** in de projectverkenner en kies **Importeer Lua-bibliotheken…**. De SDK bewaart de modules onder `scripts/lib/` in je .slyn-project. Open `Runtime.lua` en kies **Voeg Lua-bibliotheekaanroep in** om een `require()` voor een geïmporteerde module in te voegen.

Een bibliotheek geeft de functies terug die je hook gebruikt. Bewaar dit voorbeeld als `messages.lua` en importeer het:

```lua
local Messages = {}

function Messages.canal_notice(world)
    if world == "v_canal" then
        return "Canal patrol briefing"
    end
end

return Messages
```

Laad in `Runtime.lua` boven je wereldhook `local Messages = require("messages")`. Geef in de hook `Messages.canal_notice(context.world)` terug. Kies `v_canal` en druk op **F5**. Export bundelt de modules. Bij een fout in een bibliotheek kun je vanuit de SDK naar de oorspronkelijke bronregel springen. Gebruik F5 voor projecten met bibliotheken. F6 kan regel voor regel debuggen in projecten die alleen `Runtime.lua` gebruiken.

## Kies het bestand voor je wijziging

| Bestand | Waar het wordt gebruikt | Wat de SDK controleert |
|---|---|---|
| `scripts/Mission.lua` | SDK-projectbroncode | Lua-syntaxis |
| `scripts/Preload.lua` | SDK-projectbroncode | Lua-syntaxis |
| `data/Mission.json` | SDK-projectgegevens | JSON-syntaxis |
| `scripts/Runtime.lua` | SafeHouse-runtime met Sly 3 Lua API 1 | Lua-syntaxis in de SDK en de wereldhook in Playtest |
| `World/<groep>/Scripts.splice` | De bijbehorende SafeHouse-runtime bij het laden van de originele wereldonderdelen | Open een bewerkbare projectkopie vanuit de wereldgroep. |
| `World/<groep>/Objects.bin` | De bijbehorende gameruntime | Bekijk de originele record-ID’s en klassen via **Werelden → Objecten**. |

De SDK controleert Lua-broncode met de MoonSharp-parser en bewaart de bestanden in het projectarchief. De SafeHouse Lua-runtime leest `Runtime.lua` via het geëxporteerde spelpakket. Het SDK-bestand `Mission.json` bewaart projectgegevens. Een native missie gebruikt binaire missie- en taakrecords, markerverwijzingen en taakkoppelingen, en kan naar Splice-modules verwijzen. Test wijzigingen aan die records in een native SafeHouse-project voor de gekozen editie.

## Met meerdere bestanden werken

Open een projectbestand in **Scripts**. Klik met rechts op een tabblad en kies **Bewerk in extra venster** of druk tijdens het bewerken op **Ctrl+Shift+Enter**. Sleep het extra venster naar een tweede scherm en open een ander bestand in het hoofdvenster. Beide vensters delen de tekst en bewerkingsgeschiedenis van je C++-, Lua- en JSON-projectbestanden. **Ctrl+S** bewaart het project. Bij een projectwissel sluiten de extra vensters. Enginebestanden, referentiecode en Splice blijven in het hoofdvenster.

- **Ctrl+P** zoekt een bronbestand op naam. Met bijvoorbeeld main.cpp:12 spring je naar een regel. Gebruik **Ctrl+G** en typ een nummer om binnen dit bestand te springen.
- **Ctrl+H** zoekt en vervangt tekst in dit bestand. Met **F3** en **Shift+F3** ga je naar het volgende of vorige resultaat. **Aa** houdt rekening met hoofdletters. Met **Alles** vervang je alle resultaten in dit bestand. Eén keer ongedaan maken herstelt de volledige wijziging.
- Klik in de **Symboolbrowser** op een JSON-veld om naar de bijbehorende regel te springen. Zoek op een bovenliggend veld om geneste instellingen terug te vinden.

## Bewerk en controleer SDK-broncode

1. Open een `.slyn`-project en kies **Scripts**. Gebruik de bestandstabbladen of klik op de pijl omlaag naast **Nieuw** om een C++-, Lua- of JSON-bestand naar je project te kopiëren.
2. Gebruik **Ctrl+F** om op bestandsnaam of inhoud te zoeken. Kies in de **Symboolbrowser** een Lua-functie om naar de definitie te gaan. Onder **Details** kun je ook naar vindplaatsen van de functienaam springen. **Ctrl+Spatie** toont suggesties voor Lua-API’s, lokale declaraties en geïmporteerde bibliotheekleden. Typ `flight.` na `local flight = require("flight")` om de leden van de teruggegeven tabel te zien. Zweef over een naam voor de functieparameters en bronlocatie. Gebruik **Ctrl+klik** om de definitie te openen.

In gadget-JSON en layouts van waardenformulieren stelt **Ctrl+Spatie** velden uit het SDK-schema voor. Zweef over een veldnaam voor uitleg over de betekenis en toegelaten waarden.

Met clangd krijg je in C++-tabs semantische suggesties na **.**, **->**, **::** of **Ctrl+Spatie**. Zweef over een symbool om het type en de parameters te zien. **F12** of **Ctrl+klik** opent een definitie in de projectbron. SlyForge gebruikt de geïnstalleerde LLVM-toolchain van SafeHouse of de clangd die je kiest onder **Instellingen → Externe editors en C++ → C++-taalserver kiezen**. De analyse gebruikt je C++-bron en de headers uit je project met C++20. Voor het linken en uitvoeren van native spelcode gebruik je de SafeHouse-build.
3. Kies **Build → Valideer project**. Deze controle test de Lua- en JSON-syntaxis en meldt ontbrekende meshbestanden die de projectscène gebruikt. Gebruik de native SafeHouse-tools en playtests om het gedrag van missies in de game te controleren.
4. Sla het bewerkbare project op met **Ctrl+S**. Kies **Kopieer code** boven het gewenste voorbeeld in de handleiding.
5. Gebruik de **Oproepgrafiek** onder de editor om benoemde aanroepen van de functie bij de cursor te volgen. Klik op een knooppunt om naar de bronregel te springen. Selecteer een level in **Projectverkenner → Werelden → Levels** en druk op **F5** om het zelf te spelen.

## Maak een Lua-mod die in SafeHouse draait

1. Koppel op **Start** je PAL- of USA-installatie met een runtime die **Sly 3 Lua API 1** ondersteunt.
2. Open **Tools → Gameplay en HUD → Lua-wereldhook toevoegen**. De SDK zet een werkend voorbeeld in `scripts/Runtime.lua`. De ingebouwde voorbeelden `Mission.lua` en `Preload.lua` zijn projectbroncode voor de SDK.
3. Open `v_ext` in **Projectverkenner → Werelden → Levels** en druk op **F5**. De runtime roept de functie aan nadat het originele level klaar is en toont de teruggegeven tekst in de HUD.
4. Kies bij **Projectgegevens** een naam, auteur, versie, beschrijving en omslag. Exporteer met **Exporteer SafeHouse-mod…**. Importeer het pakket in SafeHouse onder **Map Editor → Installed mod packages**. Klik op de kaart voor de pakketgegevens. De schakelaar bepaalt of het pakket bij de volgende gamestart geladen wordt.

```lua
local Mod = {}

function Mod.on_world_ready(context)
    if context.world == "v_ext" then
        return "Venice Watch: inspect the boats by the canal"
    end
end

return Mod
```

| Waarde | Betekenis |
|---|---|
| `context.world` | Wereldcode zoals `v_ext` uit de gekoppelde installatie |
| `context.record` | Numeriek record van het level |
| `context.region` | Regio van de game zoals `Europe` of `USA` |
| Teruggegeven tekst | Een HUD-bericht van maximaal 80 printbare ASCII-tekens. Geef `nil` terug om voor dit level geen bericht te plaatsen. |

De runtime levert een nieuwe context na het laden van een speelbare wereld. Elk pakket heeft zijn eigen Lua-omgeving met begrensde uitvoering. Je kunt vanuit dit voorbeeld de wereldinformatie lezen en een HUD-bericht tonen. Lua-fouten verschijnen in de console. Dubbelklik op een fout met een bronregel om naar die regel in de editor te springen.

Het speelbare pakket gebruikt manifestformaat 2. Het bevat `mod.json`, `scripts/main.lua` en je optionele `cover.png`. Eventuele ondersteunde wereld- en texturevervangingen blijven onder `files/`.

### Debug de draaiende wereldhook

1. Open het level dat je script verwacht vanuit **Projectverkenner → Werelden → Levels**. Ga terug naar **Scripts** en open `Runtime.lua`.
2. Zet de cursor op een uitvoerbare regel en druk op **F9**. De editor markeert die regel. Zonder gekozen breakpoint pauzeert de debugger op de eerste uitgevoerde regel van de hook.
3. Kies **Debug (F6)**. SafeHouse start in een apart testprofiel met je projectmod. Wanneer Lua pauzeert zie je de bronregel, lokale variabelen en aanroepstack. Klik op een stackregel om naar die aanroep te springen.
4. Druk op **F10** voor de volgende uitgevoerde Lua-regel of **F8** om verder te spelen. Gebruik **Stop** om de test af te sluiten.

De debugger inspecteert de Lua-wereldhook tijdens de uitvoering. Een lokale waarde kan een getal, tekst of een Lua-type zoals `table` zijn. SafeHouse gaat automatisch verder na 50 seconden op een breakpoint. Bewerk je bron tussen tests, zodat de gemarkeerde regels bij de gebouwde mod horen.

### Voorbeeld voor Mission.lua

Plak dit in `Mission.lua`. Deze functies zijn gewone Lua-functies die je kunt hergebruiken in je project. Ze beschrijven een eenvoudig doel en ontvangen de volgende gebeurtenis als invoer.

```lua
local Mission = {}

function Mission.new_state()
    return { current = "arrival", complete = false, completed = 0 }
end

function Mission.finish_objective(state, id)
    if state.complete or id ~= state.current then
        return false
    end

    state.completed = state.completed + 1
    if id == "arrival" then
        state.current = "inspect_dock"
    else
        state.complete = true
    end
    return true
end

return Mission
```

### Voorbeeld voor Preload.lua

Deze functie geeft een lijst met SDK-projectpaden terug. Pas de lijst aan je eigen `.slyn`-project aan voordat je ze in een adapter gebruikt.

```lua
local Assets = {}

function Assets.list()
    return {
        "data/Mission.json",
        "scripts/Mission.lua"
    }
end

return Assets
```

### Voorbeeld voor Mission.json

De doel-ID’s komen overeen met het Lua-voorbeeld. Dit zijn gegevens voor het SDK-project.

```json
{
  "id": "dock-workshop",
  "objectives": ["arrival", "inspect_dock"]
}
```

## Bewerk originele Splice in SlyForge

Splice is het eigen scriptformaat van de game. SafeHouse exporteert het als S-expressies in `Scripts.splice` en compileert die onderdelen terug naar wereldgegevens bij een ondersteunde installatie. Een groep kan verschillende modules hebben. Hun volgorde, native symbool-ID’s en objectverwijzingen tellen mee. Gebruik de wereld en editie waartoe het script behoort.

1. Selecteer de juiste editie op **Start**. Kies in **Werelden → Objecten** een wereldgroep met een Splice-onderdeel en klik **Open Splice-bron**.
2. Bewerk de projectkopie. De balk boven de code toont de editie, het level, de groep en of de kopie gewijzigd is. **Origineel** opent de spelbron in een apart alleen-lezen venster bij het eerste verschil. **Naar level** selecteert de groep in de leveleditor. Druk op **Ctrl+F** om alle projectbestanden te doorzoeken en op **Esc** om dit zoekpaneel te sluiten.

   **Controleer Splice** gebruikt de parser van de gekoppelde SafeHouse-editor. Dubbelklik op een fout met een regelnummer in de buildlog om naar die regel te springen.
   De **Symboolbrowser** toont de genummerde modules en `define symN`-definities van de geopende bron. Probeer `sym1290` in het Splice-bestand van de Doberman-bewaker in Venetië. Kies de definitie en daarna een vindplaats om naar het exacte symbool te springen. Vindplaatsen tonen hetzelfde ID in de module, inclusief bindingsposities en geciteerde data.
3. Behoud de bestaande modulenummers. Wereldobjecten verwijzen naar die nummers. Sla met **Ctrl+S** de kopie en de oorspronkelijke wereldkoppeling op in `.slyn`.
4. Kies **Exporteer SafeHouse-mod**. Gewijzigde scripts komen onder `files/Worlds/…/Scripts.splice` in dezelfde speelbare `.sly3mod` als eventuele wereldwijzigingen, textures en Lua-bron voor de runtime. Playtest kan die onderdelen samen laden.

De export controleert de editie en de vingerafdruk van de originele wereld en het script. SafeHouse compileert het gewijzigde onderdeel bij het laden. Spelgedrag controleer je in de betreffende wereld.

### Start een Splice-script vanuit een bestaande schakelaar

1. Open een level onder **Projectverkenner → Werelden → Levels**. Selecteer in de 3D-editor een knop, schakelaar of vaardigheidspunt uit de `USE`-familie.
2. Kies bij **Eigenschappen → Koppelingen** de actie **Start een script**, vul het OID van een bestaand scriptobject in dezelfde wereld in en voeg de koppeling toe. Zoek het OID op onder **Objecten**. Voor deze actie gebruik je het ID van het native scriptobject.
3. Kies **Sla op in project** en druk op **Ctrl+S**. Druk op **F5** en activeer de schakelaar in het spel om de koppeling te testen.

Een schakelaar met een gedeeld sjabloon kan de gewijzigde koppeling aan elk exemplaar van dat sjabloon doorgeven. Controleer eerst de groep van je selectie. Modellen in de assetbibliotheek leveren de visuele onderdelen. De gameplaykoppeling maak je op een levelobject.

### Losse controle in SafeHouse

Kopieer dit zelfstandige syntaxisvoorbeeld naar `valid.splice`. De native SafeHouse-editor accepteerde het voor PAL `v_ext`. Gebruik het in de syntaxiscontrole met een proefproject hieronder.

```text
(debug-info 0)
(module 0
  ((define sym10 42)))
```

Vul je eigen runtime en installatiemap in. Zet in `$source` het volledige pad naar het gekopieerde voorbeeld. Het commando controleert de broncode in een verborgen native proces met een tijdelijk project.

```powershell
$runtime = 'C:\SafeHouse\bin\Sly3-Release.exe'
$data = 'C:\SafeHouse\installations\sly3-pal'
$source = 'C:\ModWork\valid.splice'
$scratch = Join-Path ([IO.Path]::GetTempPath()) "sly-splice-$([guid]::NewGuid().ToString('N'))"
$profile = Join-Path $scratch 'profile'
$mods = Join-Path $scratch 'empty-mods'
$project = Join-Path $scratch 'syntax-project'
New-Item -ItemType Directory -Force -Path $profile, $mods | Out-Null

$argsBase = @(
  '--data-dir', $data, '--user-dir', $profile, '--mods', $mods,
  '--no-mod-packages', '--editor', '3', '--editor-project', $project,
  '--editor-hidden'
)

Push-Location (Split-Path -Parent $runtime)
try {
  & $runtime @argsBase '--editor-do' "scriptcheck:$source;quit"
} finally {
  Pop-Location
}
```

In het logboek verschijnt `editor: script check ok (0 oid problems)`. Zet je `module 0` op `module 1`, dan meldt de geteste runtime `expected module 0`. Lees het diagnoserapport, want de editor kan ook na een scriptfout normaal afsluiten. Controleer echt missiegedrag daarna met een playtest in de originele wereld.
