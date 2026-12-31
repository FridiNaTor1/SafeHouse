# Een mod zonder code

Open **Start → Mod zonder code** of kies **Visuele logica** in het projectmenu. Je begint op een leeg werkvlak. Eenvoudig en Uitgebreid tonen hetzelfde project. Je kunt tussendoor wisselen.

## Een baken dat op je reageert

1. Klik op **Probeer voorbeeld**. Je ziet een baken en een cirkel op de plattegrond. De speler begint in het midden van het raster.
2. Selecteer het baken. Wijzig rechts de straal of het bericht. Sleep het baken zo ver dat de cirkel het startpunt niet raakt als je er eerst naartoe wilt lopen.
3. Klik op **3D** en sleep een vorm uit de lijst op de grond. Sleep een model vrij over de vloer of gebruik de assen X en Y. Sleep Z voor de hoogte en R om te draaien. Met **Raster** beweeg je per 25 cm of 15°. Houd Shift vast voor fijnere stappen. Esc annuleert de beweging. Posities zijn in centimeters vanaf het startpunt van de speler.
4. Open **Logica**. Het oranje pad loopt van **Gebied betreden** naar **Bericht tonen** en **Draaien**. Het bericht verschijnt eenmaal per bezoek. Loop uit de cirkel en terug om opnieuw te testen.
5. Druk op **Ctrl+S** voor het bewerkbare .slyn-project. **F5** bouwt de mod en vraagt om tijdelijke rechten. Test in de Testwereld. Sluit de test om verder te werken.

## Een eigen actie maken

Voeg op een leeg werkvlak een vorm toe of importeer je eigen GLB. Selecteer een plaatsing en kies **Bericht tonen** of **Object draaien**. Twee plaatsingen kunnen een model delen. Hun posities en draaiingen blijven afzonderlijk instelbaar.

Gebruik in **Logica** de knoop **L1 ingedrukt** voor een actie op verzoek. Verbind de oranje uitgang met de ingang van **Als … dan**. Voeg **Binnen bereik** toe en selecteer het doelobject. Verbind de paarse uitgang met **Voorwaarde**. Verbind **Ja** en **Nee** met verschillende acties. Blauw geeft een object door. Maak een gekozen doel eerst leeg als je een blauwe verbinding wilt gebruiken.

Klik op twee passende poorten of sleep van de ene naar de andere. Klik op een lijn om die los te maken. **Esc** annuleert een verbinding of verplaatsing. **Ctrl+Z** en **Ctrl+Y** maken wijzigingen ongedaan en herstellen ze. **F** toont het hele schema. **Ctrl+muiswiel** zoomt in en uit.

## Een beweging met timing

1. Plaats een blok in de buurt van het startpunt. Kies in **Eenvoudig** bij de plaatsing **Omhoog en terug**.
2. Stel de straal, de verplaatsing langs Z en de duur in. De beweging versnelt en remt geleidelijk. Een duur van 0 seconden verplaatst het model meteen.
3. Kies **Open in Logica**. Het schema beweegt het blok, wacht een seconde en zet het terug. Klik op **Wachten** om de tijd te veranderen. **Terug naar start** herstelt de positie én de draaiing van die plaatsing.
4. Met **Langs X** of **Langs Y** verplaats je het object horizontaal in de wereld. Vul een negatieve afstand in om de andere kant op te bewegen. **Gebied verlaten** kan een tweede reeks starten zodra je buiten de straal komt.

Het voorbeeld houdt het gebied op de oorspronkelijke plek. Zet dat vinkje uit om het gebied met het model mee te laten bewegen. Een draaiing, beweging of wachttijd eindigt vóór de volgende actie start. Per gebeurtenis kan één nieuwe uitvoering wachten. De modellen hebben geen automatisch botsingsvlak.

## Controleren en delen

**Controleren** meldt ontbrekende doelen, losse knopen en ongeldige verbindingen. Je mag een onvolledig project bewaren. Maak het schema geldig voor F5 of export. Gebruik maximaal 16 plaatsingen, 64 knopen en 128 verbindingen. Een GLB mag 1 MiB groot zijn, alle modellen samen 8 MiB. Een bericht kan 48 afdrukbare ASCII-tekens bevatten.

**Ctrl+E** maakt één .sly3mod voor PAL en USA. De ontvanger heeft een SafeHouse-versie met ondersteuning voor de WebAssembly-mod en de gevraagde functies nodig. Importeer via **Mods**, bekijk de rechten en activeer zelf. Het .slyn-bestand bevat je bewerkbare logica. Bewaar dit apart om later wijzigingen te maken.

De objecten zijn visuele modellen. De cirkel is een afstandscontrole. Het plaatsen van een model maakt er geen bestuurbaar voertuig, bewaker of vaste hindernis van. Gebruik de leveleditor voor bestaande wereldobjecten of kies een eigen C++-project voor ander spelgedrag.
