"""Source anchors and example titles. Keep excerpts verbatim and paths SDK-relative."""

import re
from sdk_headers import text


def excerpt(kind, title, path, lines, start, end):
    return dict(kind=kind, title=title, path=path, code='\n'.join(lines[start:end]),
                line=start + 1, endLine=end)


def examples(sdk):
    result = {}

    def add(keys, item):
        for key in keys.split():
            result.setdefault(key, []).append(item)

    def guide(keys, chapter, marker, en, nl):
        path = f'guide/{chapter}.md'
        src = (sdk / path).read_text(encoding='utf-8-sig')
        code = [m for m in re.finditer(r'^```cpp\n(.+?)^```\s*$',
                                      src, re.M | re.S) if marker in m[1]]
        if len(code) != 1:
            raise ValueError(f'Expected one C++ block in {path} containing {marker!r}')
        start = src.count('\n', 0, code[0].start(1))
        add(keys, excerpt('guide', text(en, nl), path, src.splitlines(), start,
                          start + len(code[0][1].splitlines())))

    def sample(keys, project, marker, until, en, nl):
        path = f'samples/{project}' + ('' if project.endswith('.hpp') else '/src/main.cpp')
        lines = (sdk / path).read_text(encoding='utf-8-sig').splitlines()
        indices = [i for i, line in enumerate(lines) if line.strip().startswith(marker)]
        if len(indices) != 1:
            raise ValueError(f'Expected one source line in {path} beginning with {marker!r}')
        start = indices[0]
        end = lines.index(until, start) + 1 if until else len(lines)
        add(keys, excerpt('sample', text(en, nl), path, lines, start, end))

    def fragment(key, en, nl, code):
        add(key, dict(kind='fragment', path='', line=0, endLine=0, title=text(en, nl), code=code.strip()))

    arena = 'npc-arena/PAL'
    coupe = 'canal-coupe/PAL'
    astra = 'astra-jetpack-pro'
    sample('sdk', 'shader-studio', '#include <sly/sdk.h>', None,
           'Check the ABI on startup', 'Controleer de ABI bij het opstarten')
    sample('sdk', arena, 'SLY_EVENT(', '}', 'Reset state on world changes', 'Wis de toestand bij een wereldwissel')
    guide('commands', 'Mod-settings', 'steeringFor(', 'Scale steering from two settings', 'Stel het sturen af met twee instellingen')
    guide('assets', 'Mod-assets', 'inspectBadge()', 'Load an image and inspect its size', 'Laad een afbeelding en lees de afmetingen')
    guide('debug detail/debug_sample', 'Debugging', '#include <sly/debug.h>',
          'Follow a score across checkpoints', 'Volg een score tussen onderbrekingspunten')
    fragment('sdk.rs', 'Read the controlled position with sdk.rs as module sdk',
             'Lees de positie van de speler met sdk.rs als module sdk', """
fn player_position() -> Result<sdk::Vec3, i32> {
    let actor = sdk::player_entity()?;
    sdk::position(actor)
}
""")
    sample('behavior', coupe, 'case Register:', '        break;',
           'Check optional features at registration', 'Controleer optionele functies bij registratie')
    sample('behavior vehicle', coupe, 'case Interaction:', '        break;',
           'Choose whether to offer the door', 'Bepaal wanneer de speler mag instappen')
    guide('frames object', 'Runtime-API', 'if (supportsDeck(in))',
          'Register a water object with optional deck controls', 'Registreer een drijvend object met optionele dekbediening')
    fragment('frames', 'Reply to a vehicle placement request in a behavior update',
             'Beantwoord een verzoek om een voertuig te plaatsen tijdens een update', """
#include <sly/frames.h>
#include <sly/vehicle.h>

void handlePlacement(const slyforge::behavior::VehicleFrame& in) {
    using namespace slyforge::behavior;
    VehicleResult out{};
    if (!vehicle::placement(in, out, vehicle::Sites::FrontRight, 115.f)) return;
    if (submitFrame(out) != SLY_OK) return;
}
""")
    guide('equipment', 'Gadget-registration', '#include <sly/equipment.h>',
          'Follow a gadget registration ticket', 'Volg het registratieticket van een gadget')
    guide('garage_control', 'Garage-control', 'requestCar(',
          'Place, board or leave a car', 'Plaats een auto, stap in of stap uit')
    sample('vehicle', coupe, 'case Placement:', '        break;',
           'Try the front and both sides', 'Probeer vooraan en aan beide zijkanten')
    sample('motion', astra, 'if (in.header.phase == MotionProfile)', '    }',
           'Adjust camera follow in Astra', 'Stel het volgen van de camera in voor Astra')
    sample('motion', coupe, 'if (in.header.phase == MotionProfile)', '    }',
           'Tune the camera and door swing', 'Stel de camera en de portierbeweging af')
    sample('ui', arena, 'void draw()', '}',
           'Draw two health bars in NPC Arena', 'Teken twee levensbalken in NPC Arena')
    fragment('plot', 'Draw a route and its endpoint on the active chart',
             'Teken een route en het eindpunt op de actieve zeekaart', """
#include <sly/plot.h>

int drawRoute() {
    sly::atlas::Plot plot{};
    if (!plot.line(100, 120, 180, 160, 3, 0xffffffffu) ||
        !plot.circle(180, 160, 6, 0, 0xffc040ffu))
        return SLY_E_LIMIT;
    return plot.submit();
}
""")
    guide('document', 'Hud-documents', 'static constexpr lang::Translation',
          'Translate a gauge and manage focus', 'Vertaal een meter en beheer de focus')
    sample('panel', astra, 'if (in.header.phase == Presentation)', '    }',
           'Display fuel and heat in Astra', 'Toon brandstof en warmte in Astra')
    sample('menu', coupe, 'if (in.header.phase == MenuLayout)', '    }',
           'Offer Dutch or English menu actions', 'Bied menuacties aan in het Nederlands of Engels')
    sample('garage detail/garage_icons', coupe, 'if (in.header.phase == GarageProfile)', '    }',
           'Draw a Canal Coupe garage card', 'Teken een garagekaart voor Canal Coupe')
    sample('style', astra, 'static StyleResult appearance(', '}',
           'Layer polygons for the Astra icon', 'Bouw het Astra-pictogram op uit veelhoeken')
    guide('level', 'Levels', '#include <sly/level.h>', 'Register a level and travel between zones',
          'Registreer een level en reis tussen zones')
    guide('level', 'Levels', 'int raisePlatform(', 'Raise a platform with a terrain patch',
          'Verhoog een platform met een terreinwijziging')
    fragment('atlas', 'Queue a prepared map and confirm the ticket on a later update',
             'Vraag een voorbereide kaart aan en controleer het ticket bij een volgende update', """
#include <sly/atlas.h>

int startMap(const sly::atlas::Map& plan, sly::command::Ticket& pending) {
    return sly::atlas::mount(plan, pending);
}

int checkMap(sly::command::Ticket pending, int& status, sly::atlas::Handle& map) {
    const int rc = sly::command::getResult(pending, status);
    if (rc == SLY_OK && status == SLY_OK) map = pending;
    return rc;
}
""")
    fragment('atlas', 'Check that a mounted map has loaded a region',
             'Controleer of de actieve kaart een regio heeft geladen', """
#include <sly/atlas.h>

bool regionReady(sly::atlas::Handle map, unsigned index) {
    if (index >= sly::atlas::Capacity) return false;
    sly::atlas::State state{};
    if (sly::atlas::inspect(map, state) != SLY_OK) return false;
    return (state.ready & (1u << index)) != 0;
}
""")
    fragment('ship', 'Check the helm and request docking once',
             'Controleer het roer en dien één verzoek tot aanmeren in', """
#include <sly/ship.h>

int approachPort(unsigned long long map, sly::command::Ticket& ticket) {
    sly::ship::State state{};
    const int rc = sly::ship::inspect(map, state);
    if (rc != SLY_OK) return rc;
    if (state.mode != 2 || state.phase || !state.nearHelm || !state.slot)
        return SLY_E_NOT_READY;
    return sly::ship::dock(map, false, ticket);
}
""")
    fragment('ship', 'Read port-side hull strength only when the maximum is known',
             'Lees de rompsterkte aan bakboord als het maximum bekend is', """
#include <sly/ship.h>

bool portHull(unsigned long long map, float& fraction) {
    sly::ship::State state{};
    if (sly::ship::inspect(map, state) != SLY_OK) return false;
    const auto side = sly::ship::Side::Port;
    if (state.maxHull[side] <= 0) return false;
    fraction = float(state.hull[side]) / state.maxHull[side];
    return true;
}
""")
    fragment('spatial', 'Check for a surface up to eight metres below a point',
             'Zoek een oppervlak tot acht meter onder een punt', """
#include <sly/spatial.h>

bool surfaceBelow(sly_vec3_t origin, sly::physics::Hit& hit) {
    const int rc = sly::physics::raycast(origin, {0, 0, -1}, 800.f, hit);
    return rc == SLY_OK && hit.hit != 0;
}
""")
    guide('movement', 'Movement', '#include <sly/movement.h>',
          'Queue a short hop and check the result', 'Vraag een sprong aan en controleer het resultaat')
    guide('scene', 'Scene-objects', 'updateCrate()', 'Load a crate and bind a box collider',
          'Laad een kist en koppel een botsingsvolume')
    guide('animation', 'Animation', 'struct Lift', 'Bind a rig and play a clip',
          'Koppel een skelet en speel een clip af')
    sample('pose', astra + '/include/jetpack_design.hpp', 'inline bool handlePose(', '}',
           'Register nodes and animate the Astra model', 'Registreer knooppunten en animeer het Astra-model')
    guide('material', 'Materials', 'applyPaint(', 'Apply paint to a mesh part', 'Breng lak aan op een modelonderdeel')
    guide('lighting', 'Lighting', 'showLamp(', 'Create a light after checking renderer support',
          'Controleer de renderer en maak een lichtbron')
    guide('environment', 'Environment', 'static void shower(', 'Start a weather transition',
          'Laat het weer geleidelijk veranderen')
    guide('actor', 'NPCs', 'void on_active(', 'Read an active guard’s health', 'Lees de levenspunten van een actieve bewaker')
    guide('gameplay', 'Gameplay', 'startInspection()', 'Build a two-step lock inspection',
          'Maak een inspectie van een slot in twee stappen')
    guide('npc', 'NPCs', 'int helperTurn(', 'Give a companion a leader and a threat',
          'Geef een metgezel een leider en een tegenstander')
    sample('boss', arena, 'constexpr npc::Behavior companion', '};',
           'Set thresholds at 100, 70 and 30 HP', 'Stel drempels in op 100, 70 en 30 levenspunten')
    sample('boss npc', arena, '// The guest shares one command slot.', '    return rc;',
           'Alternate turns and announce a new phase', 'Wissel beurten af en kondig een nieuwe fase aan')
    guide('story', 'Story', 'offerRoute(', 'Present a dialogue choice', 'Bied een dialoogkeuze aan')
    guide('story', 'Story', 'int reveal(', 'Create a timed camera reveal', 'Plan een camerabeweging op de tijdlijn')
    fragment('detail/memory.c', 'Use ordinary initialization in your guest code',
             'Initialiseer gegevens op de gewone manier in je mod', """
#include <sly/sdk.h>

int readControlledState(sly_entity_state_t& state) {
    sly_handle_t actor{};
    const int rc = sly::player::entity(actor);
    if (rc != SLY_OK) return rc;
    return sly::entity::state(actor, state);
}
""")
    return result
