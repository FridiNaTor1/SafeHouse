# Platform Developer

Kies **Instellingen → Platform Developer → Enginebron inschakelen** in een afzonderlijk SDK-project. Je bewerkt de bestanden van de engine rechtstreeks. Met **Terug naar modproject** blijven onopgeslagen enginebestanden in het geheugen totdat je de SDK afsluit.

## Wat de C++-functies doen

**Jetpack-runtime (C++)** toont de native enginecode. De functies hieronder helpen je de weg te vinden in de SafeHouse-checkout. De types en argumenten komen uit de headers. SafeHouse compileert deze interne functies mee. De Lua-API en de JSON-schema’s hierboven hebben hun eigen beperktere interface.

- `sly3::GadgetDefinitionId(const std::string& key)` zoekt het pakket-ID en het gadget-ID op als één sleutel met een dubbele punt. De functie geeft een engine-ID of `-1` terug. `sly3::FindGadgetDefinition(int id)` geeft de definitie of `nullptr` terug.
- `sly3::GadgetText(const MODGADGET& gadget)` zoekt de naam en beschrijving in de gekozen taal, met terugval op de basistekst. `sly3::FGadgetHud(ACTOR* actor, GadgetMeter& hud)` vult de beschikbare HUD-status in voor de actieve gadget. `sly3::ApplyGadgetMotion(SLY* sly)` draait als onderdeel van de bestaande bewegingsupdate.
- `sly3::Item3(int id3)` geeft de rij van het originele gadget terug, met de actieve ondersteunde wijzigingen. `sly3::LoadGadgetOverrides(...)` verwerkt pakketdata bij het laden van de modconfiguratie.
- `sly3::ReadGadgetSound(path, error)` controleert en leest een WAV als gedeelde clip. `sly3::FPlayGadgetSound(clip, position)` speelt die af vanaf een positie in de wereld. `sly3::CheckGadgetAttachment(path, error)` controleert een statisch accessoiremodel.
- `FShip3(const LO* plo)` controleert of het object een schip is. `FShipHp3(const LO* plo, int* port, int* starboard, int* maxPort, int* maxStarboard)` leest per zijde de huidige en maximale HP en meldt of het object een schip is. `PloShipOwner3(LO* ship)` geeft het object terug dat het schip bestuurt. Gebruik deze functies met geldige objecten in de draaiende game.
- `sly3::SlyPlayerVariant::Check(filename, idleAnimation, error)` controleert een meegegeven spelmodel en eventueel de gekozen idleclip. De game gebruikt `Load`, `Update` en `Animate` om de variant te koppelen en de actieve toestand te volgen.
- `sly3mod::WorldReady(int record, const std::string& code, const char* region)` is de native ingang die de Lua-hook hierboven aanroept.

```cpp
#include "modgadget.h"

bool ReadJetpackFuelCapacity(const std::string& key, float& capacity)
{
    const int id = sly3::GadgetDefinitionId(key);
    const auto* definition = sly3::FindGadgetDefinition(id);
    if (!definition)
        return false;

    capacity = definition->fuelCapacity;
    return true;
}
```

Dit voorbeeld leest de actieve definitie nadat SafeHouse de pakketten heeft geladen. Geef het geëxporteerde mod-ID, een dubbele punt en het variant-ID mee. Controleer de teruggegeven boolean voordat je `capacity` gebruikt. De game beheert de definities en kan ze herladen. Gebruik de pointer binnen deze aanroep.

## Codehulp en native builds

Studio bevat de WebAssembly-tools voor C++-mods. Deze extra stappen gelden voor ontwikkelaars die de game-engine bewerken.

1. Open **Instellingen → Platform Developer → Open enginebron…** en wijs de bronmap met `Sly3-Release` aan. Kies **Koppel SafeHouse-buildmap…** en selecteer een apart geconfigureerde enginebuild met `CMakeCache.txt`. De standaardinstallatie van Studio bevat geen tools om de engine zelf te bouwen.
2. Selecteer je eigen `clangd.exe` via **Instellingen → Externe editors en C++ → C++-taalserver kiezen**. Open in een Jetpack-project **Vlieglogica · C++** om `gadget.cpp` te bewerken. Gebruik **Ctrl+Spatie** voor suggesties en **F12** om naar een definitie te gaan. De editor gebruikt `compile_commands.json` uit je gekoppelde CMake-build voor codehulp in de hele bronmap.
3. **Bewaar enginebron** schrijft naar de checkout. **Compileer runtime** bewaart geopende enginewijzigingen en bouwt `Sly3-Release`. Dubbelklik op een compilerfout in het Buildlog om naar de bronregel te gaan. **Test build** laadt je huidige mod met de gebouwde executable en de gekozen game-editie.

**Bronnen** [Sly3-Release/modgadget.h](../../../../Sly3-Release/modgadget.h) · [Sly3-Release/gadget_audio.h](../../../../Sly3-Release/gadget_audio.h) · [Sly3-Release/gadget_attachment.h](../../../../Sly3-Release/gadget_attachment.h) · [Sly3-Release/modlua.h](../../../../Sly3-Release/modlua.h) · [CMakePresets.json](../../../../CMakePresets.json).
