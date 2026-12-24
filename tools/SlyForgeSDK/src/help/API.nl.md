# API-referentie en hooks

Druk **F1** om deze pagina te openen. Zoek links op een naam, zoals
`table.insert`, `files/Textures`, `scriptcheck` of `playtask`.
In een Lua-tab toont **Ctrl+Spatie** standaardfuncties en lokale
identifiers. Selecteer een codeblok en klik op **Kopieer voorbeeld**.

## Hooks die SafeHouse vandaag uitvoert

Een `.sly3mod` met `format: safehouse-mod` koppelt jouw bestanden aan
bestaande bestandspaden van de game. Koppel de juiste versie op Start.
De installatie bepaalt aan welke originele bestanden de mod gekoppeld wordt.

| Hook | Pakketpad of opdracht | Wat doet de SDK? |
| --- | --- | --- |
| Albedo-vervanging | `files/Textures/<breedte>x<hoogte>_<hash>.png` | Koppel een PNG aan de originele bestandsnaam en exporteer een texturepack. |
| Wereldobject | `files/Worlds/<wereld>/<part>` | De native editor bouwt het gewijzigde objectbestand. `worlds` bewaart de controlehash van de oorspronkelijke wereldindex. |
| Lua-wereldhook | `Mod.on_world_ready(context)` in `scripts/Runtime.lua` | Lees de wereldcode, het levelrecord en de regio na het laden. Geef een kort HUD-bericht terug. Vereist SafeHouse Lua API 1. |
| Teststart | **Playtest (F5)** | Start het gekozen PAL- of USA-level in een tijdelijk profiel met je ondersteunde wijzigingen. |
| Lua-debugger | **Debug (F6)** | Pauzeer de draaiende wereldhook op een uitvoerbare regel. Bekijk lokale waarden en de Lua-aanroepstack en ga stap voor stap verder. |
| Modbeheer | SafeHouse **Map Editor → Installed mod packages** | Bekijk de omslag en pakketgegevens, schakel het pakket in of uit en controleer overlappende bestanden. |
| Missiebron en GLB-rigs | SDK-projectbestand | Schrijf Lua en JSON voor je missie en bewerk rigtransforms. Registratie in het spel vereist de bijbehorende enginekoppeling. |

Het manifest kan een game, regio’s en afhankelijkheden aangeven. Native
SafeHouse bepaalt de laadvolgorde en beslist welk pakket wint bij een
gedeeld bestandspad. Gebruik **Exporteer SafeHouse-mod** voor het speelbare pakket
zodra het project een Lua-wereldhook, texturekoppeling of wereldwijziging bevat. Via
**Bestand → Exporteer SDK-projectpakket** deel je de projectinhoud.

### Waarden in de wereldhook

| Waarde | Betekenis | Voorbeeld |
| --- | --- | --- |
| `context.world` | Originele wereldcode | `"v_ext"` |
| `context.record` | Wereldrecord uit de gekoppelde editie | `3` voor `v_ext` |
| `context.region` | Editie van de draaiende game | `"Europe"` of `"USA"` |
| `return tekst` | Toon maximaal 80 printbare ASCII-tekens | `"Inspect the dock"` |
| `return nil` | Laat de HUD leeg voor deze aanroep | Een level dat buiten je mod valt |

Kies **Tools → Lua-wereldhook toevoegen** voor het speelbare Venice Watch-voorbeeld. Het hoofdstuk **Missies, Lua en Splice** toont Playtest, de debugger en export.

## Standaard-Lua in de SDK

De syntaxcontrole gebruikt MoonSharp. Deze functie maakt lokaal een
doelenlijst. Ze demonstreert `ipairs`, `type`, `table.insert` en
`assert` zonder gamefuncties te veronderstellen.

```lua
local function goals(ids)
  local result = {}
  for _, id in ipairs(ids) do
    assert(type(id) == "string", "expected an objective ID")
    table.insert(result, { id = id, complete = false })
  end
  return result
end

return goals({ "arrival", "dock", "escape" })
```

| Functie | Doel |
| --- | --- |
| `assert(value, message)` | Stop de lokale uitvoering bij een ongeldige invoer. |
| `ipairs(list)`, `pairs(table)` | Doorloop een lijst of tabel. |
| `tonumber(value)`, `tostring(value)`, `type(value)` | Converteer een waarde of vraag het Lua-type op. |
| `table.insert(list, value)`, `table.remove(list, index)` | Voeg een lijstelement toe of verwijder het. |
| `math.min(a, b)`, `math.max(a, b)` | Kies de kleinste of grootste waarde. |
| `string.format(format, ...)` | Schrijf gegevens in een tekstpatroon. |

`Mission.on_start`, `Mission.on_event` en `Assets.on_preload` zijn
functies uit de SDK-voorbeelden. Een voorbeeldhost kan ze aanroepen.
SafeHouse start die Lua-callbacks niet als native missie.

## Originele missies en scripts

Sly 3 gebruikt **Splice** voor de originele scripts. De SafeHouse-editor
heeft hiervoor eigen commando’s. Deze namen horen in de native editor
en zijn geen Lua-functies.

| Opdracht | Doel |
| --- | --- |
| `scriptcheck:PATH` | Valideer een Splice-bronbestand met SafeHouse. Het hoofdstuk **Missies, Lua en Splice** bevat een uitgevoerd voorbeeld. |
| `scriptreplace:GROUP|FROM|TO` | De native editor kan een gevonden tekstpassage in een scriptgroep vervangen en valideren. |
| `jobinfo:OID` en `playtask:OID` | Native editorcommando’s om een job te inspecteren of een bestaande taak te starten. |

De kolom **Objecten** toont de oorspronkelijke klasse en OID bij je selectie.
Een hergebruikt OID kan naar meerdere instanties verwijzen. Gebruik een
uniek geplaatst object voor de SDK-verplaatsing.
