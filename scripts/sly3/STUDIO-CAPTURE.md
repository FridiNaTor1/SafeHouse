# Shader Studio · Local capture replay / Lokale opnamen bekijken

## English

A `.sfcapture` holds one recorded Windows view. You can inspect the scene colour before the HUD, distance from the camera, reconstructed normals and the direct influence of the submitted point lights. The replay reads one local file into a separate WebGL 2 canvas. It never runs project code, replaces an edited shader or uploads a frame. Keep game captures private.

1. Use a developer build with a v2 pipeline. Start an isolated single-camera session in a new private output directory. Set `SLYFORGE_STUDIO_LIGHTS=1` and `SLYFORGE_COVERAGE_FRAME=12` to request the thirteenth view after initialization or a cut. Disable MSAA and the independent developer colour graph. The Windows test host must support capture export. An earlier host that only exports coverage masks cannot supply the colour and depth images.
2. Keep `frame-12-lights.json`, `frame-12-colour.png` and `frame-12-depth.png` together under their original names. From the repository root, run the command below in a Python 3.10+ environment with Pillow. The exporter requires a new output file.
3. In the lab's frame menu, open the captured buffers and select your local `.sfcapture`. WebGL 2 and a secure context such as HTTPS or localhost are required. Close the replay to return to the project. Disable the two session variables after capture.

When placing a v2 point light, a selected native surface supplies a world index and a position in whole centimetres. Z is the absolute height. To raise the light 50 cm, add 50 to the selected Z before confirming. The position stays fixed in the world even if you chose a moving object. Sky, synthetic test images and points outside the game bounds cannot supply a position. Check the placement in an isolated F5 test.

The distance preview uses `1 / (1 + distance_cm / 1500)`. Normals are estimated from adjacent depth samples. The light view evaluates direct diffuse irradiance from the recorded tile masks before material colour and blending. Additional contact shadows, specular, scattering, reflections, indirect lighting and the selected artistic look are excluded. Sky and missing depth are black in geometry views. Resolved depth represents only the nearest recorded surface. Use the native game for final validation.

## Nederlands

Een `.sfcapture` bevat één opgenomen Windows-beeld. Je kunt de scènekleur vóór de HUD, de afstand tot de camera, de gereconstrueerde normaalrichtingen en de directe invloed van de ingediende puntlichten bekijken. De browser leest één lokaal bestand in een apart WebGL 2-venster. Hij voert geen projectcode uit, vervangt geen bewerkte shader en verstuurt geen beeld. Houd spelopnamen privé.

1. Gebruik een ontwikkelversie met een v2-pipeline. Start een geïsoleerde sessie met één camera in een lege privémap. Stel `SLYFORGE_STUDIO_LIGHTS=1` en `SLYFORGE_COVERAGE_FRAME=12` in voor het dertiende beeld na de start of een camerawissel. Schakel MSAA en de afzonderlijke kleurengrafiek voor ontwikkelaars uit. De Windows-testhost moet de opname kunnen exporteren. Een eerdere host die alleen de dekkingsmaskers maakt, levert de vereiste kleur- en dieptebeelden niet.
2. Houd `frame-12-lights.json`, `frame-12-colour.png` en `frame-12-depth.png` samen onder hun oorspronkelijke namen. Voer onderstaande opdracht uit vanuit de hoofdmap van het project met Python 3.10 of hoger en Pillow. Kies een nieuwe bestandsnaam.
3. Open de opgenomen buffers in het beeldmenu van het lab en kies het lokale `.sfcapture`-bestand. Hiervoor zijn WebGL 2 en HTTPS of localhost nodig. Sluit het venster om naar je project terug te keren. Wis na de opname de twee sessievariabelen.

Bij het plaatsen van een v2-puntlicht geeft het gekozen oppervlak in een spelopname een wereldnummer en een positie in hele centimeters. Z is de absolute hoogte. Tel bijvoorbeeld 50 bij de gekozen Z op om het licht 50 cm hoger te zetten en bevestig daarna. De positie blijft in de wereld vaststaan, ook als je een bewegend object koos. Lucht, synthetische testbeelden en punten buiten de spelgrenzen leveren geen positie. Controleer de plaatsing in een geïsoleerde F5-test.

Het afstandsbeeld gebruikt `1 / (1 + afstand_cm / 1500)`. De normaalrichtingen zijn afgeleid van aangrenzende dieptemonsters. Het lichtbeeld berekent de directe diffuse belichting via de opgenomen tegelmaskers vóór materiaalkleur en menging. Extra contactschaduwen, spiegelglans, verstrooiing, reflecties, indirect licht en het gekozen stijlprofiel vallen buiten deze weergave. Lucht en ontbrekende diepte zijn zwart in de geometrieweergaven. De diepte bevat alleen het dichtstbijzijnde geregistreerde oppervlak. Controleer het eindresultaat in het spel.

~~~powershell
python -B scripts/sly3/export_studio_capture.py .\capture\frame-12-lights.json .\view-12.sfcapture
python -B scripts/sly3/test_export_studio_capture.py -v
~~~

## Binary format / Binaire indeling

All integers are unsigned little-endian. All vectors and matrices use float32. Maximum 64 MiB total, 4096 per side and 4096 × 2160 pixels in total. The format is fixed-length for a given resolution and lamp count.

Alle gehele getallen zijn unsigned little-endian. Vectoren en matrices gebruiken float32. Maximaal 64 MiB, 4096 per zijde en 4096 × 2160 pixels in totaal. De resolutie en het aantal lampen bepalen de exacte bestandslengte.

| Byte | Type | Field / Veld |
| --- | --- | --- |
| 0 | 8 bytes | ASCII `SFCAP2` + CR LF |
| 8 | u16 | File version / Bestandsversie 1 |
| 10 | u8 | 1 OpenGL, 2 Vulkan, 3 synthetic test / synthetische test |
| 11 | u8 | 1 scene-pre-HUD, 2 synthetic plane / synthetisch vlak |
| 12 | 5 × u32 | Width, height, world, world serial, frame / Breedte, hoogte, wereld, wereldnummer van de sessie, beeld |
| 32 | 4 × u16 | Capacity, submitted N, reversed RGB24 code 1, reserved zero / Limiet, ingediend N, omgekeerde RGB24-code 1, gereserveerd 0 |
| 40 | 2 × u32 | Colour and depth byte counts / Aantal bytes kleur en diepte |
| 48 | vec3 | Camera eye / Camerapositie in cm |
| 60 | u32 | Header size / Headerlengte 192 |
| 64 | mat4 | World to clip / Wereld naar clip, GLM column-major |
| 128 | mat4 | Clip to world / Clip naar wereld, GLM column-major |
| 192 | N × 36 bytes | u32 ID, vec4 xyz + radius in cm, vec4 linear RGB + power / ID, plaats en straal in cm, lineaire RGB en vermogen |
| + | 144 × uvec4 | 16 × 9 tiles, first row at bottom, bit i for slot i / 16 × 9 tegels, eerste rij onderaan, bit i voor invoer i |
| + | 4 bytes/pixel | RGBA8 top-down, alpha 255 / RGBA8 van boven naar beneden, alfa 255 |
| + | 3 bytes/pixel | RGB24 top-down, reversed Z / Van boven naar beneden, omgekeerde Z, `(R+256G+65536B)/16777215` |
| + | 32 bytes | SHA-256 of preceding bytes / SHA-256 van alle voorgaande bytes |

The host binds the PNG files to the same diagnostic record through their file SHA-256 values. The exporter rejects mismatched names, hashes, dimensions, PNG metadata, matrices and tile masks. Only typed fields and raw pixels are retained. The final checksum detects corruption. The container has no signature and cannot establish authorship.

De host koppelt beide PNG-bestanden via hun SHA-256 aan hetzelfde meetrecord. De export weigert afwijkende namen, hashes, afmetingen, PNG-metadata, matrices en tegelmaskers. Alleen vastgelegde velden en ruwe pixels blijven bewaard. De laatste controlesom detecteert beschadiging. Het bestand is niet ondertekend en kan de maker niet bewijzen.
