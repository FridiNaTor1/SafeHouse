# Werelden en native mapwijzigingen

## Van inventaris naar scène

1. Druk op **N** om de inventaris onder het level te openen of te sluiten. Sleep de rand boven de inventaris om de hoogte aan te passen. Dubbelklik op de rand voor de standaardhoogte.
2. Kies links een categorie. **Origineel** toont wat in dit level beschikbaar is. **Custom** toont eigen kopieën en prefabgroepen. Zoek op naam of nummer. Laat de muis op een tegel staan voor de grote voorvertoning. Kies **Klein**, **Normaal** of **Groot** naast de rasterknop. Op een smaller scherm staat die keuze onder het vergrootglas of **?**.
3. Klik op een object om de bron te bekijken. Sleep het naar een oppervlak voor een kopie. Klik op een materiaal of textuur om het bijbehorende model te vinden. Een sjabloon kan in de inventaris staan zonder al in de wereld geplaatst te zijn.
4. Gebruik **Q** voor selecteren, **W** voor verplaatsen, **E** voor draaien, **R** voor schalen en **F** om de selectie in beeld te brengen. Houd rechts ingedrukt en gebruik **WASD** om rond te vliegen. **F11** vergroot de editor.
5. Kies een pad in de scèneboom of de inventaris. Volg de pijlen vanaf het groene beginpunt. Kies **Punten bewerken** in de inspector en versleep een punt. **Ctrl+Z** maakt de bewerking ongedaan.

### Eén specifiek exemplaar vinden

Zoek in de scèneboom op naam of nummer, bijvoorbeeld **9143** in Venetië. Klap **Vorm #9143** open. De naam van het bovenliggende object helpt je de juiste vorm te kiezen. De volgnummers onderscheiden de exemplaren in de lijst. Houd de muis op een regel voor details. Bij grote groepen kun je per reeks van acht door de exemplaren bladeren.

Een vorm bakent een gebied af. Een pad heeft bewerkbare punten. Beide kunnen een pictogram hebben zonder eigen 3D-model. De inventaris verschilt per level.

## Water, lucht en mist in de preview

Kies **Water**, selecteer een oppervlak en klik op **Op dit water**. Kies **Nieuw vlak** voor een vrij effect. Eén rechthoekig effect per level ondersteunt onder meer kleur, golven, reflectie en schuim. De fysieke stroming van een bestaand watervlak heeft aparte bediening. Een nieuw visueel vlak geeft geen extra botsing of drijfkracht.

Kies **Lucht** voor wolken, maan en maanlicht. Via **Lucht van ander level** kies je eerder toegepaste luchtinstellingen uit hetzelfde project en dezelfde editie. De lokale mist en het water blijven behouden. Onder **Mist** regel je onder meer dichtheid, dekking en hoogte.

Klik op **Toepassen** en sla het project op met **Ctrl+S**. Deze visuele instellingen werken in de 3D-editor en via **F5** in de bijbehorende Studio-runtime. Ze maken geen deel uit van de gewone levelpatch in een .sly3mod.

## Oefenen in de vlakke testwereld

Gebruik **N** en wissel van categorie met **Tab**. Zoek met **Ctrl+F**, kies met de pijltjestoetsen en bevestig met **Enter**. Beweeg de camera met de muis en **WASD**, ga omlaag of omhoog met **Q/E** en draai het item met **R**. Klik om te plaatsen. **Ctrl+Z** verwijdert de laatste plaatsing. **F** wisselt tussen bouwen en spelen. Plaatsingen verdwijnen na afloop van de testsessie.

Open **Project → Spelvoorbeelden → C++-mods → NPC Arena** om het gedrag van een eigen helper en een baas te wijzigen. Het voorbeeld bevat de modellen, de broncode en de headers npc.h en boss.h.

## Bewakers, botsingen en interacties

Kies **Tools → Levelobjecten bewerken**. Open een level in 3D en filter op categorie, naam of object-ID. Dubbelklik om de selectie in beeld te brengen. Je bewerkt een werkkopie. Controleer eerst het objecttype en of het bronrecord gedeeld is.

- Pas bij een ondersteunde bewaker de gezondheid of vijandigheid aan. Verplaats hem met een verschuiving in centimeter. Ongedaan maken en opnieuw uitvoeren werken in de 3D-editor.
- Botsing is schakelbaar bij zelfstandige objecten met één ondersteunde botsingsvorm. Het zichtbare model vertelt je niet welke botsingsgegevens beschikbaar zijn.
- Dupliceer een gedeelde interactie eerst. Koppel de onafhankelijke kopie aan een bestaande taak en kies de nieuwe status. Dit kan de voortgang van een missie wijzigen.

Bewaar en heropen je project. Controleer het problemenpaneel, ook op waarschuwingen die al voor je wijziging bestonden. Een nieuwe groep kan `Groups.bin` vereisen. De C++-export voor levels verwerkt alleen ondersteunde wijzigingen aan `Objects.bin`. Bewaar overige wijzigingen in een wereldproject.

## Bewerk een level in de 3D-editor

1. Kies op **Start → Gamegegevens** de map met `extraction_manifest.json`. Je kunt de volledige PAL- of USA-extractie van een andere pc kopiëren. SlyForge laadt zijn eigen editorbibliotheek en leest de spelmap rechtstreeks.
2. Selecteer een level onder **Projectverkenner → Werelden → Levels**. De 3D-editor opent direct. Klik op een object om het te selecteren. Houd de rechtermuisknop ingedrukt en vlieg met WASD. Gebruik W, E of R om de selectie te verplaatsen, draaien of schalen. Gebruik F om de selectie te kaderen. **Levels** brengt je terug naar de levellijst. Kies **Vergroot editor** of druk op **F11** voor meer 3D-ruimte.
3. Druk op **Ctrl+S** om de wereldwijzigingen in je `.slyn`-project op te slaan. Open het project en hetzelfde level opnieuw om verder te werken. De game-installatie levert de originele onderdelen en blijft alleen-lezen.
4. Kies **Exporteer mod** om de wereldwijzigingen in een `.sly3mod` op te nemen. Met een gekoppelde Sly 3-game-runtime start **F5** een Playtest in een apart testprofiel. Compatibele SDK-objectwijzigingen worden op de bewaarde 3D-editorwijzigingen toegepast. Als beide editors hetzelfde Splice-bestand hebben gewijzigd, voeg je de wijzigingen vóór export in één bronbestand samen.

Het project bewaart de editie, de oorspronkelijke wereldindex en haar controlehash. Houd de bijbehorende game-extractie beschikbaar wanneer je het project heropent of test.

## Een object selecteren en aanpassen

- Klik op het model. De contour toont je selectie. Druk op **F** om die in beeld te brengen. Kort rechtsklikken opent het scènemenu. Sleep met de rechterknop om rond te kijken. Houd de rechterknop vast en gebruik **WASD** om te vliegen.
- Druk op **W** om te verplaatsen, **E** om te draaien of **R** om te schalen. Sleep aan een handgreep. Met **Ctrl+D** maak je een kopie. Met **Delete** verwijder je de selectie en met **Ctrl+Z** maak je een bewerking ongedaan. Kopieer een object en rechtsklik op het doeloppervlak om het daar te plakken.
- Open het menu met de speld om onzichtbare hulppunten te vinden. Kies **Lichten** om lampen te zoeken of **Actief gereedschap volgen** voor het huidige gereedschap. Met **Alleen selectie** krijg je weer rustig beeld. Verborgen markeringen onderscheppen geen klikken. Het object blijft in het level.
- Sleep in **Eigenschappen** aan een aswaarde of gebruik Ctrl+klik om te typen. Posities staan in centimeter. Met het slotje schaal je alle assen tegelijk. De gebogen pijl herstelt die rij naar de waarden bij de laatste laadbeurt van het level. Bij meerdere objecten staan de groepsacties bovenaan. Onder de hoofdselectie bewerk je alleen het laatst gekozen object.
- Selecteer afzonderlijke objecten met een opgeslagen positie en rechtsklik op **Spiegelen**. Kies een wereldas. Het midden tussen de uiterste draaipunten blijft op zijn plaats. Controleer enkelzijdige vlakken en botsingen in de speltest.
- Selecteer een lamp, filter op **kleur** of **sterkte** en pas de opgeslagen waarden aan. Een puntlicht heeft een begin- en eindafstand. Een gericht licht heeft een hoek. Wis het filter om de andere rubrieken te zien. Via de knop voor bijbehorend gereedschap open je het grotere paneel voor licht, water of geluid.

Sommige objecten ontstaan pas tijdens het spelen. Bij die objecten geeft de editor aan wanneer de positie niet kan worden opgeslagen. Meerdere instanties kunnen een plaatsing delen. Controleer het instantienummer en maak de plaatsing waar mogelijk uniek.

## Breekbaarheid en buit van één voorwerp wijzigen

Selecteer een breekbaar voorwerp in het level. Probeer bijvoorbeeld een stoel of de mijnkar in de eerste grot van de Outback (o_cave_a). Open **Eigenschappen → Breken en buit**.

1. Kies bij een gedeeld voorwerp **Alleen dit exemplaar bewerken**. De positie en materialen blijven behouden. De andere exemplaren houden hun eigen instellingen.
2. Zet **Breekbaar** aan en sleep **Slagen tot breuk** naar een waarde van 1 tot 20. Zet **Breekbaar** uit om het voorwerp heel te houden. Schakel het weer in om het aantal slagen en de buit te herstellen.
3. Kies **Geen** voor geen munten en geen geluksbrengers. Bij **Auto** kiest het spel. Bij **Vast** kies je 1 tot 50 munten. Het spel kan nog een geluksbrenger geven en heeft plaats nodig op beloopbare grond in de buurt.
4. Sla het project op. Test het aangepaste level en loop naar het voorwerp. Met **Ctrl+Z** kun je elke stap terugdraaien, ook het afzonderlijk bewerkbaar maken van één exemplaar.

De editor leest het gedrag uit het level. De bediening werkt voor eenvoudige breekbare voorwerpen. Een missiescript, een bijzondere reeks acties of een gedeelde koppeling kan de instellingen vergrendelen. Andere objecten hebben hun eigen bediening. Bij een lamp vind je bijvoorbeeld kleur en sterkte.

Selecteer een wateroppervlak uit het level voor **Eigenschappen → Waterstroming**. Sleep de richtingaanwijzer, houd **Shift** ingedrukt voor vaste stappen of kies **Traag**. Met **Hoogte** verplaats je het watervolume. De stroming volgt de lokale X-, Y- en Z-as in cm/s. Open **Water** op de werkbalk om tussen oppervlakken te wisselen.

## Plaats een object zonder te programmeren

Open Venetië (`v_ext`) en richt de camera op de plek die je wilt aanpassen. Kies **Objecten plaatsen** en sleep een object op de grond. Open **Presets en extra tools** en kies bij **Snel plaatsen** een **Breekbaar object**, **Licht**, **Springplatform** of **Warp-punt**. De editor gebruikt objecten uit het actieve level. Gebruik W, E en R om de kopie aan te passen en F om ze in beeld te brengen.

Een **Springplatform** behoudt het originele landingspunt. Controleer het OID in de tooltip en test de sprong met **F5**. Een **Warp-punt** is een bestemming. Koppel er een trigger of checkpoint aan om de speler te verplaatsen. Je kunt een preset kiezen zodra het level een compatibel bronobject bevat.

Druk op **Ctrl+S** na de plaatsing. Exporteer na je playtest de wereldwijzigingen als .sly3mod.

## Een groep levelobjecten hergebruiken

1. Open een level. Klik op een object en houd **Ctrl** ingedrukt terwijl je een tweede object aanklikt. Probeer twee lampen die bij elkaar staan. Kies **Prefabs** in de werkbalk in het level of druk op **Ctrl+F** en kies **Prefabs** in de inventaris.
2. Geef de groep een unieke naam, kies **Groep bewaren** en druk op **Ctrl+S**. Het sjabloon hoort bij dit level in je `.slyn`. Je kunt het project opnieuw openen op een pc met dezelfde speldata.
3. Sleep de groep naar de grond. Een groen kruis toont een geldige plek. Houd **Shift** ingedrukt voor vrij plaatsen of druk op **Esc** om te annuleren. Dubbelklik op een groep om die voor de camera te plaatsen. Wil je het middelpunt exact bepalen, open dan **Positie in cm**, vul X, Y en Z in en kies **Op positie plaatsen**.
4. De nieuwe objecten zijn samen geselecteerd. Met **W**, **E** en **R** verplaats, draai en schaal je ze. Met **Ctrl+Z** maak je de plaatsing ongedaan. Met **Ctrl+Y** zet je de groep terug. Bewaar het project en test het level met **F5**.

De geëxporteerde `.sly3mod` bevat de geplaatste levelwijzigingen. Alleen een sjabloon bewaren verandert het spel niet. Elke plaatsing is een zelfstandige kopie. Bewaar een variant onder een nieuwe naam. Als de editor de groep weigert, blijft het level intact. Kies objecten met een opgeslagen positie en controleer of de scripts bij deze speleditie horen.

### Objecten uitlijnen

Selecteer met **Ctrl+klik** minstens twee onafhankelijke objecten. Kies **X**, **Y** of **Z** onder **Eigenschappen → Uitlijnen op hoofdselectie**. De overige objecten nemen de positie op die as over van het laatst geselecteerde object. Kies **Z** voor een rij lampen op dezelfde hoogte.

Selecteer minstens drie objecten en kies een as onder **Gelijkmatig verdelen**. De buitenste twee blijven staan. De afstand tussen de draaipunten wordt gelijk. Modellen van verschillende grootte kunnen elkaar nog raken. **Ctrl+Z** maakt de hele bewerking ongedaan. Als twee onderdelen hun plaatsing delen, selecteer dan alleen het hoofdobject.

### Een groep over de grond verspreiden

1. Bewaar een groep van twee lampen. Kies **Prefabs → Verspreiden**. Begin met **Aantal** 3, **Straal** 600 cm en **Min. afstand** 200 cm. Zo plaats je zes lampen. De afstand geldt tussen de middelpunten van de groepen die je tegelijk plaatst. Kijk of de objecten zelf genoeg ruimte hebben.
2. Sleep de groep naar het level. Wijzig **Patroon** voor een andere verdeling. **Volg de grond** zoekt een oppervlak tot 150 cm boven of onder de hoogte van het middelpunt. Met **Z-verschil** plaats je elke groep hoger of lager.
3. Laat los bij een groen voorbeeld. Druk op **Esc** om te annuleren. Past de verdeling niet, vergroot dan de straal of verlaag de afstand of het aantal. Je plaatst 1 tot 64 volledige groepen per keer. Met **Ctrl+Z** maak je de hele plaatsing ongedaan. Kies **Eén groep** om weer apart te plaatsen.

## Een level en C++ in één mod uitbrengen

1. Open in een C++-project **Levels**, bewerk de objecten en bewaar met **Ctrl+S**. Begin je vanuit een levelproject? Bewaar het en kies **Project → Nieuwe C++-mod uit levelwijzigingen…**. Je krijgt een apart project met de 3D-levelwijzigingen en bewaarde groepen. Andere assets en scripts blijven in het oorspronkelijke project.
2. Bewerk `src/main.cpp`. Druk op **Ctrl+Shift+B** om te compileren. De build vraagt `level.patch` aan en voegt de gewijzigde `Objects.bin`-bestanden en `binaries/main.wasm` samen in één regionale `.sly3mod`. Bewaar je `.slyn` en de bronmap om later verder te werken.
3. Druk op **F5** om het bewerkte level te starten. Start het level opnieuw na elke wijziging. De testwereld heeft een eigen vloer. Hot reload kan een geladen level niet vervangen.
4. Controleer in de modbibliotheek de regio, rechten en conflicten. Activeer één versie van elk gewijzigd onderdeel. De runtime controleert het oorspronkelijke level voor hij wijzigingen toepast.

Je kunt tot 16 gewijzigde objectbestanden opnemen, elk tot 8 MiB en samen tot 12 MiB. Gebruik een apart wereldproject voor losse bestanden, Lua en Splice.

## Wijzig een echte waterstroming

1. Open Outback (`o_ext`) in de leveleditor. Kies **Water** in de werkbalk.
2. Selecteer het wateroppervlak uit dit level met OID `130133` in PAL of `130127` in USA. Vul lokale X, Y en Z in centimeter per seconde in. Probeer **75**, **0**, **0** en druk op **Enter**.
3. Druk op **Ctrl+S**. Heropen het level om de waarden te controleren. Met **F5** laad je de wijziging in een afzonderlijk spelprofiel.

Het voorbeeld wijzigt de stroming van het bestaande wateroppervlak. Het originele level blijft intact en het gewijzigde wereldonderdeel komt in de .sly3mod.

## Bewerk een origineel object vanuit Sly SDK

1. Kies **Sly 3 PAL** op Start, maak een modproject en open `v_ext`.
2. Open **Objecten** en zoek `30844`. Selecteer de Bouncer `NEW_PAD_5E` in `v_bouncer`.
3. Vul bij **Verplaats object** `125` in voor ΔX en laat ΔY en ΔZ op `0`. Klik **Voeg verplaatsing toe**. Deze velden zijn originele game-eenheden, met Z omhoog.
4. Bewaar de `.slyn` om de wijziging later verder te bewerken. Kies **Preview met mod** of **F5** om de gewijzigde wereld via SafeHouse te laden.
5. Kies **Exporteer wereldmod** om een speelbare `.sly3mod` te bouwen. SafeHouse neemt de gewijzigde wereldonderdelen op en bewaart de controlehash van het oorspronkelijke level. Bestaande texturekoppelingen in hetzelfde project gaan mee in deze export.

De objectbrowser werkt met unieke OID’s. Een hergebruikt OID kan meerdere instanties aanduiden. Selecteer de gewenste instantie in de 3D-editor.

## Open een origineel level

1. Selecteer **Sly 3 PAL** of **Sly 3 USA** onder **Sly 3-speldata** op het startscherm. Via **Kies uitgepakte spelmap…** kun je een extractie koppelen die SlyForge nog niet kent.
2. Selecteer een level onder **Projectverkenner → Werelden → Levels**, bijvoorbeeld `v_ext` (Venetië buiten, record 3 in de geteste PAL- en USA-installaties).
3. Via het level in de projectboom spring je terug naar dezelfde **3D-editor**. Bij een gekoppelde game-runtime toont **Kaartpreview** een stilstaand beeld uit een tijdelijk profiel.
4. Open **Objecten**, kies een groep en selecteer een objectrecord. Een zoekopdracht doorzoekt alle groepen van de huidige wereld op klasse, groepsnaam of object-ID. Vanuit dit paneel open je het Splice-script van een groep.

De kaartweergave en objectindex lezen uit de originele installatie. Voeg in de objectbrowser een verplaatsing toe en kies **Preview met mod** om je modlaag te renderen. In de projectscène bewerk je de plaatsing van geïmporteerde GLB-modellen.

## Lees de originele records

Het installatiemanifest vermeldt per wereld het recordnummer, de code, de naam en het relatieve pad naar de `*.world.json`-index. De index vermeldt de groepen en de onderdelen waarnaar ze verwijzen. De inspector toont de klasse-ID, het object-ID (OID), de byte-offset en de recordgrootte. De offset geldt binnen het objectbestand van die groep. Noteer bij een OID ook de wereld, groep en klasse. Een gedeeld sjabloon kan in meerdere instanties voorkomen.

| Onderdeel | Inhoud |
|---|---|
| `<level>.world.json` | Index van groepen en onderdelen, met offsets van objectrecords op het hoogste niveau |
| `World/<groep>/Objects.bin` | Originele binaire objectrecords, waaronder missies en taken |
| `World/<groep>/Scripts.splice` | Groepsscript in het door SafeHouse geconverteerde Splice-bronformaat |
| `World/Text.json` | Tekst-ID’s, taalkolommen en aanvullende tekstgegevens zoals tekenlijsten |
| `World/<groep>/Graphics.bin` | Grafische groepsgegevens, waaronder textures en shaders |

PAL en USA hebben aparte broninstallaties. Gebruik een mapwijziging met de editie en wereldrevisie waarvoor die is gebouwd. Een native pakket legt zijn doel vast in `mod.json` via `game`, `regions`, `files_format` en de betrokken wereldrecords. Als je een origineel groepsbestand direct overschrijft, komt die wijziging buiten het pakket terecht.

## Herhaal een geteste PAL-mapwijziging

Dit PowerShell-voorbeeld gebruikt de bestaande native **SafeHouse**-editor in een verborgen proces. Vul bovenaan je runtime en uitgepakte PAL-installatie in. Het commando maakt een tijdelijk profiel en project, verplaatst de Bouncer die het dichtst bij de oorsprong staat 125 eenheden over de X-as, bewaart het gewijzigde wereldonderdeel en exporteert een native ZIP. De test gebruikte `v_ext`, record 3, met Bouncer-OID `30844`.

```powershell
$runtime = 'C:\SafeHouse\bin\Sly3-Release.exe'
$data = 'C:\SafeHouse\installations\sly3-pal'
$scratch = Join-Path ([IO.Path]::GetTempPath()) "sly-map-$([guid]::NewGuid().ToString('N'))"
$profile = Join-Path $scratch 'profile'
$mods = Join-Path $scratch 'empty-mods'
$project = Join-Path $scratch 'scratch-world'
$zip = Join-Path $scratch 'venice-probe.zip'
New-Item -ItemType Directory -Force -Path $profile, $mods | Out-Null

$argsBase = @(
  '--data-dir', $data, '--user-dir', $profile, '--mods', $mods,
  '--no-mod-packages', '--editor', '3', '--editor-project', $project,
  '--editor-hidden', '--editor-size', '800x600'
)

Push-Location (Split-Path -Parent $runtime)
try {
  $edit = "selectnear:0,0,0;selprint;move:125,0,0;selprint;save;zip:$zip;quit"
  & $runtime @argsBase '--editor-do' $edit
  if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $zip)) {
    throw 'SafeHouse kon de mapwijziging niet exporteren.'
  }

  & $runtime @argsBase '--editor-do' 'selectnear:125,0,0;selprint;quit'
  if ($LASTEXITCODE -ne 0) { throw 'SafeHouse kon het mapproject niet heropenen.' }
} finally {
  Pop-Location
}
```

In de test veranderde de positie van `0.00 0.00 0.00` naar `125.00 0.00 0.00`. Na heropenen rapporteerde de editor dezelfde nieuwe positie. Vergelijk bij een andere installatie de geselecteerde klasse en OID met je eigen uitvoer. Het archief bevatte `mod.json` en `files/Worlds/v_ext/World/002 v_bouncer/Objects.bin`. De broninstallatie staat buiten het proefproject.

Gebruik het native archief via je SafeHouse-modworkflow of Sly Mod Manager. Twee native mods die hetzelfde relatieve wereldbestand vervangen, kunnen elkaar overlappen, ook wanneer ze verschillende objecten binnen dat bestand wijzigen. Controleer conflicten voor dezelfde editie vóór je playtest. Bewaar een bewerkbaar `.slyn`-project apart als je mod ook SDK-bronbestanden bevat.

Gebruik **Vergroot editor (F11)** om de kaart of objectbrowser schermbreed te werken. Druk opnieuw op F11 of op Esc om de zijpanelen en console te herstellen.
