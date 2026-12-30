# Shader Studio voor Windows en de browser

[English](Shader-Studio.md) · [Studio 1.2.0 installeren](../Studio.md) · [Download voor Windows x64](https://mr-shakos.github.io/SafeHouse/slyforge/#download)

**Begin met een kopie.** Wil je een stijl op je eigen level zien? Open [Luna Notte.slyn](../samples/shader-studio/Luna%20Notte.slyn) en volg stap 1–3. Wil je lampen op een echte kanaalmuur plaatsen? Open [Cinematic v2.slyn](../samples/shader-studio/Cinematic%20v2.slyn) en volg stap 1 en 5–7. Stap 3 legt het testen uit.

| Wat je hebt | Wat je kunt gebruiken |
| --- | --- |
| Studio 1.2.0 voor Windows x64 | Bewerk v1- en v2-projecten met de meegeleverde compiler en test ze met F5. Houd de spelversie en `shaderc_shared.dll` in `WorldEditor` en `GuestRuntime` bij elkaar. |
| Afzonderlijke SafeHouse-installatie | Controleer of de game v2 ondersteunt voordat je een shader vervangt. Oudere Windows-versies zoals `94e3b92` accepteren alleen v1. |
| [Browserlab](https://mr-shakos.github.io/SafeHouse/slyforge/lab/) met WebGL 2 | Bekijk een stilstaand beeld of gebruik een opname. Download je project en open het in Studio voor Windows om het in de game te testen. |

De editor en de game hebben elk hun eigen versienummer. Zoek naar **v2-kopie…** in een v1-project en **F5-opname bewaren…** in een v2-project. Puntlichten, lokale bibliotheken en 3D-LUT’s vereisen elk een spelversie die ze herkent. Bewaar v1 voor een oudere installatie.

## 1. Open een project en koppel je game

1. Kies in Windows Studio **Bestand → Open project of pakket…**. Open een `.slyn` en kies bij de vraag om een bewerkbare kopie een lege bestemming. Houd de hele projectmap bij elkaar.
2. Voor een nieuw ontwerp kies je **Bestand → Nieuwe mod… → Geavanceerd… → Code en HUD → Shader Studio · GLSL**. Open `src/post.frag` voor de regelaars. **Handleiding** opent de hulp. **Shader Studio · Online openen** opent het gepubliceerde lab.
3. Kies voor een echt spelbeeld of F5 **Instellingen → Spelinstallaties…**. Kies onder **Sly 3-speldata** je PAL- of USA-installatie. Ontbreekt die? Gebruik **Opnieuw zoeken** of **Kies uitgepakte spelmap…** met je eigen uitgepakte bestanden.
4. Kies in de browser **Open project** voor een `.slyn`. Met **Project opslaan** download je een bewerkbare kopie. Bewaar die voordat je het tabblad sluit. Een `.sly3mod` is het speelbare pakket.

Eerdere schermafbeeldingen van v1 · [Windows-editor](../media/sly3-shader-studio.png) · [Browservergelijking](../media/shader-lab-11.png)

## 2. Probeer Luna Notte en vergelijk

1. Kies in Studio **Voorbeelden → Luna Notte** alleen als je opnieuw wilt beginnen. Dit vervangt samen de drie GLSL-bestanden en de intensiteit. **Ctrl+Z** herstelt ze. Zet **Intensiteit** op 65% en wijzig **Straal** van 3 naar 4 px.
2. Kies **Beeld** en daarna **Kade** voor de synthetische scène of **Afbeelding…** voor je eigen PNG of JPEG. Sleep de scheiding of gebruik de pijltjestoetsen. **Midden** zet de scheiding op 50%. **Verschil ×4** versterkt rechts de verandering. Houd Shift ingedrukt met de pijltjes om één pixel te onderzoeken.
3. Let bij **Gloeidrempel** en **Gloed** op heldere randen. Probeer **Koele schaduwen** en **Warme lichtpunten** en daarna **Verzadiging**, **Contrast** en **Fijne details**. Herstel één getal met het pijltje of gebruik **Herstel** voor de stijl en intensiteit.
4. Dubbelklik voor een echte opname in **Levels** op een speelbaar level, ga terug naar `post.frag` en kies **Spelbeeld · Venetië** of het getoonde level. Studio gebruikt beeld 120 van een aparte OpenGL-sessie zonder mods. **Opnieuw** maakt een nieuw beeld. **Herstel** haalt een eerdere levelopname uit deze sessie terug.
5. **Spelopname opslaan…** schrijft de originele PNG. **Resultaat opslaan…** schrijft het volledige actuele kleurresultaat uit de eindbuffer. Beide laten de vergelijkingsknoppen weg. Kies in de browser **Gebruik spelopname** en open het origineel om de stijl één keer toe te passen.

**Voorbeelden** biedt ook Origineel, Origineel+, Prestatie, Gebalanceerd, Filmisch, World Real, World Real Extreme, Lantaarn, Inkt en Rimpeling. Gebruik **Vaste tijd** om dezelfde rimpeling te herhalen. Dit zijn kleurstijlen. De aparte menukeuze Filmisch v2 opent een volledig project.

Studio benadert ondersteunde stijlen op de CPU. Lees de status voor je vergelijkt. Gebruik F5 voor eigen GLSL en diepte. Doe dat ook als Studio een vorig resultaat toont. Een schermafbeelding kan de HUD bevatten. Zet bij oudere versies het effect uit en gebruik **Win+Shift+S**.

## 3. Controleer en test in een apart profiel

1. Bewerk `sfShade` in `src/post.frag`. Behoud de regels met `// @sf` voor de schuifregelaars. Gebruik `src/common.glsl` voor hulpfuncties en `src/screen.vert` voor schermcoördinaten. In de browser helpen **Functies** en **Suggesties** bij de code. **Toepassen** of **Ctrl+Enter** ververst WebGL 2.
2. Kies in Studio **GLSL controleren** of **Ctrl+Enter**. Dit toetst de bronregels en compileert Vulkan GLSL 450 naar SPIR-V. Klik op een melding om naar de betrokken regel te springen. Herstel de eerste fout, controleer opnieuw en sla op.
3. Kies **Renderer voor test → OpenGL**. Druk in Studio op **F5**. Controleer de gevraagde rechten en keur alleen een vertrouwde versie goed. Wacht tot **Live game** verschijnt en de renderer de shader bevestigt. Vergelijk dezelfde stijl met de effecten aan en uit. De game past de stijl toe vóór de HUD.
4. Stop met **Shift+F5**. Herhaal met **Vulkan** en controleer de gemelde renderer. **Auto** laat een terugval toe.

### Een shader tijdens het spelen aanpassen

1. Gebruik het meegeleverde Shader Studio-voorbeeld met de oorspronkelijke C++ en rechten. Zet **Live GLSL** aan vóór **F5**. Controleer het pakket en wacht op bevestiging van de renderer. Laat een aangevraagde opname eerst afronden.
2. Verander een instelling en kies **Toepassen**. De editor stuurt de drie shaders samen door. Bij v2 gaan ook `pipeline.json`, de bibliotheken, de kleurtabel en de puntlichten in dezelfde versie mee. Wacht tot de lopende sessie de nieuwe versie bevestigt.
3. Kies **Pakket** om te vergelijken met de goedgekeurde versie. Je bewerkingen blijven in de editor staan. Als je de test afsluit, verdwijnt het tijdelijke profiel.

Start **F5** opnieuw na een wijziging van de intensiteit of als je spelversie geen live wijziging kan bevestigen. Gebruik voor projecten met aangepaste C++ of rechten een gewone F5-test.

### Vergelijk de twee projecten voor Venetië

Open `Samples/shader-studio/Venice Adaptive.slyn` voor de v1-stijl. Vergelijk een zonnig plein met een donkere straat. De shader stemt de kleuren af op de zichtbare lucht en het water.

Open voor v2 `Venice Weather.slyn` in dezelfde map. Zet `rainResponse` in `lib/weather.glsl` op `0`, sla op en test dezelfde regenscène opnieuw met **F5**. Herstel daarna de oorspronkelijke waarde. De andere regelaars zijn `cloudResponse`, `snowResponse` en `flashResponse`. Regen, sneeuw en bliksem reageren op gebeurtenissen in de game. Bij droog weer zie je mogelijk geen verschil.

## 4. Kies een v2-techniek en renderstappen

Kies **v2-kopie…** buiten de bronmap of open [Luna Notte v2.slyn](../samples/shader-studio/Luna%20Notte%20v2.slyn). Vouw **Renderstappen · v2** open. Een nieuwe v2-kopie voegt `src/pipeline.json` toe en begint met de GLSL-stijl, lokale lichten en meerlagige gloed. Kies **Stap toevoegen**, verplaats stappen met de pijltjes en verwijder een vinkje om een stap met behoud van instellingen uit te zetten. Houd minstens één stap actief. De ingeschakelde GLSL-stijl komt altijd eerst. Klap bij **F5** de lijst met spelstappen open om te zien welke actieve effecten spelgegevens nodig hebben.

| Techniek | Wanneer je die gebruikt |
| --- | --- |
| **Origineel raster** | Vergelijk kleur, gloed en lenseffecten. Diepte-effecten blijven uit. |
| **Schermruimte met diepte** | Probeer lokale lichten, omgevingsschaduw, schermreflecties, scherpstelling, atmosfeer en kanaalwater op zichtbare oppervlakken. |
| **Hybride · wereld en scherm** | Voeg **Wereldbelichting** toe om geladen geometrie buiten beeld mee te nemen. |
| **Softwaretracering · BVH** | Test **Wereldbelichting** op de beschikbare driehoeken. Ongeladen gebieden en sommige vervormingen ontbreken. |

**Nieuwe variant…** maakt een apart project voor **Zachte gloed**, **Lantaarnwandeling**, **Lagune** of **Wereldlicht**. De oorspronkelijke techniek, GLSL, debugkeuze en overige instellingen blijven behouden. Controleer de techniek na je keuze. **Oppervlaktematerialen** vereist gekoppelde, compatibele materialen. Bestaande levelinstellingen kunnen de lucht bepalen.

Kies voor een snelle kleurtest **Zachte gloed**, voeg **Kleurcorrectie** toe en wijzig **Belichting (EV)**. Zet **Lenseffecten** als laatste. Begin bij vervorming met 100% totale intensiteit. De lokale bufferkeuze wijzigt het voorbeeld. **Speluitvoer** wordt in de mod bewaard. Kies vóór export **Eindbeeld**.

### Importeer een 3D-LUT

Vouw in Studio **Kleurcorrectie** open en kies **3D-LUT importeren…** of gebruik **Importeer .cube…** in het lab. Kies een SDR-tabel in sRGB als UTF-8-bestand van maximaal 12 MiB met extensie `.cube`, 2–65 punten per as en RGB-waarden van 0 tot 1. Bewaar het origineel. Het project bevat een omgerekende tabel van **9 × 9 × 9** met 8 bits per kanaal. Bevestig de omzetting in Studio.

Vergelijk **3D-LUT mengen** op 0 en 1 en probeer daarna 0,65. Bij nul of uitgeschakelde kleurcorrectie blijft de tabel bewaard. Verwijder die met **×** in Studio of **LUT verwijderen** in het lab. Ongedaan maken herstelt de vorige tabel.

## 5. Leg het echte kanaal vast voor de belichting

1. Heb je Filmisch v2 al geopend? Ga verder met de levelkeuze. Bewaar anders je werk, kies in Studio **Voorbeelden → Filmisch v2 · projectkopie…** en selecteer een nieuwe locatie. Je kunt ook `Samples/shader-studio/Cinematic v2.slyn` uit de installatie openen. Het voorbeeld gebruikt de hybride techniek, 90% intensiteit, elf stappen en negen lampen in wereld **04 · v_canal**.
2. Zoek in **Levels** naar `v_canal`, dubbelklik op **04 · v_canal** en ga terug naar `post.frag`. Kies bij het startpunt voor F5 **Normale levelstart**. **Venetië · vrij rondlopen** start in **03 · v_ext**, een andere wereld.
3. Kies **F5-opname bewaren…**. Geef de `.sfcapture` een nieuwe bestandsnaam in een bestaande lokale map buiten het project. Met **Opname annuleren** trek je de aanvraag vóór het starten in.
4. Druk op **F5**, controleer de rechten en houd de game open tot Studio **Bewaard** meldt. Controleer **wereld 4** en de afmetingen. Stop daarna de test.

Deze test gebruikt de eigen resolutie zonder MSAA of opschaling. Het bestand bevat één beeld vóór de HUD, diepte en ingediende lichten op beeld 87 na de start of een camerawissel. Houd het privé. Een PNG bevat alleen kleur.

**Filmisch v2** werkt op de originele modellen. Gebruik bij een vergelijking hetzelfde level en dezelfde camera. De shader laat de vorm van de modellen intact.

## 6. Plaats één lamp in Studio

1. Open **Lokale lichten → Puntlichten → Nieuw → Uit spelopname…**. Kies bij een bestaande lamp **Positie uit spelopname…**. Laad de `.sfcapture` uit stap 5.
2. Klik op de bestrating naast een muur. Met het toetsenbord verplaats je het kruis met de pijltjes en meet je met Enter of spatie. Houd Shift ingedrukt om sneller te bewegen. Kies een ander oppervlak als je de lucht raakt of de diepte ontbreekt.
3. **Punt gebruiken** neemt de gemeten XYZ in centimeters over. **Lamp gebruiken** neemt het voorstel met de bijbehorende instellingen over, aanvankelijk 50 cm hoger langs Z. Pas **Extra hoogte · Z** aan. Zet **Toon lamp** aan en uit terwijl je straal, vermogen en kleur aanpast. Deze vergelijking toont alleen de diffuse bijdrage van de gekozen lamp. Gebruik F5 voor schaduwen, reflecties en het volledige effect.
4. Controleer de spelwereld en de unieke ID. Probeer een straal van 225 cm, sRGB **255, 140, 75** en een vermogen van **60%**. Kies **Toevoegen aan lijst** of **Lijst bijwerken** en daarna **Toepassen**. **Ctrl+Z** draait de hele toegepaste wijziging terug. De lamp blijft op haar coördinaten als een voorwerp beweegt.
5. Start F5 opnieuw. Vergelijk bij **Lichten in de game** de waarden **Ingediend**, **overloop** en **pixelbijdrage**. Een project kan 128 punten bewaren. Zichtbare lichten delen het budget van de renderer. Is de bijdrage onbekend? Vergelijk **Speluitvoer → Diffuus licht** met **Eindbeeld** in afzonderlijke tests.

## 7. Onderzoek dezelfde opname in de browser

1. Open het v2-project (`.slyn`). Kies in de beeldlijst **Opgenomen buffers… → Opname openen**. Open een `.sfcapture` van maximaal 64 MiB. Vergelijk **Originele kleur**, **Kijkafstand**, **Normalen** en **Opgenomen lampen**.
2. Gebruik voor bewerking **Lokale lichten → Eigen lampen**. Open dezelfde opname en kies **Kies een oppervlak**. Klik op de grond of gebruik de pijltjes en Enter. Kies **Lampen bewerken → Hier toevoegen**. Controleer de gemeten Z en verhoog die desgewenst met 50 cm. Kies **Toepassen**.
3. Vergelijk **Eigen lampen op opname** met **Alleen eigen bijdrage**. **Als kleurbeeld gebruiken** stuurt de originele kleur naar de schuifvergelijking. **Gebruik spelopname** opent een `.sfcapture` ook voor die kleurvergelijking. Voor een kleurbeeld accepteert de browser PNG, JPEG of WebP tot 32 MiB, 4096 pixels per zijde en 8.388.608 pixels in totaal. Bewaar je privébeeld apart van het project.

## 8. Exporteer, activeer en herstel

1. Zet voor v2 **Speluitvoer → Eindbeeld**. Kies **Auteur** om naam en versie te controleren. Bewaar de `.slyn`. Kies in Studio **Mod exporteren**. Gebruik in de browser **Mod downloaden** als die beschikbaar is. Kan het lab alleen het project opslaan? Bouw het dan in Studio.
2. **Bewaar eerst een reservekopie van je actieve `.sly3mod` en `.slyn`.** Noteer de gekozen stijl, intensiteit en instellingen. De zeven meegeleverde shaderprojecten en de Shader Engine-loader gebruiken allemaal `shader-engine`. Kun je het huidige pakket niet herstellen? Annuleer dan de vervanging en test met F5.
3. Sluit de game. Kies in het bedoelde SafeHouse-profiel **Sly 3 → Mods → Importeer mod…** en selecteer de nieuwe `.sly3mod`. Controleer de vervanging, auteur, versie en rechten. Schakel alleen een vertrouwd pakket in. Zodra **Shader Engine** aanstaat, open je **Shaders**. Kies de geïnstalleerde stijl, sla op en start de game. Gebruik later **Shader importeren…** in dat venster om het pakket te vervangen en de nieuwe versie te beoordelen.
4. Kies voor herstel **Shaders → Uit**, sluit de game en schakel de vervanging uit. Importeer je reservekopie opnieuw, beoordeel die en schakel die in. Herstel daarna de oorspronkelijke shaderkeuze en instellingen. Controleer hetzelfde level opnieuw. De geïnstalleerde en draagbare launcher gebruiken aparte profielen.

## 9. Pas het beeld aan via het pauzemenu

Open in een compatibele Windows-spelversie **Pauze → Shader Studio**. Voor de uitgebreide effecten kies je een goedgekeurd v2-pakket. Camera en weergave blijven bereikbaar zonder zo'n pakket. Een v1-stijl behoudt zijn eigen GLSL-functies.

Ga met omhoog en omlaag naar een regel. Gebruik links en rechts voor de waarde. Bevestig om een groep te openen, een keuze te wisselen of een getal terug te zetten op de waarde uit het project. Met Terug ga je één niveau hoger. Hervat het spel om het resultaat in beweging te zien.

| Doel | Waar |
|---|---|
| Vergelijken | **Actieve shader → Effecten tonen** schakelt de geselecteerde stijl tijdelijk uit en aan. Een andere stijl kiezen vergt **Stijl toepassen**. |
| Materiaal en reliëf | **Licht en materialen → PBR en parallax**. De kwaliteitsstand begrenst de sterkte. Reliëf en ruwheid vereisen bijpassende materiaalkaarten. |
| Licht en schaduwen | **Licht en materialen** bevat lokale lampen, omgevingsschaduw, reflecties en indirect wereldlicht. **Renderer en buffers** kiest de techniek. Hybride en BVH gebruiken geladen driehoeken met begrensde dekking. |
| Lucht en mist | **Lucht, mist en water → Lichtstralen** heeft een sterkte en aparte regelaars voor rood, groen en blauw. Eén bewaart de kleur van zon of maan. Voor zichtbare bundels moeten de lichtbron, de openingen en de nevel samenkomen. |
| Water | **Wateroppervlak** en **Onder water en schuim** werken op herkende watervlakken. Ze voegen geen water toe aan een level. |
| Kleur en lens | Regel gloed, kleur, scherpstelling en belichting. Een kleurentabel voeg je eerst in het project toe. |
| Kijkhoek | **Camera en AA → Eerste persoon** volgt het hoofd tijdens gewone verplaatsingen te voet. **Verticale kijkhoek** volgt standaard het spel. De vrije keuze loopt van 40° tot 100°. Specifieke spelcamera’s en een geblokkeerde oogpositie hebben voorrang. |
| TAA of MSAA | Kies bij **Beeldinstellingen** de stand Aangepast. Zet MSAA en opschaling uit voor temporele AA. Stel bij **Camera en AA → AA na het tekenen** de methode in. MSAA blijft een aparte instelling van de renderer. |
| Diepte bekijken | **Renderer en buffers → Bufferweergave** toont de beschikbare tussenbeelden. Kies daarna **Toon eindbeeld**. Deze inspectie wordt niet opgeslagen. |

Gebruik **Opslaan en herstellen → Instellingen opslaan** voor de volgende start. De camera geldt voor dit profiel. De shaderwaarden horen bij die specifieke versie van de stijl. Een ander pakket krijgt zijn eigen afstelling. Het spel bewaart die keuze in `Settings.ini`. De bestanden `.slyn` en `.sly3mod` blijven intact. Gebruik **Wijzigingen terugdraaien** voor de laatst opgeslagen waarden of **Standaardwaarden** en sla opnieuw op voor de projectinstellingen. De gewone beeld- en modkeuzes hebben hun eigen opslag.

## Snel problemen oplossen

| Probleem | Controle |
| --- | --- |
| Regelaar ontbreekt | Open `post.frag`. Herstel de unieke regel met `// @sf` voor die waarde. **Ctrl+Z** draait een wijziging terug. |
| Geen licht op de muur | Controleer wereld 4, een techniek met diepte, **Lokale lichten**, **Diffuse sterkte**, straal en intensiteit. Verhoog Z als het punt onder de bestrating ligt. |
| Opname mislukt | Kies een nieuwe lokale bestandsnaam buiten het project. Gebruik een v2-project en de meegeleverde testomgeving van Studio 1.2.0. Start daarna een nieuwe F5-test. |
| Compilatiefout of bestand te groot | Per shaderbestand en voor `src/pipeline.json` geldt 16 KiB UTF-8 inclusief eventuele BOM. Voor de gecodeerde shadersectie geldt 64 KiB inclusief naam en escape-tekens. In v1 delen `common.glsl` en `post.frag` één lus met een vaste bovengrens van 1–8. |
| Gedeelde functie nodig | Kies in v2 **GLSL-bibliotheken… → Inschakelen → Voorbeeld**. De eerste toepassing maakt een kopie. Gebruik de meegeleverde `glow(rgb)` in `sfShade`. Maximaal acht lokale bestanden delen de limiet van het pipelinebestand. |
| Terug naar v1 | Open je oorspronkelijke v1. Of bewaar v2, verwijder in een werkkopie de puntlichten en de LUT en maak de GLSL zelfstandig. **v1-kopie…** behoudt de drie shaders en de intensiteit, laat de pipeline weg en activeert de GLSL-stijl opnieuw. |
