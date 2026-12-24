# Sly SDK — ontwikkelaarshandboek

Open een hoofdstuk links. De zoekbalk zoekt ook in de tekst en voorbeelden.
Selecteer code of plaats de cursor in een codeblok en kies **Kopieer voorbeeld**.

## Je eerste project

1. Kies **Nieuw project → Oefenscène**. Met **Eerste speelbare mod · texture** begin je met een gekoppelde SafeHouse-vervanging.
2. Sla het project op als `Harbor-Workshop.slyn`. Dit werkbestand bevat de
   scène, modellen, scripts, metadata en texturekoppelingen. Dubbelklik op het
   bestand om het te openen als de Windows-bestandskoppeling is geïnstalleerd.
3. Open **Scène**, selecteer **Wooden crate** en stel de X-positie in op 0.39.
   Klik **Pas toe**, sla op en open het project opnieuw om de wijziging te zien.
4. Via **Assets → Meshes** plaats je een tweede exemplaar met **Voeg toe aan
   scène**. Beide exemplaren behouden dezelfde modelbron.
5. Voeg onder **Scripts** een wijziging toe aan `Mission.lua` en kies
   **Controleer project** voor Lua- en JSON-syntaxis en modelverwijzingen.

In **Recente projecten** opent dubbelklikken het project. Met de rechtermuisknop
vind je onder meer **Tonen in Verkenner** en **Verwijder uit recente projecten**.

## Eerste speelbare voorbeeld — een texture vervangen

1. Selecteer de geïnstalleerde PAL- of USA-versie bij **SafeHouse-installatie**
   op het startscherm. Maak daarna een project voor die regio.
2. Open **Textures**, kies **Originele SafeHouse-textures** en zoek op
   `000daebd420aebeb`. In beide geteste installaties heet de originele PNG
   `128x128_000daebd420aebeb.png`.
3. Klik rechts op die tegel en kies **Bewerk in foto-editor**. Kies bij de
   eerste keer je editor. Sla het resultaat op in dezelfde PNG-werkkopie
   en klik in de SDK op **Neem bewerking over**. Je kunt ook **Kies een
   vervangende PNG** gebruiken met een bestaande afbeelding.
4. Kies **Exporteer texturepack**. Het pakket bevat `mod.json` en
   `files/Textures/128x128_000daebd420aebeb.png`. Dit formaat wordt
   door de SafeHouse-runtime als vervangingslaag gelezen.
5. Klik op een wereld in **Werelden** en druk op **F5**. De geselecteerde
   installatie en de huidige texturekoppelingen gaan mee naar een verse
   testsessie. Zonder gekozen wereld start de game vanaf het begin.

De runtime heeft het Harbor-testpakket op PAL aanvaard. Het voorbeeld bewijst
dat het pakket geladen wordt. De specifieke scène waarin deze texture
opduikt is nog niet geïdentificeerd. Voor een aantoonbare wereldwijziging
verplaatst het hoofdstuk **Werelden en gamecode** de Bouncer in Venetië en
controleert het de nieuwe coördinaat na heropenen.

## Projectbestand en export

| Bestand | Waarvoor gebruik je het? |
| --- | --- |
| `.slyn` | Een bewerkbaar modproject met assets, scène en bronbestanden. |
| `.sly3mod` via **Exporteer SDK-projectpakket** | Een deelbaar SDK-pakket met metadata en projectinhoud (`slymod`). |
| `.sly3mod` via **Exporteer texturepack** | Een SafeHouse-overlay met vervangende afbeeldingen (`safehouse-mod`). |

De uitbreiding `.sly3mod` wordt voor beide pakkettypes gebruikt. De
`format`-waarde in `mod.json` bepaalt welk type het is. De SafeHouse-playtest
laadt ondersteunde wereldwijzigingen en de huidige texturekoppelingen. De generieke projectexport bevat ook
scènes, GLB’s en SDK-Lua, die de huidige Sly 3-runtime niet zelfstandig kan
inladen.

## Welke hoofdstukken gebruik je?

- **Werelden en gamecode** — wereldindex, Sly 3-objectrecords, het Venice-level
  en een uitvoerbare Bouncer-patch vanuit SafeHouse.
- **Personages, schepen en objecten** — GLB uit Blender, skeletten, vorm en
  materialen. Ook de oorspronkelijke scheeps- en kanoncode.
- **Missies, Lua en Splice** — testbare project-Lua, native Splice en
  spelmissies met OID’s. Inclusief syntaxcontrole met SafeHouse.
- **Materialen, UV en shaders** — albedo bewerken, UV controleren, een
  texturepack maken en GLSL-voorbeelden met hun runtimevereisten.
