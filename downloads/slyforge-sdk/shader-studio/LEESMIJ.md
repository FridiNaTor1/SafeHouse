# Vier shaderprofielen voor Sly 3

Kies één profiel voor de gewone campagne op PAL (Europe) of USA. Elk pakket werkt zelfstandig. Open Seas is niet vereist. Je hebt een SafeHouse-versie nodig die deze beeldinstellingen ondersteunt. Een oudere versie kan het pakket herkennen zonder het beeld te veranderen.

| Profiel | Beeld | Pakket | Bewerkbaar project |
| --- | --- | --- | --- |
| Amber Hour | Warme avondkleuren en zachte lichtkransen rond ramen en lantaarns | [amberhour.sly3mod](AmberHour/dist/amberhour.sly3mod) | [AmberHour.slyn](AmberHour/AmberHour.slyn) |
| Blue Hour | Koelere tinten, iets donkerdere hoeken en een kleinere gloed rond felle lampen | [bluehour.sly3mod](BlueHour/dist/bluehour.sly3mod) | [BlueHour.slyn](BlueHour/BlueHour.slyn) |
| Silver Print | Hoog contrast en een vleugje kleur, zoals op een zilverdruk | [silverprint.sly3mod](SilverPrint/dist/silverprint.sly3mod) | [SilverPrint.slyn](SilverPrint/SilverPrint.slyn) |
| Lantern Skies | Maanlicht, wolken, water en optionele indirecte belichting in Venetië | [lanternskies.sly3mod](LanternSkies/dist/lanternskies.sly3mod) | [LanternSkies.slyn](LanternSkies/LanternSkies.slyn) |

[Open de lokale galerij](Galerij.html) om de opnamen bij dezelfde camera te vergelijken. De twee standpunten zijn opgenomen met OpenGL en Vulkan. Voor Lantern Skies is de optie Path tracing op Hoog gezet. Deze optie gebruikt het zichtbare beeld en de dieptebuffer. Objecten buiten beeld dragen niet bij. Bij minder krachtige grafische chips kun je dit op Uit laten staan en de overige effecten blijven gebruiken.

## Spelen en bijstellen

1. Pak de zip uit. Kies in de modbibliotheek het gewenste `.sly3mod`-bestand uit de map `dist`. Controleer de rechten en activeer één profiel tegelijk. Bij meerdere actieve profielen bepaalt de laadvolgorde welk profiel je ziet.
2. Open in de launcher de configuratie van die mod (*Edit config*). Verander één waarde per keer met de schuifregelaar, de plus- en minknoppen of het invoerveld. Kies *Save*. Start het spel opnieuw om de wijziging te zien.
3. Vergelijk bij voorkeur dezelfde plek en camerahoek. Zijn verlichte ramen te fel, verlaag dan eerst **Lichtgloed**. Krijgen ook gewone muren een lichtkrans, verhoog dan **Lichtdrempel**. Verlaag **Donkere beeldranden** als details in de hoeken verdwijnen.
4. Met *Restore defaults* en *Save* herstel je het gekozen profiel. Schakel het profiel uit om het normale spelbeeld terug te krijgen. Deze pakketten wijzigen geen water, mist, spelklok, personages of opgeslagen voortgang.

## Instellingen

De kolom **Neutraal** geeft de beginwaarden van de renderer. De overige kolommen geven de standaardwaarden in elk pakket. De tabel gebruikt een punt als decimaalteken, zoals in `manifest.json`.

| Instelling | Sleutel | Bereik | Neutraal | Amber Hour | Blue Hour | Silver Print |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| Lichtgloed | `sf_bloom` | 0 tot 2 | 0 | 0.55 | 0.32 | 0.19 |
| Lichtdrempel | `sf_bloom_threshold` | 0 tot 1 | 0.75 | 0.66 | 0.68 | 0.74 |
| Straal bij 1080p (px) | `sf_bloom_radius` | 1 tot 16 | 6 | 9 | 6 | 4 |
| Overgang van de gloed | `sf_bloom_knee` | 0 tot 0.5 | 0.15 | 0.16 | 0.13 | 0.10 |
| Belichting (EV) | `sf_exposure` | −1 tot 1 | 0 | 0.02 | −0.12 | 0.06 |
| Contrast | `sf_contrast` | 0.5 tot 1.5 | 1 | 1.04 | 1.04 | 1.17 |
| Kleurverzadiging | `sf_saturation` | 0 tot 2 | 1 | 1.12 | 1.09 | 0.18 |
| Kleurwarmte | `sf_warmth` | −1 tot 1 | 0 | 0.58 | −0.72 | −0.08 |
| Donkere beeldranden | `sf_vignette` | 0 tot 1 | 0 | 0.12 | 0.20 | 0.27 |

- **Lichtgloed** regelt de sterkte. Bij 0 hebben de lichtdrempel, straal en overgang geen zichtbaar effect. De drempel selecteert de heldere delen, de straal bepaalt de spreiding en de overgang verzacht het begin van de gloed.
- **Belichting** regelt de helderheid van het hele beeld. Met meer **Contrast** wordt het verschil tussen licht en donker groter. **Donkere beeldranden** werkt sterker naar de hoeken toe.
- **Kleurwarmte** verschuift het wit naar koel bij negatieve waarden en warm bij positieve waarden. Zet in Silver Print zowel **Kleurverzadiging** als **Kleurwarmte** op 0 voor neutraal zwart-wit.
- De stapgrootte is 0.01, behalve voor de straal van de gloed. Daar is de stap 0.5 pixel bij 1080p.

## Zelf een profiel maken

Open de gewenste `.slyn` in SlyForge Studio. Bewaar de mapstructuur zodat Studio de losse bronbestanden naast het project vindt. Wijzig in `manifest.json` de `default` van de gewenste sleutel onder `settings`. Laat de sleutel, het type en het bereik staan. Sla op en bouw opnieuw. Het nieuwe pakket verschijnt onder `dist`. Een al opgeslagen persoonlijke configuratie kan de nieuwe standaardwaarden overschrijven. Gebruik dan *Restore defaults* en *Save*.

De shadercode draait in de renderer van SafeHouse. Elk project bevat een eigen instellingenprofiel en een kleine C++-module in `src/main.cpp`. Die module controleert de ABI-versie en meldt in het technische log wanneer een wereld beschikbaar is. De module heeft geen externe afhankelijkheden en plaatst geen schermtekst. De profielen bevatten geen losse GLSL-bestanden.

SlyForge vereist bij deze zelfstandige modules `runtime.basic` en `hud.write` voor ABI 0.1. De renderer gebruikt `world.read` en `level.write` als voorwaarden voor het profiel. De WASM-code leest alleen de API-versie en de huidige wereld en schrijft uitsluitend een logregel bij een wereldwissel.

## Via de CLI

Vanuit de uitgepakte map kun je een project synchroniseren en bouwen. Voor Amber Hour gebruik je de volgende opdrachten met de SlyForge CLI in je zoekpad.

```powershell
SlyForge.Cli.exe sync "$PWD/AmberHour/AmberHour.slyn"
SlyForge.Cli.exe build "$PWD/AmberHour/AmberHour.slyn"
SlyForge.Cli.exe library inspect "$PWD/AmberHour/dist/amberhour.sly3mod"
```

Ook alleen een los `.slyn`-bestand volstaat om het bronproject met `unpack` in een nieuwe map te herstellen. De meegeleverde `SHA256SUMS.txt` bevat de bestandscontrolesommen van de originele bestanden.

