# Materialen, shaders en texturepacks

Open hierboven **Shader Studio**. Bij een geopend shaderproject ga je naar je eigen bron. Voor een nieuw project kies je **Project → Nieuw shaderproject**. Kies **Lege GLSL**, **Studio Look** of, als het voorbeeld aanwezig is, **Cinematic v2**. De online editor heeft een aparte knop.

## Controleer het effect vóór een speeltest

1. Maak voor deze proef een nieuw shaderproject. Kies in de editor **Voorbeelden → Luna Notte**. Zet de previewtijd vast, kies één stilstaand beeld en verschuif de scheidingslijn om het origineel en het resultaat te vergelijken.
2. Verander alleen de intensiteit van 0% naar 65%. Let op lichte randen en donkere delen. Blijft het beeld gelijk, controleer dan of het GLSL-effect actief is en of de preview je eigen code kan weergeven.
3. Voer de GLSL-controle uit. De compiler controleert de broncode. Beoordeel het spelbeeld in een compatibele SafeHouse-speeltest. Voor effecten die scènegegevens nodig hebben, moet de game draaien.

## Luna Notte bewerken

1. Open je eigen shaderproject via **Ctrl+O** en kies de `.slyn`. Bewaar voor experimenten een kopie. Ga via **Tools → Shader Studio** naar de bron. In het handboek opent de knop **src/post.frag** dit bestand als het in je project staat.
2. Met **Voorbeelden → Luna Notte** begin je opnieuw. Daarmee vervang je samen de drie GLSL-bestanden en de intensiteit. **Ctrl+Z** draait dit in één stap terug. In een bestaand ontwerp kun je de regelaars of getallen aanpassen. Probeer 65% intensiteit en een straal van 4 px. **Herstel** zet alle waarden terug op de beginwaarden van het voorbeeld. De pijl naast een getal herstelt alleen die waarde.
3. **Beeld** vergelijkt de RGB-kleur van een lokale foto, een synthetische kade of een spelopname. Kies bij een gekoppelde installatie **Spelbeeld · Venetië** of de naam van je gekozen level. De meegeleverde OpenGL-runtime maakt een aparte opname zonder mods. De scheiding tussen de beelden staat los van de intensiteit. Met een vaste tijd kun je Rimpeling herhalen. Een opname kan de HUD bevatten. De kleurbenadering herkent de meegeleverde shaders en hun gekoppelde waarden. Test eigen code in de game.
4. Bewerk `sfShade(rgb, uv)` in `post.frag`. Bewaar de `// @sf`-regels voor de gewenste regelaars. Herstel een ontbrekende of dubbelzinnige regel om de bijbehorende regelaar opnieuw te gebruiken. Opmerkingen en andere eigen code blijven behouden wanneer je waarden wijzigt. Hulpfuncties horen in `common.glsl`. Zonder lokale bibliotheken delen beide bestanden één begrensde lus met een vaste grens van 1 t/m 8. Elk bronbestand mag maximaal 16 KiB UTF-8 gebruiken. De gecodeerde shadersectie inclusief naam past in maximaal 64 KiB.
5. Kies **GLSL controleren** of druk op **Ctrl+Enter**. De meegeleverde controle toetst de bronregels en compileert Vulkan GLSL 450 naar SPIR-V in een apart proces. Kies een melding om naar de betrokken regel te springen. Je kunt een lopende controle annuleren of een onvoltooide versie opslaan om later te herstellen.

## Een v2-kopie maken

Kies **v2-kopie…** in de inspector en kies een map buiten het bronproject. SlyForge maakt een apart project en voegt `src/pipeline.json` toe. Dat project gebruikt de pakketsectie `slyforge.shaders.2`. Controleer vóór export of de ontvangende host v2 ondersteunt. Bewaar ook je oorspronkelijke v1-project.

1. Kies de techniek en gebruik **Stap toevoegen**. Kies een stap onder **Lokale kleurreferentie** of **Spelgegevens nodig**. De pijlen verplaatsen een stap. Verwijder het vinkje om de stap uit te zetten en de bijbehorende instellingen te bewaren. Houd ten minste één stap actief. De GLSL-stijl komt altijd eerst als die aan staat. Bij het originele raster blijven diepte-effecten inactief. Voor wereldbelichting is de hybride techniek of softwaretracering nodig.
2. Open **Meerlagige gloed** of **Lokale lichten** om de bijbehorende instellingen te wijzigen. Het pijltje bij een waarde herstelt de standaardwaarde. De straal in de meerlagige gloed staat los van de straal in de GLSL-stijl. **Ctrl+Z** draait ook een wijziging in de volgorde of een wijziging in de JSON terug.
3. Vergelijk de GLSL-stijl, meerlagige gloed, kleurcorrectie en lenseffecten op de lokale kade. Een tussenbeeld na een stap die spelgegevens gebruikt, vereist de game. De bufferkeuze in het voorbeeld geldt lokaal. **Speluitvoer** wordt in de mod opgeslagen. Kies daar **Eindbeeld** vóór export.
4. Kies **Nieuwe variant…** om een ander voorbeeld zoals **Zachte gloed** in een apart project te openen. Je techniek, GLSL, debugweergave en alle niet genoemde instellingen blijven behouden.
5. Kies **v1-kopie…** voor een draagbare versie en lees de melding. Deze kopie gebruikt de drie oorspronkelijke GLSL-bestanden en de intensiteit. Ook een uitgeschakelde GLSL-stijl wordt dan actief. De v2-stappen en de debugweergave blijven in je aparte v2-project. De drie bronbestanden moeten zonder bibliotheken door de v1-controle komen.

## Een 3D-LUT gebruiken

Voeg in v2 **Kleurcorrectie** toe. Vouw de stap open en kies **3D-LUT importeren…**. Gebruik een SDR-tabel in sRGB met 2 tot 65 punten per as, in een UTF-8-bestand van maximaal 12 MiB. Een 1D-curve of een HDR- of logtabel is ongeschikt.

Na bevestiging bewaart SlyForge een verkleinde of vergrote tabel van **9 × 9 × 9** met 8 bits per kanaal in je project. Je originele .cube blijft intact. **3D-LUT mengen** regelt de kleurmenging. Bij nul of zonder de stap blijft de tabel bewaard en heeft die geen effect. Verwijder de tabel met **×** voordat je een v1-kopie maakt. **Ctrl+Z** herstelt de laatste wijziging.

## Puntlichten plaatsen

Open in v2 **Lokale lichten → Puntlichten → Nieuw**. Geef het licht een unieke ID en kies de spelwereld waarin het thuishoort. Vul de positie in centimeters in met Z als hoogte. Kies de straal, sRGB-kleur en het vermogen. **Toevoegen aan lijst** maakt ruimte voor het volgende punt. **Toepassen** schrijft de bewerkte lijst naar je ontwerp. Met **Ctrl+Z** maak je de hele bewerking ongedaan.

Een ontwerp kan 128 punten bewaren. De game berekent per beeld welke lichten binnen het budget passen. Gebruik een techniek met diepte en controleer met F5 in de juiste wereld. Uitschakelen bewaart de punten. Een v1-kopie is pas mogelijk nadat je de punten verwijdert. Bewaar eerst je v2-ontwerp.

Met **Uit spelopname…** kies je één oppervlak in een lokale F5-opname met diepte. Gebruik een eigen .sfcapture. Een PNG of de voorbeeldkade heeft geen bruikbare diepte. Klik op een oppervlak of beweeg het kruis met de pijltjes. Shift versnelt de beweging. Druk op Enter of spatie om te meten. Bij lucht of ontbrekende diepte blijft de keuze uitgeschakeld. **Punt gebruiken** neemt de gemeten positie over. **Lamp gebruiken** neemt het aparte voorstel over, standaard 50 cm hoger. Je kunt de hoogte vooraf en alle coördinaten achteraf aanpassen. **Toepassen** schrijft alleen de puntgegevens naar je ontwerp. Het licht blijft op die vaste positie, ook als het gekozen voorwerp beweegt.

Vink **Toon lamp** aan om je voorstel op de opgenomen geometrie te bekijken. Verander de hoogte, straal, sterkte en sRGB-kleur. Schakel uit om het bronbeeld terug te zien. Alleen het diffuse licht van deze ene lamp wordt lokaal berekend, met de huidige lichtsterkte en shaderintensiteit. Andere lampen, glans, schaduwen, gloed en stijl ontbreken in dit voorbeeld. Controleer het eindresultaat met F5 in de juiste wereld. **Punt gebruiken** bewaart je bestaande lichtinstellingen. **Lamp gebruiken** neemt de voorgestelde positie én instellingen over.

Zet **Geometrieschaduwen** hoger dan nul. Schakel **Wereldbelichting** in met de hybride techniek of softwaretracering. **Lichten in de game** toont maximaal vier schaduwkandidaten per beeld. Als geometrie ontbreekt of de straaltest onvolledig blijft, kan **Contactschaduw** overnemen als die aan staat. Bij **Lampschaduwen · onbekend** ontbreekt de meting per pixel. Een `.sfcapture` bevat geen schaduwmeting.

## Een lokale GLSL-functie toevoegen

Kies in v2 **GLSL-bibliotheken… → Inschakelen → Voorbeeld**. Bij toepassen maakt Studio voor de eerste keer een apart project. De functie `glow` staat in `lib/glow.glsl` en de include komt bovenaan `post.frag`. Roep `glow(rgb)` aan binnen `sfShade`. Je bepaalt zelf waar de functie je kleur wijzigt. Bij een fout opent een klik op de melding de betreffende regel. **Ctrl+Z** na **Toepassen** draait de bibliotheekbewerking inclusief nieuwe includes terug.

Alle bibliotheken zijn tekst in `pipeline.json`. Kies maximaal acht unieke namen met 1 t/m 32 kleine letters, cijfers of `_` en begin met een letter. Het volledige bestand heeft 16 KiB ruimte. Gebruik elke bibliotheek en voeg hem per fase maar één keer in. `common.glsl` en `post.frag` delen één fase. Vermijd cycli. Oudere v2-hosts weigeren deze uitbreiding.

## Testen in de game en terugkeren

Koppel je PAL- of USA-installatie en kies de renderer voor de test. **Auto** behoudt de bestaande terugval. Druk op **F5**, beoordeel de rechten en keur alleen de gewenste build goed. **Live game** toont dat spelvenster. De inspector toont de renderer wanneer de game het effect bevestigt. Vergelijk **Studio Look** en **Uit** onder **Shaders**. De game past de shader vóór de HUD toe. Voor diepte, wereldpositie en de acht lampgegevens van v1 heb je echte spelgegevens nodig.

Gebruik voor v2 de volledige kit met dezelfde gebundelde runtime en shaderc in WorldEditor en GuestRuntime. Start F5 zonder Live GLSL opnieuw na wijzigingen. Het lichtpaneel toont welke lampen de renderer kreeg. Alleen een bekende pixelbijdrage bevestigt dat een licht zichtbaar meeweegt.

Kies **F5-opname bewaren…** als je in het browserlab ook diepte en lampen wilt bekijken. Kies een nieuw lokaal `.sfcapture`-bestand buiten je project. Je kunt de aanvraag nog annuleren vóór de start. Start F5, beoordeel de rechten en houd de game open tot de bevestiging. Deze ene test gebruikt de eigen resolutie zonder MSAA of opschaling. De opname bevat de scènekleur vóór de HUD, de diepte en de lampgegevens van beeld 87 na de start of een camerawissel. Houd dit bestand privé. Open het in het beeldmenu van het lab. Daar zie je een bevroren beeld met afgeleide normaalrichtingen en directe lichtinvloed. Beoordeel het volledige effect in de game.

**Live GLSL** is optioneel voor één F5-sessie. Gebruik de meegeleverde Shader Studio-starter met de oorspronkelijke C++ en rechten. Vink de optie aan vóór de start en controleer de aanvraag. Wacht bij v2 op bevestiging van de pipeline door de renderer en op de eventuele opname. Met een oudere runtime zonder die bevestiging kun je het goedgekeurde pakket via F5 testen. Start F5 opnieuw voor de volgende wijziging.

Met **Toepassen** controleer en stuur je de drie shaders naar het tijdelijke profiel. Bij v2 gaat pipeline.json tegelijk mee, inclusief bibliotheken, kleurentabel en puntlichten. Wacht op bevestiging voordat je verder wijzigt. **Pakket** herstelt de goedgekeurde versie in de game en behoudt je aanpassingen in de editor. Start F5 opnieuw voor een andere intensiteit. Gebruik de gewone F5-test voor andere C++ of rechten. Sluit de game om het testprofiel te verwijderen.

Bewerk auteur en versie via de inspector. Bewaar de **.slyn** om verder te werken op de desktop of in de online editor. **Mod exporteren** bouwt een speelbare **.sly3mod**. Die gebruikt dezelfde plaats `shader-engine` als andere Shader Engine-pakketten. Maak een reservekopie van je huidige pakket en instellingen vóór je een vervanging aanvaardt. Beoordeel en activeer het gewenste pakket in SafeHouse en kies **Studio Look**. Wil je terugkeren, kies dan **Uit**, schakel het nieuwe pakket uit en herstel je vorige pakket en keuze.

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
