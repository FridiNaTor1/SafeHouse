# Materialen, shaders en texturepacks

De native Windows-versie van Sly SDK toont de basiskleur en UV's van een GLB en exporteert SafeHouse-texturevervangingen als een eigen pakket. De oudere Electron-editor heeft daarnaast een experimentele GLSL-preview. Voor een nieuw shaderprogramma in Sly 3 is een afzonderlijke koppeling met de renderer van de game nodig.

## Bekijk een materiaal in de native SDK

1. Open je havendemo en kies **Assets → GLB-modellen**. Selecteer een model en open **Materiaal en UV**. Dit paneel toont de UV-indeling, materiaalkeuze en ingebedde albedo. De onbewerkte demo-GLB's hebben effen materiaalkleuren. Importeer een getextureerde GLB uit de [modelhandleiding](./Models.nl.md) om een texture op de mesh te controleren.
2. Gebruik **Onbelicht** om de basiskleur zonder previewbelichting te bekijken. Gebruik **UV-raster** om na te gaan of vierkanten gelijkmatig over de mesh lopen. Kies een materiaalswatch als het model meer dan één materiaal heeft.
3. Open **Assets → Textures** en kies bijvoorbeeld **purple-fabric-albedo** uit de ontwerpkit. Wissel tussen RGBA, R, G, B en A om te zien wat de PNG bevat. De bijbehorende **purple-fabric-normal** is een los voorbeeldbestand. De WPF-preview gebruikt `baseColorFactor`, `baseColorTexture` en relevante alpha-instellingen voor een eenvoudige materiaalweergave. Normal maps, metallic/roughness, wateranimatie en shadercode vallen buiten deze materiaalweergave. [Native materiaalweergave](../../native/SlySdk.Native/GltfBaseColor.cs) · [glTF-materialen](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#materials)

De lokaal voorbereide PAL-assets gebruiken voor hun albedo een combinatie van twee originele texturepaletten. Dat geeft een neutrale indruk van de kleuren. De game kan bij het renderen eigen belichting, mist, filtering en andere passes toevoegen. [PAL-texturekoppeling](../../tools/Attach-LocalPalPreviewTextures.py)

## Exporteer een vervangende texture voor SafeHouse

1. Koppel de juiste SafeHouse Sly 3-installatie. Open **Textures** en kies **Importeer PNG…**. Gebruik voor je eerste test bijvoorbeeld een kopie van `purple-fabric-albedo.png`, of bewerk een eigen afbeelding en sla die op als PNG.
2. Kies **Koppel aan een game-texture…** en selecteer de exacte originele PNG uit de map `Textures` van dezelfde installatie. SafeHouse herkent de oorspronkelijke texture aan de bestandsnaam met originele afmetingen en een hash van zestien hexadecimale tekens. Kies de naam uit je eigen installatie. De bestandsnaam van de vervangende afbeelding mag hiervan afwijken.
3. Kies **Exporteer texturepack…** en sla het pakket bijvoorbeeld op als `Harbor-Textures.sly3mod`. De SDK maakt een ZIP met `mod.json` in formaat `safehouse-mod` en vervangingen onder `files/Textures/`. Gewone projectexport gebruikt het afzonderlijke `slymod`-formaat.
4. Voeg het texturepack toe aan je SafeHouse-spelprofiel en controleer de game en regio. Speel de scène waar de oorspronkelijke texture wordt gebruikt. Als meerdere pakketten dezelfde texture vervangen, controleer de laadvolgorde en test vervolgens met één vervanging actief. SafeHouse gebruikt de later geladen vervanging, en een los bestand in `Mods/Textures` heeft voorrang. [Texturepakket-exporter](../../native/SlySdk.Native/SafeHouseTexturePack.cs)

Sla een project met je texturekoppelingen eerst op als `.slyn` om later andere afbeeldingen te kunnen kiezen. Dit PowerShell-voorbeeld leest de uitgevoerde ZIP en geeft de regio en vervangingen weer.

```powershell
Add-Type -AssemblyName System.IO.Compression.FileSystem
$file = (Resolve-Path -LiteralPath '.\Harbor-Textures.sly3mod').Path
$archive = [IO.Compression.ZipFile]::OpenRead($file)
try {
    $reader = [IO.StreamReader]::new($archive.GetEntry('mod.json').Open())
    try { $manifest = $reader.ReadToEnd() | ConvertFrom-Json }
    finally { $reader.Dispose() }
    $manifest | Select-Object format, game, regions, id
    $archive.Entries |
        Where-Object FullName -like 'files/Textures/*.png' |
        Select-Object FullName, Length
}
finally { $archive.Dispose() }
```

In de SafeHouse-bron beschrijft `docs/MODDING.md` dit overlayformaat. Voor water en hemel heeft de runtime aparte code in `Sly3-Release/water.cpp` en `Sly3-Release/sky.cpp`. Een texturepack vervangt een bitmap waar de game die al gebruikt. Shaderlogica zoals waterreflecties, bewegingsparameters en de tijd voor een hemelcyclus vereist ondersteuning van de runtime zelf.

## Optioneel · GLSL in de oudere Electron-editor

Dit voorbeeld hoort bij de eerdere, afzonderlijke Electron-editor. Maak in die editor een project met de 3D-demoboot, selecteer één mesh in de scènehiërarchie en open **Shaders**. Plak het fragment hieronder en klik op **Compileer preview**. De ingebouwde vertexshader geeft `vUV` door en de viewport vult `uTime` in tijdens het renderen. Na het testen zet **Herstel materiaal** het oorspronkelijke materiaal terug.

```glsl
varying vec2 vUV;
uniform float uTime;

void main() {
  float band = 0.5 + 0.5 * sin(vUV.y * 24.0 - uTime * 2.0);
  vec3 deep = vec3(0.06, 0.17, 0.21);
  vec3 light = vec3(0.34, 0.77, 0.65);
  gl_FragColor = vec4(mix(deep, light, band), 1.0);
}
```

De Electron-editor bewaart die GLSL-bron als `shaders/material.frag`. Deze compileeractie draait in Three.js/WebGL. De native Windows-viewport en SafeHouse hebben elk hun eigen renderingpad. Voor een statische versie van een Blender-materiaal bak je de basiskleur naar een PNG en gebruik je die bij een GLB of een texturevervanging.

### Problemen oplossen

| Symptoom | Controle |
|---|---|
| PNG zichtbaar, model nog effen | Koppel de PNG bij het maken van de GLB aan **Base Color** en exporteer de bijbehorende UV's. |
| Er staat geen game-PNG in de map **Textures** | Controleer de gekoppelde SafeHouse-data en of jouw installatie de oorspronkelijke PNG's heeft geëxporteerd. Baseer de koppeling op een bestaand doelbestand. |
| Texturepack verschijnt, afbeelding verandert nergens | Controleer de regio, exacte bestandsnaam en actieve pakketten. Ga naar een object of scène die die atlas echt gebruikt. |
| Transparantie ziet er anders uit | Bekijk het alfakanaal en de alpha-instelling van het GLB. Controleer het eindresultaat ook in de game, waar het materiaal het mengen bepaalt. |
| Oudere viewport geeft een GLSL-fout | Selecteer één zichtbare mesh met UV's. Kijk onder **Shaders** naar de compilerdiagnose en test eerst het korte fragment hierboven. |
