# API-referentie en hooks

Bekijk een functie via de snelknoppen bovenaan. Combineer in **Game API** een functienaam met een recht, bijvoorbeeld `sly_hud_set_message hud.write`. Blader met de pijltjestoetsen. **F12** opent een bijbehorende bronregel als die beschikbaar is.

## Lees een SDK-vermelding

- **Signatuur** toont de typen van de parameters. De C++-hulpfunctie kan anders heten. Zo berekent `sly::hud::message` het aantal bytes voor `sly_hud_set_message`.
- **Deze mod** toont de functies volgens je manifest en ondersteunde interfaceversie. De speler moet een aangevraagd recht nog goedkeuren. Kies **Alle talen** om ook andere interfaces te bekijken.
- **Bibliotheken** toont de headers van een C++-project of de geïmporteerde Lua-modules. Zoek in een C++-project op `sdk.h sly_hud_set_message` om de declaratie te vinden.
- **Voorbeeld** kan een deel van een functie zijn, een import of een volledig bestand. Gebruik **Invoegen** waar Studio een geldig doel aanbiedt. Het handboek verandert zelf geen projectcode.

**Controleer de koppeling** — De functie `Mission.on_start` uit een demonstratie krijgt geen automatische Lua-aanroep. Gebruik voor een echt bericht `Mod.on_world_ready(context)` in `scripts/Runtime.lua`. Onderzoek voor een missie-event de Splice-scripts van het level. Een interne C++-enginefunctie vereist een enginebuild. Een WASM-mod gebruikt de aangeboden SDK-functies.

## Kies waar je mod draait

- **Lua** reageert op het event dat aangeeft dat het level klaar is. Je hook krijgt de wereldcode, het levelrecord en de editie. De hook kan een HUD-bericht teruggeven. Importeer eigen Lua-modules om logica te hergebruiken.
- **JSON** stelt ondersteunde onderdelen van de game in. De jetpack, aanpassingen aan originele gadgets en Sly’s spelmodel hebben elk een eigen schema en loader.
- **Splice** bewerkt de bestaande scriptgroepen van de game. SafeHouse compileert die bij het laden van de wereldonderdelen. Voor game-events werk je met Missies, Levelscripts en koppelingen op levelobjecten.
- **C++-mods** gebruiken WebAssembly. Kies **Project → Nieuwe C++-mod** om leeg te beginnen of **Ctrl+N → C++-mod → Eerste bericht** voor een werkend HUD-voorbeeld. [Bouw je eerste mod en test met F5](./Wasm.nl.md).
- **Projectbestanden** blijven bewerkbaar in `.slyn`. Een GLB, Lua-bestand of JSON-bestand krijgt effect in het spel via een ondersteunde koppeling. **Sla project op** bewaart je bron. **Exporteer mod** bouwt het installeerbare pakket.

## Lua-wereldhook

Kies **Tools → Gameplay en HUD → Lua-wereldhook toevoegen** voor **Venice Watch** en open `v_ext`. Druk op **F5** om de gekoppelde editie te starten. De game roept `Mod.on_world_ready(context)` aan zodra het speelbare level klaar is. Gebruik **F9** op een regel en **F6** om de uitvoering te volgen als de hook uit één `Runtime.lua` bestaat.

```lua
local Mod = {}

function Mod.on_world_ready(context)
    if context.world == "v_ext" then
        return "Venice Watch: inspect the boats by the canal"
    end
    return nil
end

return Mod
```

- `context.world` is de wereldcode, bijvoorbeeld `"v_ext"`. `context.record` is het numerieke record, bijvoorbeeld `3`. `context.region` is `"Europe"` of `"USA"`.
- Geef maximaal 80 printbare ASCII-tekens terug voor de HUD. Geef `nil` terug om vanuit deze hook geen bericht te tonen.
- Bewerk `scripts/Runtime.lua` in het project. Export bundelt de bron als `scripts/main.lua` en schrijft `runtime.api: 1` en het entrypad naar `mod.json`. Controleer de runtime met `--mod-api-version`. Die geeft `sly3-lua-api:1` terug.
- Standaardfuncties zijn onder meer `assert(value, message)`, `ipairs(list)`, `pairs(table)`, `type(value)`, `tonumber(value)`, `tostring(value)`, `table.insert(list, value)`, `math.min(a, b)` en `string.format(format, ...)`. De runtime biedt de basisfuncties en de bibliotheken voor tabellen, strings, wiskunde en UTF-8 in een beperkte omgeving.
- Voor `require("messages")` importeer je een projectmodule onder `scripts/lib/messages.lua`. Geef vanuit die module een tabel met functies terug. Export bundelt projectbibliotheken met de hook, samen maximaal 64 KiB. De gebundelde lader zoekt de modules in het project. Gebruik voor dit pakket **F5**. De stapsgewijze brondebugger ondersteunt een losse `Runtime.lua`.
- `Mission.on_start`, `Mission.on_event` en `Assets.on_preload` zijn functies uit SDK-voorbeelden. De native Lua-lader registreert de wereldhook. Gebruik de leveltools of de native C++-build om acteurs te plaatsen, scheeps-HP aan te passen of originele missie-events te koppelen.

**Bronnen** [Sly3-Release/modlua.cpp](../../../../Sly3-Release/modlua.cpp) · [samples/runtime/VeniceWatch.lua](../../samples/runtime/VeniceWatch.lua) · [Missies, Lua en Splice](./Scripts.nl.md).

## Jetpack en originele gadgets

Maak via **Ctrl+N → Alle sjablonen → Gadgets → Eigen gadget · Jetpack** een project en open **Jetpack-varianten → HUD en instellingen**. Bewaar de instellingen, kies `v_canal` en druk op **F5**. Open in het spel het gadgetmenu met **Select**, wijs de jetpack toe aan **L1**, **L2** of **R2**, sluit met **Driehoek** en houd de toegewezen knop ingedrukt. Het Outback Survey-voorbeeld gebruikt deze werkwijze. De game verzorgt de knopbinding, meters en vlucht. Pas de invoer voor het vlieggedrag aan via **Waardenformulier** of **Jetpack-JSON**.

```json
{
  "schema": 1,
  "behavior": "jetpack",
  "name": "Survey Jetpack",
  "description": "Reach ledges in short bursts.",
  "fuelCapacity": 80,
  "fuelPerSecond": 30,
  "heatPerSecond": 58,
  "showFuelPercent": true,
  "showHeatMeter": true,
  "localized": {
    "nl": {
      "name": "Verkennersjetpack",
      "description": "Bereik richels in korte vluchten."
    }
  }
}
```

- **Definitie.** De `.slyn` bewaart `gadget-definitions/<id>.json`. In het pakket staat die onder `files/Gadgets/Definitions/<mod-id>/<id>.json`. Behoud het ID nadat je de mod deelt. Elke definitie heeft eigen instellingen. De runtime combineert beide ID’s tot `<mod-id>:<id>`.
- **Vluchteigenschappen.** `fuelCapacity` (1–1000), `fuelPerSecond` (0,1–1000), `fuelRecoveryPerSecond` (0–1000), `heatPerSecond` en `heatRecoveryPerSecond` (beide 0,1–1000), `liftAcceleration` (100–10000) en `maxRiseSpeed` (50–3000). Een hogere `heatPerSecond` zorgt ervoor dat oververhitting de vlucht eerder onderbreekt. Gebruik een punt voor decimalen in JSON.
- **HUD en geluid.** Gebruik de schakelaars en taalvelden hierboven. SafeHouse kiest de tekst volgens de taal van de game en valt terug op de basisnaam en -beschrijving. Kies of sleep WAV-bestanden naar Start, Stop en Oververhitting. Die gaan mee in het pakket. Je kunt ook originele geluids-ID’s gebruiken. Gebruik het instellingenvenster voor de paden van geïmporteerde bestanden.
- **Modelkoppeling.** Een zelfstandige statische GLB volgt een bot van Sly. Kies in de koppeling het model en pas het bot, de offset in meter, de rotatie in graden en de uniforme schaal aan. De meegeleverde Survey Jetpack is een voorbeeld van een vast model dat met het personage meebeweegt. De game verzorgt het uitlaateffect.
- **Originele gadgets.** Kies de template **Origineel gadget aanpassen**, open de catalogus en selecteer een bestaand gadget. Bewerk de velden die het ondersteunt. Export schrijft `files/Gadgets/<id>.json`. Schema 1 ondersteunt `powerCost` en `powerDrainPerSecond` van 0 tot 100 en `price` van 1 tot 9999, afhankelijk van het gadget. Het originele gedrag en item-ID blijven in gebruik.
- **Runtimecontrole.** Gebruik `--gadget-definition-version`, `--gadget-hud-version`, `--gadget-audio-version`, `--gadget-attachment-version` en `--gadget-config-version`. Die laatste is voor originele gadgets. Controleer dezelfde runtime die je gebruikt voor Playtest.

**Bronnen** [Sly3-Release/modgadget.h](../../../../Sly3-Release/modgadget.h) · [Sly3-Release/game/items3.h](../../../../Sly3-Release/game/items3.h) · [samples/gadgets/README.md](../../samples/gadgets/README.md) · [Jetpack-HUD en vertalingen](./Gadgets.nl.md).

## Werelden, missies, schepen, textures en Sly’s spelmodel

- **Wereldobjecten en lichten.** Kies PAL of USA, open een echt level en bewerk een object in 3D. Probeer de Venetiaanse springplank in `v_ext`, OID `30844`, en verplaats die +125 over de X-as. Controleer wereld, groep, klasse en OID. Een hergebruikt OID kan naar meerdere instanties verwijzen. Het manifest bevat de vingerafdruk van de oorspronkelijke wereldindex. Gewijzigde onderdelen komen onder `files/Worlds/<wereld>/`.
- **Missies en Splice.** Open Missies en schakel naar de groepscode via Levelscripts. Originele taken, markers en triggers zijn native wereldrecords. Gebruik op een `USE`-object **Eigenschappen → Koppelingen → Start een script** met het OID van een bestaand scriptobject. Sla de wereld op met Ctrl+S en test de schakelaar met F5. Bewaar de gewijzigde Splice-bron met de originele groepskoppeling, zodat de export het juiste `Scripts.splice` vervangt.
- **Native editorcommando’s.** `jobinfo:OID` geeft taken, markers en koppelingen van een missie weer. `playtask:OID` start een taak of de eerste taak van een missie. `scriptcheck:PATH` controleert een Splice-bestand. `scriptreplace` krijgt de groep, de bestaande bronpassage en de vervanging, gescheiden door een verticale streep. Deze commando’s horen bij de native editor en de gedocumenteerde `--editor-do`-voorbeelden.
- **Originele schepen.** Open `p_at_sea` in PAL, wereldrecord `32`, en zoek `SHIP` `44989` in `p_boat_galleon_medium`. Het Pirates-voorbeeld verplaatst het galjoen +125 over X en verandert optie `1968` van `100 / 100` naar `150 / 175` maximale HP voor bakboord en stuurboord. SafeHouse leest beide wijzigingen terug in een nieuwe editorsessie. Besturing, kanonkoppelingen en initialisatie van HP volgen het originele record. Eigen rompen, kanonopstellingen of de registratie van nieuwe schepen vereisen een passende enginekoppeling.
- **Texturepacks.** Selecteer de originele atlas onder Textures, koppel een vervangende PNG en exporteer. Het spel zoekt `files/Textures/<breedte>x<hoogte>_<hash>.png` op de originele atlasbestandsnaam. Test de wereld of het kostuum dat de atlas gebruikt. Het voorbeeld **Turquoise tegelatlas** toont hoe die vervanging werkt.
- **Sly als speelbaar model vervangen.** Gebruik de template **Speelbaar model · Sly** en een zelfstandige GLB met skin en originele transformnamen zoals `Sly_XF_73`. Het pakket bevat `files/PlayerModels/sly.json` naast de GLB van de variant. De native adapter koppelt het vervangende model aan Sly’s bestaande rig en bediening. Test met **F5** op een runtime met `--sly-player-model-version`. Gebruik voor een losse project-GLB een ondersteunde adapter of importfunctie om die in de game te krijgen.

**Bronnen** [Werelden en gamecode](./Worlds.nl.md) · [Missies, Lua en Splice](./Scripts.nl.md) · [samples/pirates/README.md](../../samples/pirates/README.md) · [Sly3-Release/game/ship3.h](../../../../Sly3-Release/game/ship3.h) · [Sly3-Release/modcharacter3.h](../../../../Sly3-Release/modcharacter3.h).

## Codehulp

1. **Lua** biedt suggesties via **Ctrl+Spatie**, functiehandtekeningen bij aanwijzen en definities in je project via **Ctrl+klik**. **JSON** stelt eigenschappen en waarden voor uit ondersteunde schema’s. Open Jetpack-JSON en probeer **Ctrl+Spatie** bij een eigenschap.
2. Oudere SDK-projecten bewaren C++-bron in `native/` in het .slyn-bestand. Voor enginewerk is **Instellingen → Platform Developer** afzonderlijk beschikbaar.

## Controleren en delen

Gebruik **Valideer** om de projectgegevens te controleren en **F5** om gedrag te testen in een tijdelijk spelprofiel. Gebruik bij heropenen dezelfde editie en extractie. Exporteer `.sly3mod` met naam, auteur, versie, korte beschrijving en eventueel een PNG-omslag. Installeer het pakket in SafeHouse, activeer het voor de juiste editie en bekijk overlappende bestanden. Bewaar de `.slyn` om scripts, waardenformulieren en bewerkbare assets te delen. SafeHouse kiest welke vervanging actief wordt als pakketten hetzelfde pad gebruiken. Test die combinatie in het spel voordat je ze deelt.
