# Modellen, personages en voertuigen

SlyForge Studio voor Windows opent zelfstandige glTF 2.0-bestanden (`.glb`). Je bekijkt geometrie, UV's en albedo in de assetbibliotheek en plaatst modellen in een bewerkbare projectscène. De SDK bewaart de GLB en zijn plaatsing in je `.slyn`. Voor een nieuw speelbaar personage, voertuig of object in Sly 3 is een afzonderlijke koppeling met de SafeHouse-runtime nodig.

## Bouw een blok en controleer de afmetingen

1. Open **Modelbouwer** vanuit dit hoofdstuk. Een nieuw model begint leeg. Voeg een blok toe en selecteer het. Vul in de Inspector de afmetingen in meters in.
2. Breng het model in beeld. Draai eromheen om alle zijden te bekijken. Verander één afmeting en controleer met **Ctrl+Z** of je de oude waarde terugkrijgt.
3. Bewaar je model in een project. Sla het project op, open het opnieuw en controleer de afmetingen. Zo weet je dat de wijziging bewaard is.

**Voor een speeltest** — Open een ondersteund voertuig- of objectvoorbeeld en bewerk het gekoppelde model. Een losse GLB in de projectscène heeft nog geen spelkoppeling. [Kies een voorbeeld en test de bediening](./GameSamples.nl.md).

## Een pose, animatie of materiaal bewerken

Open **Animatiestudio** en kies een bron. Gebruik een GLB uit je project of kies een personage of object uit gekoppelde gamegegevens. Om sleutelframes te bewerken kies je een model met een skelet en een clip. Controleer de bestandsnaam en clip voor je begint. Een statisch model kun je ook zonder animatiespoor bekijken.

1. Kopieer de clip om het origineel te behouden. Kies een gewricht in de 3D-weergave of zoek links op naam. Draai de camera met de rechtermuisknop en zoom met het wiel.
2. Kies een tijdstip op de tijdlijn. Kies lokale positie, rotatie of schaal. Wijzig de drie assen en werk het sleutelframe bij. Sleep een ruitje om het tijdstip te veranderen. Speel de clip in een lus om de tussenliggende poses te controleren.
3. Pas de basiskleur aan via het materiaal. Draai de wijziging terug als meerdere onderdelen hetzelfde materiaal gebruiken. Exporteer een aparte GLB of bewaar het model in je project en sla het project op.

Voor een losse GLB regel je zelf wanneer de clip afspeelt. Kies voor het vervangen van een bestaande spelanimatie de bron uit je eigen spelgegevens.

## Een bestaande animatie vervangen

1. Kies **Animatiestudio → Spelpersonages → Alle animaties…**. Zoek op personage, level of ASEG-nummer. Controleer de spelversie, het level en de outfit. Voor losse objecten gebruik je **Losse objecten**. Sommige brongegevens zijn alleen te bekijken.
2. Open een gekoppelde clip en pauzeer op de gewenste tijd. Sleep een gewricht in de 3D-weergave. Met **Vrij** beweeg je parallel aan het scherm. **X**, **Y** en **Z** beperken de verplaatsing tot één as. Kies **Draai · R** om de botlengte te behouden. Sleep bijvoorbeeld de elleboog om de schouder te draaien. De onderarm en hand volgen. Alleen de schouder krijgt een rotatiesleutel. Dit vereist twee direct verbonden botten. Druk opnieuw op **R** voor vrij slepen. Met **Auto-key** leg je de wijziging vast zodra je loslaat. Zonder Auto-key bekijk je eerst de pose en druk je op **I** om de sleutel te plaatsen.
3. **Bereik** staat op **1 sleutel**. Kies bijvoorbeeld **±200 ms** voor een vloeiendere beweging. De wijziging is het grootst op de gele lijn en loopt aan beide kanten af tot nul. Dat werkt alleen op vloeiende sporen. **Ctrl+Z** herstelt het hele gebaar. Controleer vóór en na de bewerking hoe de beweging overgaat in de omliggende poses.
4. Met **Ctrl+S** bewaar je je werk als `.slyn`. Open dit project later opnieuw met dezelfde spelgegevens. **Ctrl+Shift+S** maakt een nieuwe projectkopie in deze editor.
5. Met **Ctrl+E** exporteer je de huidige clip als `.sly3mod`. Met **Ctrl+Shift+E** bundel je 2 tot 64 clips van één personage. Controleer welke edities en welke versie van Motion Overlay het pakket nodig heeft. Open het bestand in SafeHouse via **Mods**, bekijk de inhoud en kies zelf of je de mod inschakelt. Speel de situatie die de originele animatie gebruikt.

De duur, de botstructuur en de koppeling aan het personage moeten behouden blijven. De editor toont de reden wanneer export niet beschikbaar is. Houd het bij maximaal 512 gewijzigde sporen en 16.384 sleutels per clip. Schakel het pakket uit om de oorspronkelijke beweging terug te krijgen.

## Begin met de havendemo

1. Kies **Project → Modvoorbeelden → Werkplaats aan de kade**. Bewaar je kopie als `Haven.slyn`.
2. Open **Projectscène**, selecteer de havendeur en wijzig de X-positie. Met **Pas toe** in de Inspector verplaats je dit exemplaar.
3. Kies **Model bewerken…** om de vorm te veranderen. Bewaar het model in het project. De wijziging verschijnt bij elk exemplaar van dat model.
4. Sla op met **Ctrl+S** en open het project opnieuw om vorm en plaatsing te controleren. Wil je een deur in Venetië vervangen? Gebruik het voorbeeld **Deur van de havenpost**.

## Van Blender naar de SDK

1. Open je eigen model in Blender of begin met `docs/SlyForge-Design-Kit/assets/models/hanging-banner.glb` uit de SDK-bronmap. Pas de vorm in **Edit Mode** aan. Geef een getextureerd model een UV-layout en verbind een PNG of JPEG via **Image Texture** met **Base Color** van **Principled BSDF**. De ontwerpkit heeft hiervoor bijvoorbeeld `purple-fabric-albedo.png`. Sla die afbeelding bij je Blender-project op.
2. Selecteer het model en, als je model een rig heeft, de bijbehorende armature. Kies **File → Export → glTF 2.0**, **glTF Binary (.glb)** en **Selected Objects**. Houd de glTF-uitvoer op **+Y Up**. Controleer de schaal in meters en gebruik een ingebedde PNG of JPEG. Bewaar ook je `.blend` om de mesh, rig of materialen later te wijzigen. [Blender-handleiding voor glTF](https://docs.blender.org/manual/en/latest/addons/scene_gltf2.html)
3. Kies in de SDK **Tools → Modellen en materialen → Importeer GLB…**. Een geslaagde import kopieert de originele GLB naar `assets/models/` in het project en plaatst hem op de oorsprong. Bekijk in de assetbibliotheek **Materiaal en UV** voor de albedo en **Onbelicht** voor een weergave zonder de previewbelichting. Gebruik **Wireframe** om de driehoeken te controleren.
4. Bewaar elke goedgekeurde versie met een duidelijke bestandsnaam. Als je de vorm of UV's in Blender wijzigt, exporteer je opnieuw en importeer je die versie als nieuw asset. Voor dezelfde plaatsing neem je de waarden uit de vorige scène-instantie over.

De GLB-preview leest de actieve glTF-scène en gebruikt de lokale knooppunttransformaties. Voor import in een project moeten de buffers en afbeeldingen in het GLB-bestand zitten. De limiet voor een GLB is 128 MB. [Native GLB-lezer](../../native/SlySdk.Native/GltfModels.cs) · [glTF 2.0-specificatie](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html)

## Bewerk een projectmodel

Selecteer in **Projectscène** een object uit de Modelbouwer en kies **Model bewerken…**. Typ bij de Canal Coupe `steering_column` in **Zoek onderdeel** en klik op **Focus**. **Isoleer** verbergt de andere onderdelen tijdens het bewerken. **Kader alles** brengt ze terug in beeld. Sleep met de rechtermuisknop om de camera te draaien. Zoom met het muiswiel.

- **Verplaats (W)** laat je een onderdeel verslepen. Pak een gekleurde pijl voor één as. Met **Draai (E)** sleep je aan de gekleurde ringen. Met **Schaal (R)** sleep je een vierkantje langs een lokale as. Sleep het midden om alle afmetingen evenredig te wijzigen. Gebruik **Afmetingen (m)** in de Inspector voor exacte maten.
- Met **Pivot (P)** sleep je het gouden draaipunt zonder het onderdeel te verplaatsen. Rechtsklik op een zijde en kies **Plaats hier het draaipunt**, of selecteer eerst een punt en kies **Plaats op punt**. Draai het onderdeel om het resultaat te controleren.
- Met **Punt (V)** verplaats je één hoekpunt. Rechtsklik op de mesh om een punt toe te voegen of de dichtstbijzijnde driehoeksrand te splitsen. Met **Zijde (B)** licht de volledige zijde op. Sleep een vlakke zijde loodrecht naar buiten of binnen. Kijk je recht op de zijde, sleep dan omhoog om ze uit te trekken. Geef in de Inspector een exacte afstand of insprong in procent op. Spiegelen en normalen omkeren gelden voor het hele onderdeel.
- Bij **Koppelpunten** verplaats je het gekozen koppelpunt met de pijlen. Met **Selecteer (Q)** kies je weer onderdelen. **F** zet het gekozen onderdeel centraal, **I** schakelt isolatie in of uit.
- Houd **Shift** vast voor kleine bewegingen. Met **Ctrl** schakel je tijdelijk tussen vrij slepen en vaste stappen. Kies de afstand naast **Stappen**. Rotatie gebruikt stappen van 15° en schaal 10%. **Esc** annuleert een sleepbeweging, **Ctrl+Z** maakt een bewerking ongedaan en **Ctrl+Y** herhaalt ze. **Ctrl+D** maakt een kopie en **Delete** verwijdert het onderdeel.

Kies **Bewaar in project** om de bewerkbare onderdelen en de GLB samen te bewaren. Sla daarna ook het project op in het hoofdvenster. Een geïmporteerde GLB zonder bron uit de Modelbouwer kun je nog in de scène plaatsen. Bewaar het oorspronkelijke ontwerpbestand om de mesh te bewerken.

## Bouw een bestuurbare auto

1. Kies **Ctrl+N → Alle sjablonen → Voertuigen → Eigen bestuurbaar voertuig**. Open **Model bewerken** in het projectoverzicht. De Canal Coupe heeft een open interieur met twee stoelen en afzonderlijke carrosseriedelen. Voor een eigen C++-project zonder voertuig kies je **Project → Nieuwe C++-mod** of **Ctrl+N → C++-mod**.
2. Gebruik voor een eigen model `chassis`, `wheel_front_left`, `wheel_front_right`, `wheel_rear_left` en `wheel_rear_right`. Plaats elk wiel rond zijn as en schakel **Behoud onderdelen en draaipunten** in. Rechtsklik op de GLB in **Assets** en kies **Maak bestuurbaar voertuig**. De game gebruikt de afmetingen van de GLB in meters voor de deelschaal, wielbasis en carrosseriebotsing.
3. Maak bij **Koppelpunten** een zitpunt `driver_seat` en interactiepunt `driver_entry` naast de bestuurdersdeur. Koppel de bestuurdersdeur in **Deuranimatie** aan `left_door_hinge`. Plaats optioneel `driver_handle` op de deurklink. Plaats `driver_left_grip` en `driver_right_grip` als interactiepunten op het stuur, aan de linker- en rechterhand van de zittende Sly. Geef de koplampen de punten `headlight_left` en `headlight_right`, met lokaal +Z naar voren. Stel rijgedrag, volgcamera, koplampen, zinken en schade in bij **Voertuiginstellingen**.
4. Open **Testwereld**. Druk tijdens het rondlopen standaard **L3 + R3** voor het voertuigmenu en bevestig met **Kruis**. Bij de bestuurdersdeur toont de game de knop voor instappen. Tijdens het rijden toont de game de knop voor uitstappen. Het icoon volgt de ingestelde invoer en de tekst volgt de speltaal. **F5** kan het project ook in een origineel speelbaar level testen.
5. Gebruik **Ctrl+S** voor het bewerkbare project en **Exporteer mod** voor het pakket dat SafeHouse uitvoert. Het pakket bevat de GLB, koppelpunten, deurclips en runtime-instellingen. Het personage gebruikt ondersteunde spelclips voor zitten en uitstappen.

## Vervang een statisch spelmodel

1. Koppel op **Start** een SafeHouse-installatie met een runtime die Sly 3-modelimport ondersteunt. Open in **Projectverkenner → Werelden → Levels** een level en kies **Objecten**.
2. Selecteer een compatibel **ALO**-object. In PAL kun je in `v_ext` zoeken naar OID `137905` en de bron `v_door_apt` kiezen. Bij een gedeelde bron ziet elk exemplaar in die wereld de modelwissel.
3. Kies **Importeer GLB…** onder **Statisch model vervangen**, of kies een model uit je project en klik **Koppel projectmodel**. Gebruik een zelfstandige GLB van maximaal 32 MiB en 32.768 driehoeken, zonder skelet, animatieclips of morph targets. De vervanging gebruikt een geschikt bestaand materiaal en behoudt de oorspronkelijke botsing.
4. Sla op als `.slyn`. Gebruik **Playtest (F5)** of **Exporteer wereldmod…**. SafeHouse schrijft de nieuwe geometrie naar een afzonderlijk wereldonderdeel in de `.sly3mod`. Met **Wis modelwissel** verwijder je de koppeling uit het project. De geïmporteerde GLB blijft beschikbaar.

### Bewerk een model vanuit de 3D-editor

Rechtsklik op een origineel statisch object in de levelhiërarchie en kies **Bewerk statisch model in SlyForge**. De SDK opent een GLB-projectkopie met de originele geometrie en textuur. Bewerk de UV’s of werk verder op die kopie. Kies daarna via rechtsklik op het model **Gebruik geometrie in level**. De 3D-weergave toont hetzelfde object met de gewijzigde geometrie.

Deze route is beschikbaar voor ondersteunde statische objecten met één gameshader. De game behoudt bij import de oorspronkelijke botsing en het materiaal. Druk op **Ctrl+S** en kies **Exporteer mod** om de levelwijzigingen in het pakket op te nemen.

## Texturen vinden en aanpassen

Open **Assets → Textures**. Kies **Model** voor afbeeldingen per onderdeel, **Mod** voor je eigen PNG’s en **Spel** om alle speltexturen te doorzoeken. Zoek in **Model** op de naam van een onderdeel. Gebruiken meerdere onderdelen dezelfde afbeelding, kies dan het gewenste onderdeel naast de voorvertoning.

1. Open **Mod** en selecteer een eigen textuur of kies **Importeer PNG**.
2. Open **Kleuren en alfa**. Pas rood, groen, blauw, dekking, helderheid of contrast aan. Bekijk afzonderlijke kanalen of vergelijk met het origineel.
3. Bewaar onder een nieuwe naam. Je krijgt een aparte 8-bits RGBA-PNG in het project. De oorspronkelijke afbeelding en bestaande koppelingen blijven behouden. De bewerkingsgeschiedenis blijft beschikbaar tot je het venster sluit.
4. Kies **Gebruik op model**, selecteer je onderdeel en klik in **Materiaal** op **Gebruik op onderdeel**. Bewaar het model en het project. Een nieuwe kopie in de bibliotheek verandert het model pas als je ze toewijst.

## Een textuur op een model plaatsen of verschuiven

Kies **Assets → Modellen** en selecteer het model. Open **Materiaal en UV** en kies het materiaal dat je wilt aanpassen. Schakel **UV op albedo** in om de driehoeken op de afbeelding te zien.

Rechtsklik op de UV-preview en kies **UV bewerken…**. Versleep de mapping of stel positie, schaal en rotatie numeriek in. Met **Pas UV's toe** bewaar je de bewerking van dat materiaal in het projectmodel. Gebruik **Vervang PNG…** voor een gewijzigde textuur. Toont een uitgepakte OBJ een effen kleur, zoek dan de atlas in **Textures** en rechtsklik op het model en kies **Maak bewerkbare modelkopie**. Gebruik **Vervang PNG…** op de kopie. Ook een OBJ zonder materiaalverwijzingen kan UV-coördinaten bevatten.

## Skeletten en personages

Bewaar in Blender de armature, skin weights en animatieclips samen met de mesh. Geef clips en joints stabiele namen. Houd bij het aanpassen van een model dat al een rig heeft de bestaande jointhiërarchie en de rusthouding aan. Controleer daarna in Blender of de gewijzigde mesh goed vervormt tijdens een clip.

1. Kies **Assets → Personages** met PAL of USA als gekoppelde installatie. De lijst gebruikt originele personagerecords uit de geïnstalleerde werelden. Een lokale 3D-export krijgt een modelpreview. Bij een bronrecord zie je de wereld, groep, klasse en het OID. Open met PAL bijvoorbeeld **Sly Cooper** als zijn lokale export beschikbaar is. Gebruik **Projectbestanden** voor een eigen GLB met een skelet en clips.
2. Rechtsklik op het model en kies **Open animatie-editor**. Op het lokale PAL-model van Sly zijn **Rennen · lage input** (`ASEG307`) en **Rennen · hoge input** (`ASEG308`) de originele rencycli. Gebruik afspelen, pauzeren of herhalen. Sleep de tijdschuif om een pose te bekijken. Met **Skelet** zie je de botten meebewegen. Selecteer in de inspector een bot om de tijden van zijn sleutels op de tijdlijn te zien.
3. Kies een bot met **Positiesleutels** en selecteer een bestaande sleutel. De preview springt naar het exacte tijdstip. Wijzig de lokale X-, Y- of Z-positie en kies **Pas sleutel toe**. Speel de gewijzigde clip af om de vervorming te controleren. **Herstel origineel** zet die sleutel terug naar de waarden van de oorspronkelijke clip.
4. Kies **Ruststand** om de basispositie van een bot te wijzigen. Gebruik **Pas botpositie toe** om de wijziging op te slaan. In een ondersteund GLB-animatiekanaal kun je positie-, rotatie- en schaalsleutels bewerken. Sla het project op als `.slyn` of kies **Exporteer model als GLB…** om het model met zijn aangepaste clip in een andere editor te openen.

### Je bewerkte skelet in de game testen

1. Selecteer in een klassiek project je eigen GLB, vink **Skelet** aan en kies **Ruststand**. Kies een bot dat de mesh vervormt, verander de positie en klik op **Pas botpositie toe**. Bij een origineel spelmodel maakt de SDK een projectkopie.
2. Hou het model geselecteerd. **Pose in testwereld** toont het op de testvloer. **Test pose (F5)** start standaard op straat in Venetië. Schakel **Build → Vrij rondlopen in Venetië (F5)** uit voor de normale levelstart. Beide testen werken met een tijdelijke kopie. Vink **Skelet** uit om weer je gewone project te testen.
3. Kies **Pose koppelen aan mod…**, laat **Vaste GLB-pose** aangevinkt en kies **Pas toe in project**. Bewaar het project. De volgende export bevat je gekoppelde model. Ontkoppel het via **Speelbaar model → Gebruik origineel**.

Heeft je GLB animatieclips, kies dan een frame op de tijdlijn. De test pauzeert de clip en neemt die houding over. **Frame als pose koppelen…** maakt een apart projectmodel. De animatiesleutels blijven in het bronmodel staan.

Deze optie vervangt het uiterlijk van de speler in een geschikte runtime. Je behoudt de originele besturing, botsing en HUD. De vaste pose gebruikt de botstructuur van de GLB en blijft tijdens het lopen gelijk. Een besturingsbot zonder invloed op de mesh of onderliggende botten geeft soms geen zichtbaar verschil. Kies voor de oorspronkelijke animaties een passend Sly-skelet en vink **Vaste GLB-pose** uit. Dit werkt in klassieke projecten. C++-WASM-projecten hebben hun eigen testprocedure.

Met **Test Sly in de game** open je het originele trainingslevel met de besturing van de gekoppelde SafeHouse-installatie. Sly 3 mengt de twee rencycli op basis van bewegingsinput. De animatie-editor toont één clip tegelijk.

De preview ondersteunt glTF-kanalen voor positie, rotatie en schaal met `LINEAR` of `STEP`. Voor een aangepaste animatie in de game is een koppeling met de Sly 3-runtime nodig.

De SDK leest de lokale PAL-catalogus in `%LOCALAPPDATA%/SlyModTools/PAL Catalog`. `Build-LocalPalCatalog.ps1` gebruikt je lokale SafeHouse- en Sly3Recomp-bronnen, PAL-data, MSVC en de lokale Python-textuurdecoders. De personages en clips die je ziet, hangen af van de exports in je eigen catalogus. [Lokale PAL-catalogus bouwen](../../tools/Build-LocalPalCatalog.ps1)

## Schepen, kanonnen en losse objecten

Maak je eerste eigen boot als een projectasset. Bouw in Blender de romp, het dek, de mast en twee kanonnen als aparte meshonderdelen. Zet de oorsprong van de romp op de gewenste plaatsingshoogte. Voor een afzonderlijk te bewegen kanon plaats je de oorsprong op zijn draaipunt en exporteer je het ook als aparte GLB. Importeer de romp en kanonnen afzonderlijk als je hun plaatsingen onafhankelijk wilt aanpassen in de SDK. Controleer de verhoudingen door ze naast de kist in de havendemo te zetten.

Open voor vergelijking **Projectverkenner → Werelden → Levels** met een gekoppelde SafeHouse Sly 3-installatie. Zoek naar de piratenwerelden `p_ext`, `p_at_sea`, `p_dive` en `p_island_map` als die in je installatie staan. Open **Objecten** en filter op de naam, groep of klasse die de installatie weergeeft. Noteer de wereldcode, groep en object-ID van een bestaand schip. De index in de SDK is alleen-lezen.

In de SafeHouse-bron beschrijft `Sly3-Release/game/ship3.h` zeilschepen als klasse `0x58`. In `Sly3-Release/game/ship3.cpp` staan ook dekkanonnen, hun loopmondingen, besturing en gevechten. Roeiboten hebben een eigen klasse `0x53` in `Sly3-Release/game/rowboat3.h`. Een GLB-mesh uit je eigen project krijgt pas vaargedrag als een runtime-integratie het model verbindt met een passende gameklasse, objectreferenties, botsing en gedrag. Geef de visuele onderdelen duidelijke namen zodat je de juiste koppelingen later kunt controleren.

## Controleer wat je exporteert

**Build → Valideer project** controleert de Lua-/JSON-syntaxis en of de GLB's van de scène in het archief zitten. **Exporteer SDK-projectpakket** deelt het resultaat als ZIP met de SDK-bronbestanden en plaatsingen. Gebruik **Textures → Exporteer texturepack…** voor een door een passende SafeHouse Sly 3-build laadbare texturevervanging. [Modpakketformaat](../../docs/package-format.md) · [Materialen en texturepacks](./Shaders.nl.md)

Deze PowerShell-opdracht leest de objecten uit `Harbor.slyn`. Pas het pad aan naar de map waar je het project hebt opgeslagen.

```powershell
Add-Type -AssemblyName System.IO.Compression.FileSystem
$project = (Resolve-Path -LiteralPath '.\Harbor.slyn').Path
$archive = [IO.Compression.ZipFile]::OpenRead($project)
try {
    $reader = [IO.StreamReader]::new($archive.GetEntry('data/NativeScene.json').Open())
    try { $scene = $reader.ReadToEnd() | ConvertFrom-Json }
    finally { $reader.Dispose() }
    $scene | Select-Object Name, Asset, @{Name='Scale'; Expression={$_.Place.Scale}}
}
finally { $archive.Dispose() }
```

### Problemen oplossen

| Symptoom | Controle |
|---|---|
| Scène leeg na import | Kies **Kader alles**. Controleer of de Blender-export de gewenste mesh in de actieve scène bevat en driehoeksgeometrie exporteert. |
| GLB klaagt over een externe buffer of afbeelding | Exporteer als **glTF Binary (.glb)**. Gebruik ingebedde PNG's of JPEG's en houd het bestand onder 128 MB. |
| **Geen UV-coördinaten** of effen materiaal | Controleer de UV-layout, gekozen UV-set en **Base Color**-verbinding in Blender. De ongebruikte afbeeldingsbestanden uit de voorbeeldbibliotheek veranderen een GLB pas als je ze aan zijn materiaal koppelt. |
| Personage staat stil | Controleer de clip in Blender. De native SDK toont de bestaande statische geometrie. |
| Demo-asset laat zich niet als origineel schip gebruiken | Vergelijk model en objectklasse in de wereldindex. Voor varen, botsingen en kanongebruik moet de runtime het visuele model aan gameplay koppelen. |

## Een lokale PAL-mesh plaatsen

Kies **Assets → Meshes → Lokale PAL-meshexports**. Zoek op een modelnaam of wereldcode, bijvoorbeeld `v_door_apt` uit `v_ext`. Met **Voeg toe aan scène** maakt de SDK een GLB-kopie in je project, met de oriëntatie en schaal van de projectscène. De OBJ-bron blijft beschikbaar in de exportmap. Deze bron levert statische geometrie en eventuele UV’s. Voor speltexturen, geanimeerde rigs en vervanging in het originele level zijn afzonderlijke assets of SafeHouse-ondersteuning nodig.
