# Lantern Skies · Venice

[Sly 3 mod](dist/lanternskies.sly3mod) · [SlyForge Studio](LanternSkies.slyn) · [36 instellingen / settings](manifest.json) · [C++](src/main.cpp)

## Nederlands

Een avond in Venetië met maanlicht, wolken, lantaarns en blauwgroen water. Geschikt voor de gewone campagne op PAL en USA. Gebruik een SafeHouse-versie met ondersteuning voor deze effecten. Open Seas is niet nodig.

1. Pak de zip uit. Importeer `dist/lanternskies.sly3mod` in de modbibliotheek en activeer Lantern Skies. Schakel andere beeldprofielen uit om de stijl apart te bekijken.
2. Open de modinstellingen in de launcher. Pas een waarde aan, sla op en start het spel opnieuw. Kies *Restore defaults* en *Save* om terug te keren naar de instellingen van dit pakket.
3. Bezoek Venetië. Alleen de water- en mistkeuzes zijn gekoppeld aan de stad en het kanaal (`v_ext` en `v_canal`). De andere effecten kunnen ook in andere gebieden zichtbaar zijn.

**Indirect licht** gebruikt optionele *screen-space path tracing*. Je bepaalt zelf in de spelinstellingen of dit aanstaat. Het pakket zet die keuze niet aan. De berekening gebruikt zichtbare delen van het beeld en kan de framerate verlagen.

## English

An evening in Venice with moonlight, clouds, lanterns and blue-green water. For the standard PAL and USA campaigns. Use a SafeHouse build that supports these effects. Open Seas is optional.

1. Extract the zip. Import `dist/lanternskies.sly3mod` in the mod library and enable Lantern Skies. Disable other visual profiles to view this one on its own.
2. Select *Edit config* in the launcher. Change a value, save and restart the game. Choose *Restore defaults* and *Save* to return to the supplied settings.
3. Visit Venice. Only the water and fog settings target the city and the canal (`v_ext` and `v_canal`). Other effects may appear in other areas too.

**Indirect light** uses optional *screen-space path tracing*. You choose whether to enable it in the game settings. The mod leaves this choice to you. The effect uses visible screen data and may lower frame rates.

## Snel aanpassen / Quick tuning

| Doel / Goal | Instelling / Setting | Standaard / Default | Probeer / Try |
| --- | --- | ---: | ---: |
| Zachtere lantaarns / Softer lanterns | `sf_bloom` | 0.42 | 0.25 |
| Minder wolken / Fewer clouds | `sf_clouds` | 0.48 | 0.25 |
| Lagere maan / Lower moon | `sf_celestial_elevation` | 20° | 12° |
| Rustiger water / Calmer water | `sf_water_height` | 6 cm | 3 cm |
| Origineel water / Original water | `sf_water_replace` | Aan / On | Uit / Off |
| Originele mist / Original fog | `sf_fog_v_ext` en / and `sf_fog_v_canal` | 0.24 | 0 |
| Minder indirect licht / Less indirect light | `sf_indirect` | 1 | 0.5 |

## SlyForge Studio

Open `LanternSkies.slyn`. Bewerk de standaardwaarden onder `settings` in `manifest.json`. Behoud de sleutels en de grenzen. Sla op en bouw opnieuw. Het nieuwe pakket verschijnt onder `dist`.

Open `LanternSkies.slyn`. Edit the defaults under `settings` in `manifest.json`. Keep the keys and ranges intact. Save and rebuild. The new package appears in `dist`.

De renderer verwerkt de instellingen. De kleine WASM-module controleert de API en meldt wereldwissels in het log. De benodigde rechten zijn `runtime.basic`, `hud.write`, `world.read` en `level.write`. De mod toont geen schermtekst en wijzigt geen spelvoortgang.

The renderer applies the settings. A small WASM module checks the API and logs world changes. Required permissions are `runtime.basic`, `hud.write`, `world.read` and `level.write`. The mod displays no text on screen and does not change game progress.

