# Een eigen campagne op de Sly 3-runtime

Een campagne combineert een startpunt, werelden, missies, personages, dialogen, tussenfilmpjes, menu’s, voortgang en een einde. SlyForge bewaart de bewerkbare delen in je `.slyn`. SafeHouse laadt de speelbare delen uit `.sly3mod` tegen één gekoppelde installatie.

## Maak een speelbare route in Campagnestudio

1. Open **Campagnestudio**. Kies **Eerste hoofdstuk maken** of laad **Voorbeeld** voor een route met twee levels. Vul pakketnaam, auteur, versie en eindtekst in.
2. Elk hoofdstuk heeft een eigen zone. Verander de volgorde met de pijlen bij de hoofdstukken. De groene uitgang leidt naar de blauwe start van het volgende hoofdstuk. Na de laatste uitgang keert de speler terug naar het vertrekpunt.
3. Voeg rechts missies en doelen toe. Kies **Doel** en klik op een vak. Kies aankomst of een verblijfsduur van 1–10 seconden. Wie het vak te vroeg verlaat, moet de tijd opnieuw volmaken. Een nummer in een goudkleurig vak hoort bij de gekozen missie. Een stip markeert een doel van een andere missie.
4. Bewerk de kaart met **Start**, **Uitgang**, **+12 cm** en **−12 cm**. Een vak is 5 × 5 meter. De hoogte loopt van 0 tot 36 cm. Met **Ctrl+Z** maak je wijzigingen ongedaan, met **Ctrl+Y** voer je ze opnieuw uit.
5. Bewaar de bewerkbare `.slyn`. Via **Openen** in Campagnestudio kun je verder werken. Het project bevat de route en de gegenereerde C++-broncode. Een onvolledig ontwerp kun je al opslaan. Als de broncode apart is aangepast, blijft die behouden. Een kopie of export uit Campagnestudio gebruikt uitsluitend de campagnegegevens.
6. Koppel PAL of USA op **Start** en selecteer een hoofdstuk. **F5** maakt een tijdelijke versie die daar begint. Beoordeel eerst de gevraagde rechten. Na het sluiten verdwijnen de testbibliotheek en de testvoortgang.
7. **Exporteer .sly3mod** maakt één pakket voor beide edities. Importeer het via **Mods** in een SafeHouse-versie met ondersteuning voor de gastfuncties voor terrein, levels, HUD en missies. Beoordeel en activeer het pakket. Ga te voet op een vrije plek staan. Houd **R1 + D-pad omlaag** 0,7 seconde vast om te starten of te stoppen. De witte markering op de kaart is je positie. Ga naar het gemarkeerde goudkleurige doel en daarna naar de groene uitgang.

De engine ondersteunt vier zones van 6 × 6 vakken per levelbeschrijving. De editor biedt acht opeenvolgende missies per zone en acht doelen per missie. Spelteksten mogen maximaal 31 afdrukbare ASCII-tekens bevatten, zonder `&`. Het pakket bewaart hoofdstuk, missie en volgend doel in zijn eigen opslag. Bij hervatten vertrek je bij de ingang van het hoofdstuk. Na het einde begin je opnieuw. Als de campagnegegevens veranderen, vervalt het oude controlepunt.

De route gebruikt de bestuurde speler in de huidige spelwereld. De oorspronkelijke wereldlijst, missies en opgeslagen spellen blijven behouden. De volgende gedeelten gaan over de afzonderlijke gereedschappen voor een bestaande scène.

## Maak eerst één speelbare scène

1. Kies op **Start** PAL of USA en maak een nieuw project. Geef het een eigen naam, auteur, versie en omslag onder **Projectgegevens**.
2. Selecteer een speelbaar level onder **Werelden**. Open **Objecten** om de oorspronkelijke groep, objectklasse en OID te zien. Leg vast welk geplaatst object je wilt aanpassen en gebruik het wereldrecord uit dezelfde editie tijdens Playtest.
3. Begin bijvoorbeeld in `v_ext`. Voeg via **Tools → Gameplay en HUD → Lua-wereldhook toevoegen** het Venice Watch-voorbeeld toe. Wijzig de teruggegeven tekst, kies dit level onder **Live preview** en start **Playtest (F5)**. Het voorbeeld draait in het spel en laat na het laden een korte aanwijzing zien.
4. Open **Textures**, kies een speltexture en maak een projectvervanging. Gebruik de lijst met gekoppelde textures om origineel en vervanging te vergelijken. De renderer koppelt een vervanging aan de exacte bestandsnaam uit de gekozen editie.
5. Sla de `.slyn` op. Exporteer het speelbare pakket en controleer dezelfde scène met het pakket aan en uit. Zodra je ook een tweede geschikte installatie ondersteunt, herhaal je de test in die editie.

Zie **Missies, Lua en Splice** voor het werkende Lua-voorbeeld en de debugger. **Werelden en gamecode** toont hoe een bestaand object wordt geëxporteerd.

## Verbind scènes tot een campagne

| Onderdeel | Wat de game daarvoor nodig heeft | Wat je in een playtest controleert |
| --- | --- | --- |
| Nieuwe wereld en ingangen | Een geregistreerde wereld, oorspronkelijke data-indeling, doorgangen, een spelerstart en geldige uitstappunten | Start in de juiste scène, betreed een tweede level en keer terug zonder dat de verkeerde wereld of spawnlocatie wordt geladen |
| Missies en voortgang | Jobs en taken, voorwaarden, Splice of ondersteunde hooks, doelen en afronding | Voltooi een taak, sla op, herlaad en ga door vanaf de juiste toestand |
| Speler en NPC’s | Een acteursprofiel, mesh, rig, animaties, collision en een besturings- of AI-profiel | Beweeg door het level, test beweging, interactie en animaties en controleer de camera en herstel na dood |
| Schepen, gadgets en bazen | De native templates of nieuwe adapters voor gedrag, invoer, schade, doelen en levensduur | Activeer het gedrag in de bedoelde scène, voltooi de interactie en ga terug naar normale besturing |
| Presentatie | Textures, materialen, geschikte shaders, water, lucht, belichting, HUD, dialoog en audio | Vergelijk in echte gameplay, verschillende camerastanden en elke ondersteunde schermmodus |
| Distributie | Eigen pakket-ID, ondersteunde regio, passende bronbestanden en compatibele runtime | Installeer op een schone configuratie, test aan en uit en controleer aangegeven pakketconflicten |

De game gebruikt eigen records voor wereld- en missieregistratie. Editorvoorbeelden voor losse GLB’s en Lua-scripts zijn bruikbaar bronmateriaal. Een nieuwe wereld, speelbaar rigprofiel of missie wordt speelbaar zodra de passende SafeHouse-koppeling het registreert en de bovenstaande proef slaagt. Raadpleeg **API-referentie en hooks** voor de ingebouwde aanroepen.

## Bewaar en deel

`MijnCampagne.slyn` bewaart bronbestanden, assetbewerkingen en verwijzingen naar de originele installatie. Je kunt het met dubbelklik openen zodra de SDK is geïnstalleerd.

`MijnCampagne.sly3mod` bevat de pakketmetadata, optionele PNG-omslag en de ondersteunde spelwijzigingen. Voeg eigen distributiebestanden toe en laat de broninstallatie alle vereiste originele retaildata leveren.
