# Spelvoorbeelden en besturing

## Begin met een werkend project

Kies **Project → Spelvoorbeelden → C++-mods**. Selecteer een beschikbaar voorbeeld, zoals Canal Coupe, Canal Taxi of Survey Jetpack. De bewerkbare kopie behoudt de pakket-ID en de vermelde edities. Een pakket met dezelfde ID kan als update worden behandeld. Voor een aparte mod-ID begin je via **Project → Modvoorbeelden** met de bron **Zelfstandig · PAL + USA**.


Kies **Project → Spelvoorbeelden → C++-objecten** en klik op **Project maken**. Elk voorbeeld krijgt een eigen map met een .slyn, broncode en een bewerkbaar model. Krijg je alleen de .slyn, open die dan en kies waar SlyForge een nieuwe bronmap mag maken. Bewaar wijzigingen in de SDK voordat je het project deelt.

## Start met een spelmodel

Open **Project → Spelvoorbeelden**. Kies **Piratenschepen** (p_at_sea), **Gevechtsvliegtuigen** (h_dogfight), **RC** (c_ext) of de Outback-truck bij **Voertuigen** (o_quarry). Kies **Spelmodel bewerken** en bewaar in een nieuwe map. De Modelbouwer opent de onderdelen uit jouw speleditie.

1. Klik een onderdeel aan in het 3D-beeld. Druk op **F** om het van dichtbij te zien. Kies **Materiaal → Koppel PNG** voor een nieuwe texture. Met **Herstel onderdeel** krijg je de oorspronkelijke vorm en het materiaal terug. Je gekozen naam blijft behouden. Met **Ctrl+Z** maak je dat ongedaan.
2. Voeg met **Blok** of **Wig** je eigen onderdeel toe. Plaats het, geef het een naam en druk op **Ctrl+S**. Open later de .slyn en klik op **Modelbouwer** om verder te werken.
3. De besturing staat in **src/main.cpp**. In **include/source_vehicle.h** vind je het level, het object en mogelijke startposities. Bij schepen en vliegtuigen pas je de route aan in **src/pilot.cpp**. Druk op **F5** en controleer de gevraagde rechten.
4. Wil je alleen de .sly3mod gebruiken, open dan **Modbibliotheek** in deze preview. Kies een Mods-map en **Pakket bekijken**. Installeer de mod en kies **Toestaan en activeren**. Kies dezelfde PAL- of USA-editie, selecteer het voertuig en start de rij-, water- of vliegtest. De proef start alleen het geselecteerde voertuig.

Het pakket bevat je wijzigingen en een verwijzing. De ontvanger heeft een overeenkomstige spelinstallatie nodig. Een oudere loader kan het SDK-voorbeeldmodel tonen. De bronmap en de .slyn blijven bij de maker.

De proef gebruikt je eigen C++-besturing en een star model op testschaal. De originele AI, animaties en missies blijven in het level. De rijtest past het model aan het voorbeeldonderstel aan en verbergt de bestuurder tijdens het rijden. Kies **Zeilproef** voor de originele scheepsbesturing en **Met AI** voor tegenstanders.

De gekoppelde proef ondersteunt 256 onderdelen, 32.768 driehoeken en 128 textures van maximaal 1.024 pixels per zijde, samen maximaal 2.097.152 pixels. Het pakketmodel met de wijzigingen mag maximaal 1 MiB innemen. Een kleinere PNG kan helpen. Het zelfstandige SDK-voorbeeldmodel heeft aparte onderdeelanimatie via **src/object_control.cpp** en **include/model_parts.hpp**.

## Een textuur vinden en één onderdeel aanpassen

Open **Assets → Textures** of klap **Texturen** in de projectverkenner uit.

- **Model** toont de afbeeldingen op je model. Kies een model en zoek op onderdeelnaam. Kies bij een gedeelde afbeelding het gewenste onderdeel en klik op **Bewerk onderdeel**. Voor een geïmporteerde GLB zonder bewerkbaar bouwontwerp ga je naar het materiaal.
- **Mod** toont je geïmporteerde PNG’s en eigen vervangingen op het gekoppelde model. Voeg je eigen afbeelding toe met **Importeer PNG**.
- **Spel** doorzoekt de PNG-bibliotheek van de gekozen spelversie. Het gekoppelde model leest zijn eigen afbeeldingen rechtstreeks uit je lokale spelbestanden.

Open **Materiaal** in de modelbouwer. Kies je PNG en klik op **Gebruik op onderdeel**. Met **Herstel textuur** zet je alleen de originele afbeelding terug. Bewaar het model en het project. **F5** toont de toegewezen afbeelding. Een ongebruikte PNG blijft in het project. Het pakket bevat de toegewezen wijzigingen en een verwijzing naar het oorspronkelijke model. De ontvanger heeft dezelfde spelversie nodig.

## Over het dek lopen in de watertest

Maak in deze preview een scheepsproject of open het bijgewerkte voorbeeld. Voor het piratenschip kies je onder **Piratenschepen** het spelmodel **p_boat_hero (44092)**. **Tide Runner** is een aparte voorbeeldboot.

1. Druk op **F5**. Houd **Kruis** ingedrukt om vooruit te varen en **Vierkant** om achteruit te varen. Stuur met de linker stick. Het schip draait geleidelijk zodra je vaart maakt.
2. Tik op **L1** om het roer los te laten. De automatische route stopt. Loop met de linker stick of richtingstoetsen naar de gouden ring links of rechts. Druk op **Kruis** voor een golfeffect. De balk geeft aan wanneer je het opnieuw kunt gebruiken.
3. Tik op **L1** om terug te lopen naar het roer. Volg de knoppen op het scherm voor je eigen indeling. **Cirkel** pauzeert de test.

De besturing in **src/main.cpp** gebruikt **supportsDeck** en **DeckResult** uit **sly/object.h**. Oudere projecten behouden hun eigen bediening. Het golfeffect veroorzaakt geen schade.

## Je eerste vlucht

1. Open **Harbor Rotor**. Zoek **Broncode → main.cpp** en verander de zijwaartse snelheid van *9.f* in *5.f*.
2. Kies je speleditie op Start. Druk op **F5** en controleer de toestemmingen. Kruis versnelt, Vierkant gaat achteruit, R2 stijgt en L2 daalt. Met L1 en R1 schuif je opzij. Cirkel pauzeert en hervat.
3. Tik op **Driehoek** voor de automatische route. Stuur zelf of geef gas om over te nemen. Wijzig de punten in **src/pilot.cpp**. X is rechts en Z vooruit in meter. Alleen luchtvaartuigen gebruiken de hoogte.
4. **Cloud Courier** vliegt zonder zijwaarts schuiven. **Tide Runner** volgt de route op vlak water.

## Van code naar een bewegend onderdeel

Open de **Modelbouwer** en selecteer **actuator**. Verander de vorm of het draaipunt en sla op. SlyForge ververst **include/model_parts.hpp** met de nummers van de onderdelen. Laat dit gegenereerde bestand intact. Pas de beweging aan in **src/object_control.cpp**.

Verlaag bij **Quarry Hauler** de kantelhoek van 42 naar 25 graden. De code in **src/main.cpp** leest de achteruitknop en geeft een waarde door via de functie in **include/object_control.h**. Bouw met **Ctrl+Shift+B**. Het speelbare pakket vind je in **dist**.

## Voertuigen en Lift Fan

Kies voor **Quarry Hauler** of **Switchback RC** de **Testwereld**. Houd te voet L3 vast en tik op R3. Standaard zijn dit Tab en de rechtermuisknop. Kies je voertuig met Kruis. Loop naar de deur en druk op Driehoek. Stuur met de linker stick, geef gas met Kruis en rijd achteruit met Vierkant. Bij **Lift Fan** stijg je met L1. Je eigen SafeHouse-toewijzingen hebben voorrang.

## Andere voertuigen

Kies je editie. Op andere voertuigkaarten zie je het voorbeeldmodel. **Toon origineel** laadt een statische referentie uit de spelbestanden waar beschikbaar. Met **Eigen variant maken** krijg je het bewerkbare voorbeeld en **include/source_vehicle.h** met de oorspronkelijke objectnummers en mogelijke startposities in centimeter. De originele modellen en AI blijven in je installatie.

Zoek onder Piratenschepen naar **44092** en kies **Zeilproef** of **Met AI**. Stuur met L2 en R2. Kruis opent de kaart. Deze proef gebruikt het oorspronkelijke schip. Voor je eigen bootcode kies je **Tide Runner**.

## Gadgets

Kies een gadget voor jouw editie. Met **Project maken** pas je de beschikbare prijs en het verbruik aan. **C++-project maken** leest het originele item via **gadget.read**. Het nummer staat in **include/item.hpp**. Programmeer je reactie in **src/main.cpp**. Passieve items melden beschikbaarheid. Een geaccepteerde actie kan in het spel nog mislukken.
