# Jetpack-HUD en vertalingen

Open **Project → Modvoorbeelden → Outback Survey Jetpack**. Kies in het projectoverzicht **Varianten en HUD** of ga naar **Tools → Gameplay en HUD → Eigen gadgets…**. Bovenaan zie je een voorbeeld van de brandstofmeter. Met **Brandstofpercentage** en **Hittemeter** bepaal je wat de speler ziet. De HUD toont de actuele knop en volgt ook de toetsenbordinstellingen.

Stel daaronder de capaciteit, het verbruik, het brandstofherstel, de hitte, de afkoeling, de stuwkracht, de maximale stijgsnelheid en optionele geluiden in. De geluidsnummers komen uit de geluidsbank van het level.

Kies **+ Jetpack** om een variant toe te voegen en geef die een vaste ID. Varianten hebben aparte waarden en kunnen op aparte knoppen zitten. De volledige identiteit combineert de mod-ID en de variant-ID.

Open **Waardenformulier** voor het formulier van dit project. Onder **Ontwerp waardenformulier** open je de layout-JSON. Het pad van elk veld verwijst naar een waarde in de gadget-JSON. In de layout kies je het label, de uitleg, de sectie en het invoertype. Pas je een waarde toe, dan verandert de gadget-JSON. De layout reist mee met het bewerkbare project.

Voor starten, stoppen en oververhitting kies je **WAV kiezen…** of sleep je een WAV naar het geluidsveld. Gebruik 16-bit PCM, mono of stereo, 8–48 kHz en maximaal 10 seconden en 4 MiB. SlyForge kopieert het geluid naar je project en neemt het op in het geëxporteerde modpakket. Een gekoppelde WAV krijgt voorrang op het sample-ID. Zonder oververhittingsgeluid gebruikt de game het stopgeluid.

## Vertaal de tekst in het gadgetmenu

1. Kies **JSON en talen…**. Selecteer een speltaal en klik **Voeg vertaling toe** om die taal in te voegen.
2. Bewerk de naam en beschrijving onder localized. De bovenste naam en beschrijving zijn de standaardtekst.
3. Klik **Pas JSON toe**, daarna **Pas toe in project** en sla op. Bij export komt dezelfde definitie in het modpakket.

SafeHouse gebruikt de taal van de spelteksten. Een taalpakket kan zijn eigen code in kleine letters gebruiken, bijvoorbeeld nl-be. Voor de ingebouwde talen gebruik je codes zoals en, nl, fr, de of es.

```json
{
  "schema": 1,
  "behavior": "jetpack",
  "name": "Survey Jetpack",
  "description": "Reach ledges in short bursts.",
  "fuelCapacity": 80,
  "showFuelPercent": true,
  "showHeatMeter": true,
  "localized": {
    "nl": {
      "name": "Verkennersjetpack",
      "description": "Bereik richels in korte vluchten."
    },
    "fr": {
      "name": "Jetpack de reconnaissance",
      "description": "Atteignez les rebords par petites impulsions."
    }
  }
}
```

## Test het pakket in de game

Druk op **F5** in SlyForge. Zonder geselecteerd level opent de SDK v_canal. Open het gadgetmenu met **Select**, kies de jetpack en druk **L1**, **L2** of **R2** om hem toe te wijzen. Sluit met **Driehoek** en houd de toegewezen knop ingedrukt om te stijgen. De game bewaart de toewijzing. **Exporteer mod** bouwt voor een nieuw zelfstandig Jetpack-project één pakket voor PAL en USA. Projecten met originele levelbestanden of bestaande regiobeperkingen houden hun eigen editie. De SafeHouse-runtime ondersteunt de instelbare HUD en vertalingen als die sly3-gadget-hud:1 meldt.

Bewerk de vlieginstellingen in de Jetpack-JSON of via het waardenformulier. Je vindt de enginecode in de afzonderlijke modus **Instellingen → Platform Developer**.
