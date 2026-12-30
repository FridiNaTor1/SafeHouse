"""Source reading notes. These do not assert tested host operations or grants."""

from sdk_headers import text


# Keyed by fully scoped names. Match only functions without a catalog binding.
NOTES = {
    'sly::atlas::mount(const Map& data, command::Ticket& ticket)': text(
        'Queue a version 1–4 map without patrols. Use local level codes distinct from base. Give each region a streaming radius of 100–5000 metres.',
        'Vraag een kaart van versie 1–4 zonder patrouilles aan. Gebruik lokale levelcodes die verschillen van base. Stel per regio een laadstraal van 100–5000 meter in.'),
    'sly::atlas::mountWithPatrols': text(
        'Request 1–16 patrol loops on a version 4 map with ai.write. After the map ticket succeeds, register a Patrol for each loop.',
        'Vraag met ai.write 1–16 patrouilleroutes aan op een kaart van versie 4. Registreer voor elke route een Patrol zodra de kaart actief is.'),
    'sly::atlas::mount(const Patrol& route, command::Ticket& ticket)': text(
        'Set owner to the map handle. Fill a zero-based slot once with 3–32 points in world metres. Leave at least 12 metres between neighbours, including the last and first points.',
        'Zet owner op de kaarthandle. Vul elk slot vanaf nul één keer met 3–32 punten in wereldmeters. Houd minstens 12 meter tussen opeenvolgende punten, ook tussen het laatste en het eerste.'),
    'sly::atlas::mount(const HarbourModels& models, command::Ticket& ticket)': text(
        'With assets.read and assets.write, bind at least one loaded GLB after mounting a version 4 map and before the first harbour. Zero keeps a slot’s default model.',
        'Koppel met assets.read en assets.write minstens één geladen GLB na het activeren van een kaart van versie 4 en vóór de eerste haven. Nul behoudt het standaardmodel van een slot.'),
    'sly::atlas::mount(const HarbourSurfaces& surfaces, command::Ticket& ticket)': text(
        'Bind the models and finishes together once. Set rampSectionCm to 0 for one span or 100–2000 for repeating sections. Set wetBandCm to 0–500. A zero tint preserves the original colour.',
        'Koppel modellen en afwerking in één keer. Zet rampSectionCm op 0 voor één overspanning of op 100–2000 voor herhaalde delen. Kies 0–500 voor wetBandCm. Een tint van nul behoudt de oorspronkelijke kleur.'),
    'sly::atlas::mount(const LinkedHarbour& port, command::Ticket& ticket)': text(
        'On version 4, submit the harbour and its passage together. Set passage.level to the matching chapter’s _intro level. The tunnel axis points forward from its mouth.',
        'Stuur bij versie 4 de haven en de doorgang samen in. Zet passage.level op het _intro-level van hetzelfde hoofdstuk. De tunnelas wijst vooruit vanaf de ingang.'),
    'sly::atlas::mount(const Harbour& port, command::Ticket& ticket)': text(
        'From version 3, submit one layout per zero-based region slot with at most 40 pieces. Set owner to the map handle. Leave halfWidth at zero to preserve the terrain.',
        'Stuur vanaf versie 3 per regio één ontwerp met maximaal 40 onderdelen in. Nummer de regio’s vanaf nul. Zet owner op de kaarthandle. Laat halfWidth op nul om het terrein te behouden.'),
    'sly::atlas::inspect': text(
        'Read the loading, ready and failed masks after SLY_OK. Bit i describes regions[i]. The meshes and colliders arrays give counts for the same index.',
        'Lees na SLY_OK de bitmaskers loading, ready en failed. Bit i hoort bij regions[i]. Lees de aantallen in meshes en colliders op dezelfde index.'),
    'sly::atlas::edition': text(
        'Use local IDs only after SLY_OK and a known Edition value. Older hosts can reject this request. Skip edition-specific changes if the result is unknown.',
        'Gebruik lokale ID’s pas na SLY_OK en een bekende waarde van Edition. Oudere hosts kunnen het verzoek weigeren. Sla editiegebonden wijzigingen over bij een onbekende uitkomst.'),
    'sly::atlas::unmount': text(
        'Request removal with the active map handle. Keep the new ticket separate. Once it succeeds, discard the old handle and chart.',
        'Vraag ontkoppeling aan met de actieve kaarthandle. Bewaar het nieuwe ticket apart. Verwijder na succes de oude handle en zeekaart uit je modstatus.'),
    'sly::atlas::Plot::reset': text(
        'Clear the local count, reserved field and both image handles. The screen changes only after the next accepted submission.',
        'Wis lokaal de teller, het gereserveerde veld en beide afbeeldingshandles. Het scherm verandert zodra de host de volgende tekenopdracht verwerkt.'),
    'sly::atlas::Plot::add': text(
        'Append one raw mark. A full buffer returns false. Use the shape helpers to encode the other fields. The host checks coordinates and colour on submission.',
        'Voeg één markering toe. Een volle buffer geeft false terug. Laat de vormfuncties de overige velden invullen. De host controleert coördinaten en kleur bij het indienen.'),
    'sly::atlas::Plot::image': text(
        'Place one loaded image by handle. Use positive width and height in pixels. Keep the whole rectangle within the chart.',
        'Plaats één geladen afbeelding via de handle. Gebruik een positieve breedte en hoogte in pixels. Houd de volledige rechthoek binnen de kaart.'),
    'sly::atlas::Plot::sprite': text(
        'Pick a frame from one shared PNG sheet with 1–8 columns and 1–8 rows. Frame 0 is at the top left. Count across each row.',
        'Kies een tegel uit één gedeeld PNG-tegelblad met 1–8 kolommen en 1–8 rijen. Tegel 0 staat linksboven. Tel per rij van links naar rechts.'),
    'sly::atlas::Plot::rect': text(
        'Fill a rectangle from its top left corner. Use positive dimensions and an RGBA colour with a nonzero low byte.',
        'Vul een rechthoek vanaf de linkerbovenhoek. Gebruik positieve afmetingen en een RGBA-kleur waarvan de laagste byte boven nul ligt.'),
    'sly::atlas::Plot::line': text(
        'Connect (x, y) to (u, v) with a stroke 1–48 pixels wide. Both endpoints must lie on the chart.',
        'Teken een lijn van (x, y) naar (u, v) met een breedte van 1–48 pixels. Beide eindpunten moeten binnen de kaart liggen.'),
    'sly::atlas::Plot::circle': text(
        'Use a radius of 1–224 pixels. Width 0 fills the disc. A positive width up to the radius draws a ring.',
        'Gebruik een straal van 1–224 pixels. Breedte 0 vult de cirkel. Een positieve breedte tot de straal tekent een ring.'),
    'sly::atlas::Plot::tri': text(
        'Fill a triangle using three chart points (x, y), (u, v) and (a, b). All three vertices must fit inside the chart.',
        'Vul een driehoek met de kaartpunten (x, y), (u, v) en (a, b). Alle drie de hoekpunten moeten binnen de kaart liggen.'),
    'sly::atlas::Plot::submit': text(
        'Queue the current marks for this mod’s active map. Check the return code. This helper keeps its ticket local, so SLY_OK only confirms queuing.',
        'Stuur de markeringen naar de actieve kaart van deze mod. Controleer de retourcode. Het ticket blijft lokaal in deze functie. SLY_OK bevestigt alleen dat de opdracht in de wachtrij staat.'),
    'sly::ship::setHandling': text(
        'Set free sailing speed to 4–30 m/s and reverse speed to 0–10 m/s. Submit once per map. Leave reaction at 1 without ai.write.',
        'Stel de vrije vaarsnelheid in op 4–30 m/s vooruit en 0–10 m/s achteruit. Dien dit eenmaal per kaart in. Laat reaction op 1 zonder ai.write.'),
    'sly::ship::inspect': text(
        'Check mode before reading phase. In mode 5, phase 1 means a menu is open. The 120-byte fallback leaves hull and maxHull at zero. Check maxHull before computing a fraction.',
        'Controleer mode vóór phase. In modus 5 betekent fase 1 dat een menu openstaat. Bij de terugval op 120 bytes blijven hull en maxHull nul. Controleer maxHull voordat je deelt.'),
    'sly::ship::broadside': text(
        'Request one salvo from ready guns on Port or Starboard while sailing. Wait until the ship has finished its departure or approach.',
        'Vraag tijdens het varen één salvo aan van de geladen kanonnen aan bakboord (Port) of stuurboord (Starboard). Wacht tot het vertrek of de nadering voorbij is.'),
    'sly::ship::repair': text(
        'On an anchored deck, repair the weaker side by up to 20% of its maximum hull points. Wait at least one second between repairs.',
        'Herstel op een voor anker liggend schip de zwakste kant met maximaal 20% van de maximale rompsterkte. Wacht minstens één seconde tussen herstellingen.'),
    'sly::ship::walk': text(
        'Pass true to walk on deck. Pass false on entry to take the helm. After walking away, return to the wheel before requesting control again.',
        'Geef true mee om op het dek te lopen en false om bij de start het roer te nemen. Loop na een wandeling terug naar het stuurwiel voor je de besturing hervat.'),
    'sly::ship::anchorAndWalk': text(
        'Drop anchor before the crossing starts. Pass true for reserveRepair to reserve Triangle on a damaged deck. At the wheel, call walk with false to resume sailing.',
        'Laat het anker vallen vóór de oversteek begint. Zet reserveRepair op true om Driehoek op een beschadigd dek voor herstel te reserveren. Roep bij het stuurwiel walk met false aan om verder te varen.'),
    'sly::ship::enterSafehouse': text(
        'Open the ship’s safehouse near the wheel, outside an approach or departure. Close menus first. Back returns to the deck.',
        'Open de schuilplaats bij het stuurwiel, buiten een nadering of vertrek. Sluit eerst de menu’s. Met Terug ga je weer naar het dek.'),
    'sly::ship::chooseCaptain': text(
        'At the helm, select an available crew member with OID 24–26. Check bit (oid − 24) in crewMask. Wait until the approach or departure ends.',
        'Kies aan het roer een beschikbaar bemanningslid met OID 24–26. Controleer bit (oid − 24) in crewMask. Wacht tot de nadering of het vertrek voorbij is.'),
    'sly::ship::dock': text(
        'Pass false at the helm to approach the nearest eligible loaded port. Pass true to cancel only during phase 1, before the crossing starts.',
        'Geef aan het roer false mee om de dichtstbijzijnde beschikbare, geladen haven te naderen. Annuleer met true uitsluitend in fase 1, vóór de oversteek begint.'),
    'sly::command::request': text(
        'Packs the input size and a ticket-sized output for sly_mod_command. Use a typed wrapper to select its opcode.',
        'Geeft de invoergrootte en ruimte voor een ticket door aan sly_mod_command. Laat een getypeerde functie de opdrachtcode kiezen.'),
    'sly::save::key': text(
        'Copies a string literal, including its terminator, into a 32-byte key. Use lowercase letters, digits, hyphens or underscores.',
        'Kopieert een vaste tekst inclusief afsluitende nul naar een sleutel van 32 bytes. Gebruik kleine letters, cijfers, streepjes of underscores.'),
    'sly::debug::copyName': text(
        'Checks the compile-time array sizes before copying a source, function or watch name.',
        'Controleert bij compilatie of de naam van een bronbestand, functie of variabele in het doelveld past.'),
    'sly::debug::watch': text(
        'Builds a Watch record for an int, unsigned, float or bool. SLY_WATCH supplies the variable name.',
        'Maakt een Watch voor een int, unsigned, float of bool. SLY_WATCH vult de naam van de variabele in.'),
    'sly::language::Catalog::Catalog': text(
        'Stores references to the translation rows and fallback locale. Keep both alive for the lifetime of the catalog.',
        'Bewaart verwijzingen naar de vertalingen en de standaardtaal. Bewaar beide zolang de catalogus in gebruik is.'),
    'slyforge::ui::Document::Document': text(
        'Wraps a Widget array and infers its length. Keep the array accessible when calling show.',
        'Verwijst naar een reeks Widget-elementen en bepaalt de lengte. Houd de reeks beschikbaar wanneer je show aanroept.'),
    'slyforge::ui::forget': text(
        'Clears the local mounted and focused flags without calling the host. Use it during SLY_WORLD_UNLOADING.',
        'Wist lokaal de vlaggen voor weergave en focus zonder de host aan te roepen. Gebruik dit tijdens SLY_WORLD_UNLOADING.'),
    'sly::level::inspect': text(
        'Requests State for a level handle. Inspect loadedMask, checkpoint and revision after a successful read.',
        'Vraagt de State van een level op. Lees loadedMask, checkpoint en revision na een geslaagde oproep.'),
    'sly::level::request': text(
        'Packages a level handle, index and value. The named level helpers supply the operation code and field meanings.',
        'Bundelt een levelhandle, index en waarde. De specifieke levelfuncties kiezen de opdrachtcode en vullen de velden in.'),
    'sly::spatial::query': text(
        'Sends a fixed-size request and supplies the size of the expected reply. Prefer the matching spatial helper.',
        'Stuurt een verzoek met vaste afmetingen en vermeldt de verwachte antwoordgrootte. Kies bij voorkeur de bijbehorende ruimtelijke functie.'),
    'sly::entity::setPose': text(
        'Queues a scene placement for an existing entity. NPC Arena uses this to tilt an actor. Track the returned ticket.',
        'Vraagt een nieuwe houding voor een bestaand scèneobject aan. NPC Arena kantelt hiermee een personage. Volg het teruggegeven ticket.'),
    'sly::entity::getPose': text(
        'Requests the scene pose of an entity. Check SLY_OK before reading position and degrees.',
        'Vraagt de houding van een scèneobject op. Controleer SLY_OK voordat je position en degrees leest.'),
    'sly::render::releaseLayer': text(
        'Queues release of a layer lease. Keep the release ticket separate from the lease being released.',
        'Zet het vrijgeven van een laag in de wachtrij. Bewaar het nieuwe ticket apart van de handle die je vrijgeeft.'),
    'sly::gameplay::read': text(
        'Supplies a handle and the expected record size to the host. The state helpers choose the correct record type.',
        'Geeft een handle en de verwachte gegevensgrootte door aan de host. De specifieke statusfuncties kiezen het juiste gegevenstype.'),
    'sly::interaction::getState': text(
        'Requests the prompt’s focus flag and activation count. Compare the count between successful updates.',
        'Vraagt de focus en het aantal activeringen van een melding op. Vergelijk de teller tussen geslaagde updates.'),
    'sly::damage::getHealth': text(
        'Requests remaining health and the last damage category for the supplied target handle.',
        'Vraagt de resterende levenspunten en de laatste schadecategorie van het gekozen doelwit op.'),
    'sly::ai::getProgress': text(
        'Reads a route’s state, next point, total count and status. Distinguish Arrived from Blocked.',
        'Leest de routestatus, het volgende punt, het totale aantal punten en de statuscode. Controleer of de toestand Arrived of Blocked is.'),
    'sly::mission::getState': text(
        'Requests the current task, completion and failure masks, required tasks and outcome for a mission.',
        'Vraagt de actieve taak, de bitmaskers voor geslaagde, mislukte en vereiste taken en de missie-uitkomst op.'),
    'sly::npc::update': text(
        'This template takes an explicit host. It checks pending tickets and health before advancing one agent. The wasm32 overload supplies the guest host.',
        'Deze template ontvangt een expliciete host. Ze controleert lopende tickets en levenspunten voordat één personage verdergaat. De wasm32-versie levert zelf de host.'),
    'sly::boss::update': text(
        'The explicit-host template validates phase thresholds and runs one turn. The wasm32 overload supplies the guest host.',
        'De template met expliciete host controleert de fasedrempels en voert één beurt uit. De wasm32-versie levert zelf de host.'),
    'sly::audio::getState': text(
        'Requests playback time, bus, looping, left and right channel values and fade time for a voice.',
        'Vraagt afspeeltijd, audiokanaal, herhaling, linker- en rechterwaarde en resterende uitsterftijd van een geluid op.'),
    'sly::dialogue::getState': text(
        'Requests the current dialogue node, highlight, choice and active flag for a session.',
        'Vraagt het huidige dialoogknooppunt, de markering, keuze en actieve toestand van het gesprek op.'),
    'sly::timeline::getState': text(
        'Requests the active key, event mask, outcome and playback time for a sequence.',
        'Vraagt het actieve tijdpunt, de gebeurtenisbits, uitkomst en afspeeltijd van een reeks op.'),
    'command': text(
        'Passes byte slices to sly_mod_command. Each input and output slice is limited to 1,024 bytes by this wrapper.',
        'Geeft bytereeksen door aan sly_mod_command. Deze functie begrenst zowel invoer als uitvoer tot 1024 bytes.'),
    'log': text(
        'Passes a string and its byte length to sly_runtime_log. Check the returned integer status.',
        'Geeft een tekst en de lengte in bytes door aan sly_runtime_log. Controleer de teruggegeven statuscode.'),
    'entity_state': text(
        'Returns Result<EntityState, i32> from a controlled entity handle. Check ENTITY_HAS_VELOCITY before using velocity.',
        'Geeft Result<EntityState, i32> voor het bestuurde object. Controleer ENTITY_HAS_VELOCITY voordat je velocity gebruikt.'),
    'player_entity': text(
        'Returns the current player handle as a Result. Refresh it before reading a newly controlled actor.',
        'Geeft de huidige spelerhandle als Result. Vraag een nieuwe handle op als de speler van personage wisselt.'),
    'position': text(
        'Wraps sly_entity_get_position and returns a Vec3 on success.',
        'Roept sly_entity_get_position aan en geeft bij succes een Vec3 terug.'),
    'gadget_state': text(
        'Pass the item ID for the active edition to read ownership, slot masks and accepted_serial.',
        'Gebruik de item-ID van de actieve editie voor bezit, knopmaskers en accepted_serial.'),
    'call': text(
        'Checks the provider ID length before sending a method and value. The response is a signed 32-bit Result value.',
        'Controleert de lengte van de aanbieder-ID en stuurt een methode en waarde. Bij succes bevat Result een getal van 32 bits met teken.'),
    'camera::state': text(
        'Reads a CameraView through sly_camera_get_state. The vertical field is fov_y.',
        'Leest een CameraView via sly_camera_get_state. De verticale beeldhoek staat in fov_y.'),
    'camera::acquire': text(
        'Returns a camera lease on success. Store it until you explicitly call release.',
        'Geeft bij succes een camerahandle. Bewaar die totdat je release expliciet aanroept.'),
    'camera::set_view': text(
        'Passes a borrowed CameraView and the camera lease to the host. Check the integer status.',
        'Geeft een verwijzing naar CameraView en de camerahandle door aan de host. Controleer de statuscode.'),
    'camera::set_fov': text(
        'Passes a vertical angle in degrees together with the camera lease.',
        'Stuurt de verticale beeldhoek in graden samen met de camerahandle.'),
    'camera::release': text(
        'Explicitly releases the camera lease. Dropping its u64 value alone has no effect.',
        'Geeft de camerahandle expliciet vrij. Het verwijderen van de lokale u64-waarde alleen heeft geen effect.'),
    'version': text(
        'Returns the guest ABI as a Result. Compare the success value with ABI_VERSION.',
        'Geeft de ABI van de mod als Result. Vergelijk de waarde bij succes met ABI_VERSION.'),
    'current_world': text(
        'Returns the active world handle as a Result. Refresh it after the world changes.',
        'Geeft de actieve wereldhandle als Result. Vernieuw die na een wereldwissel.'),
    'message': text(
        'Sends a HUD string of up to 48 bytes and returns a status code. An empty string clears the message.',
        'Stuurt een HUD-tekst van maximaal 48 bytes en geeft een statuscode terug. Een lege tekst wist de melding.')
}


def annotate(headers):
    remaining = set(NOTES)
    for header in headers:
        for symbol in header['symbols']:
            if (symbol['api'] or symbol['access'] != 'public' or
                    symbol['kind'] not in ('function', 'method', 'constructor')):
                continue
            key = symbol['qualified']
            if key == 'sly::atlas::mount':
                # The six overloads accept different data and impose different limits.
                key += symbol['signature'][symbol['signature'].index('('):]
            if key not in remaining:
                raise ValueError(f'No unique source note for {key} in {header["path"]}')
            symbol['note'] = NOTES[key]
            remaining.remove(key)
    if remaining:
        raise ValueError(f'Stale source notes: {sorted(remaining)}')
