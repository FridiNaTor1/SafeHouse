# Een voertuig aan de garage toevoegen

## Maak je eerste voertuigkaart

1. Open **Project → Spelvoorbeelden → C++-mods → Canal Coupe** als dit voorbeeld is meegeleverd. Kies een nieuwe bovenliggende map voor een bewerkbare kopie. Open bij een bestaand project de `.slyn`. Voor de aparte voertuigimport heb je het ondersteunde originele voorbeeldpakket nodig.
2. Open `src/main.cpp` en zoek `GarageProfile`. Wijzig alleen de getoonde naam bij `garage::car`, bijvoorbeeld in **Havenracer**. Behoud de registratie en de categorie. Gebruik een eigen mod-ID wanneer je een aparte mod deelt, zodat je het origineel behoudt.
3. Druk op **Ctrl+Shift+B**. Controleer het bouwlog en druk op **F5** voor een testrit op straat. **Testwereld** opent de oefenvloer. Begin te voet, buiten een gesprek of filmpje.
4. Houd **L3** ingedrukt en tik op **R3**. Op de pc vind je die twee stickknoppen in de bediening van SafeHouse. Standaard houd je **Tab** ingedrukt en klik je met de **rechtermuisknop**. Laat beide los en bevestig met de toets in beeld om het voertuig te plaatsen.

Het project bevat de bewerkbare C++ in `src/main.cpp`, `include/behavior.h`, een manifest, voertuiginstellingen en het model. Plaats extra C++-bestanden rechtstreeks in `src` en je .h- of .hpp-bestanden in `include`. De compiler brengt de code samen in `binaries/main.wasm` in de speelbare .sly3mod. Deel de volledige projectmap met andere makers.

## Zet meerdere voertuigen in één menu

Maak per voertuig een apart project. Gebruik een unieke ID en dezelfde speleditie. Een pakket met dezelfde ID vervangt het eerste. Voertuigen met exact dezelfde categorienaam staan bij elkaar. Hoofdletters tellen mee.

1. Open **Project → Modbibliotheek** en kies de Mods-map van je compatibele runtime. Kies **Pakket bekijken** voor elke build in `dist`. Controleer de ID, regio en rechten. Klik op **Installeren** en daarna op **Toestaan en activeren** voor elk vertrouwd pakket.
2. Kies **Test actieve mods** om ze samen te zien. F5 test het huidige project met de vereiste afhankelijkheden. In totaal kunnen acht WASM-mods tegelijk actief zijn. Andere soorten mods tellen mee.
3. Wissel van categorie met **L1 / R1**. Blader met **links / rechts** en kies een actie met **omhoog / omlaag**. De linker stick werkt ook. **Kruis** bevestigt en **Cirkel** gaat terug. Kijk naar de toetsen in beeld bij aangepaste bediening.
4. Er kan één voertuig tegelijk buiten staan. Een **P** markeert het geparkeerde voertuig. Kies je een ander voertuig, dan ga je eerst terug naar het geparkeerde voertuig. Controleer de geselecteerde actie en bevestig om het terug te brengen. Open de garage opnieuw en plaats het volgende voertuig.

## Verander het pictogram, de kleur of de categorie in C++

Zoek `GarageProfile` in `src/main.cpp`. Vervang de regel die begint met `auto card` door deze regel. Laat het versturen van de kaart en de return staan.

```cpp
auto card = garage::car(in.header, "Auto's", "Havenracer",
                        0xffc954ff, 0x249dbaff);
```

De kleuren bepalen het accent en de lak in de volgorde `0xRRGGBBAA`. Voor een andere vorm vervang je dezelfde regel door dit voorbeeld.

```cpp
auto card = garage::icon(in.header, garage::Shape::Bike,
                         "Motoren", "Kanaalsprint");
```

Je kunt kiezen uit `Car`, `Ship`, `Bike`, `Plane`, `Helicopter` en `Rocket`. Die vormen veranderen het pictogram. De meegeleverde besturing verwacht nog een onderstel met vier wielen. Vliegen en varen vragen eigen ondersteuning in de runtime.

## Teken een eigen embleem

Vervang de kaartdefinitie door dit voorbeeld. Het midden is (0, 0). X loopt van -36 tot 36 en Y van -34 tot 34 naar beneden. Teken maximaal 20 lagen van achter naar voren. Gebruik per bolle veelhoek 3 tot 7 hoekpunten.

```cpp
GarageResult card{in.header, "Auto's", "Havenracer", 0xffc954ff};
using P = IconPoint;
card.polygon(0xffc954ff, P{-30,0}, P{0,-26}, P{30,0}, P{0,26});
card.polygon(0x162546ff, P{-20,0}, P{0,-17}, P{20,0}, P{0,17});
```

Gebruik `<sly/garage.h>` en de naamruimte `slyforge::behavior` uit het voorbeeld. Laat `ui.menu` staan bij de rechten van het behavior.2-voertuig. Bij registratie controleert het voorbeeld `supportsGarage(in)` voor het `DefineGarage` aanvraagt. De game vraagt één keer om `GarageProfile` en bewaart de kaart voor het tekenen. Gebruik gewone tekst zonder & of stuurtekens. Reken op maximaal 31 UTF-8-bytes voor de categorie en 47 voor de naam. Oudere voertuigen krijgen een standaardpictogram.

## Pas de acties aan

Zoek in **Game API** op `MenuLayout` of `GarageProfile`. Met `Interaction` geef je toegang tot het menu en de deur. In `MenuLayout` wijzig je de titel, knop, aanwijzingen en namen van de acties. Geef `Place` terug voor plaatsen en `Remove` alleen wanneer het voertuig geparkeerd staat. Zonder acties verdwijnt de kaart. Met `Placement` bepaal je de toegestane posities en vrije ruimte. Met `MotionProfile` pas je de camera en de timing van de deuren aan. Bouw opnieuw, controleer het nieuwe pakket en herstart na wijzigingen aan de registratie of bestanden.
