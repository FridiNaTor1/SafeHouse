#pragma once
#include "shader_live_session.h"
#include "shader_menu.h"
#include "mod_shader_options.h"
#include "graphics_studio.h"
#include <cstdio>

namespace slyforge::live {

namespace {
using catalog::Text;
using packs::browser;
using std::size;

enum Page {
    Home, Pack, Surface, Volume, Colour, Viewport, Render, Preferences,
    Lamps, Materials, Relief, AO, Reflections, Global, RayQuality,
    Sky, Clouds, Fog, Shafts, Rain, Ocean, Foam, Glow, Tone, Saturation,
    Optics, LensLight, Detail, Adapt, Focus, AntiAlias, Modifiers, Legacy,
    Total
};
enum class Kind { Page, Pass, Number, PackChoice, Select, Save, Reset, Revert,
                  Enable, Strength, Pom, Pbr, Mode, Buffer, First, Fov, Paths,
                  Rough, Metal, Key, Reload, Watch, Read, Original };
struct Row {
    Kind kind;
    Text name{},hint{};
    int arg=-1;
};
struct Group {Text name; std::vector<Row> rows;};
using Tree=std::array<Group,Total>;
using K=Kind;

// Each destination has a stable id. State changes never shift the selected
// row under a held key or remove the user's route back to the pause wheel.
Tree buildMenu() {
    Tree t{};
    auto link=[&](Page parent,int target,Text name,Text hint=Text{}){
        t[parent].rows.push_back({K::Page,name,hint,target});
        if(target>=0) t[size_t(target)].name=name;
    };
    auto item=[&](Page p,K k,Text name,Text hint=Text{}){
        t[p].rows.push_back({k,name,hint});
    };
    auto gate=[&](Page p,string_view key){
        size_t i=findRow(catalog::passes,key);
        t[p].rows.push_back({K::Pass,catalog::passes[i].label,{},int(i)});
    };
    auto params=[&](Page p,std::initializer_list<string_view> ids){
        for(auto id:ids){
            const auto idx=findRow(catalog::controls,id);
            const auto& d=catalog::controls[idx];
            t[p].rows.push_back({K::Number,d.label,d.hint,int(idx)});
        }
    };
    t[Home].name={"Shader Studio","Shader Studio"};
    link(Home,Pack,{"Active shader","Actieve shader"},
         {"Choose a reviewed look or switch its image effects off.","Kies een goedgekeurde stijl of schakel de beeldeffecten uit."});
    link(Home,Surface,{"Light and materials","Licht en materialen"},
         {"PBR, parallax, shadows, reflections and indirect light.","PBR, parallax, schaduw, reflecties en indirect licht."});
    link(Home,Volume,{"Sky, fog and water","Lucht, mist en water"},
         {"Sun, moon, clouds, light shafts, rain and water.","Zon, maan, wolken, lichtstralen, regen en water."});
    link(Home,Colour,{"Colour and lens","Kleur en lens"},
         {"Bloom, exposure, colour grading, optics and focus.","Gloed, belichting, kleurcorrectie, lens en scherpstelling."});
    link(Home,Viewport,{"Camera and AA","Camera en AA"},
         {"First-person view, vertical field of view and edge smoothing.","Eerste persoon, verticale kijkhoek en randverzachting."});
    link(Home,Render,{"Renderer and buffers","Renderer en buffers"},
         {"Choose a lighting technique or inspect colour, depth and motion.","Kies een lichttechniek of inspecteer kleur, diepte en beweging."});
    link(Home,Preferences,{"Save and restore","Opslaan en herstellen"},
         {"Save in your profile. The original package always remains intact.","Bewaar in je profiel. Het oorspronkelijke pakket blijft intact."});
    item(Pack,K::PackChoice,{"Look","Stijl"},
         {"Browse available looks. Choose Select to switch.","Blader door de stijlen. Kies Toepassen om te wisselen."});
    item(Pack,K::Select,{"Select look","Stijl toepassen"},
         {"Switch the active look for this Mods folder. Saves the new selection.","Wissel de actieve stijl in deze Mods-map. De keuze wordt bewaard."});
    item(Pack,K::Enable,{"Show effects","Effecten tonen"},
         {"Compare the current frame with the original. Temporary for this session.","Vergelijk met het oorspronkelijke beeld. Geldt alleen voor deze sessie."});
    item(Pack,K::Strength,{"Overall strength","Totale sterkte"},
         {"Zero bypasses the selected look. HUD and menus keep their own colours.","Nul slaat de stijl over. De HUD en de menu's behouden hun kleuren."});
    gate(Pack,"look");
    item(Pack,K::Reload,{"Reload look","Stijl herladen"},
         {"Read the active files again. A failed build keeps the last working look.","Lees opnieuw. Bij een fout blijft de vorige werkende stijl actief."});
    item(Pack,K::Watch,{"Watch local files","Lokale bestanden volgen"},
         {"Only applies to trusted loose shader files.","Alleen voor vertrouwde, losse shaderbestanden."});
    link(Pack,Legacy,{"Look inputs","Invoer van de stijl"},
         {"For GLSL looks that use the original lighting helpers.","Voor GLSL-stijlen die de oorspronkelijke lichtfuncties gebruiken."});
    item(Legacy,K::Paths,{"Screen bounces","Schermkaatsingen"},
         {"The sfPathLighting helper yields to active indirect lighting.","sfPathLighting laat actieve indirecte belichting voorgaan."});
    item(Legacy,K::Rough,{"Roughness","Ruwheid"});
    item(Legacy,K::Metal,{"Metallicity","Metaalgehalte"});
    item(Legacy,K::Key,{"Key light","Hoofdlicht"});
    link(Home,-2,{"Level effects","Leveleffecten"},
         {"Separate settings for mods that supply a level atmosphere.","Aparte opties voor mods met een eigen levelsfeer."});

    link(Surface,Materials,{"PBR and parallax","PBR en parallax"},
         {"Choose strength for materials that provide surface maps.","Kies de sterkte voor materialen met een bijbehorende materiaalkaart."});
    link(Surface,Lamps,{"Local lights","Lokale lichten"});
    link(Surface,AO,{"Ambient occlusion","Omgevingsschaduw"});
    link(Surface,Reflections,{"Screen reflections","Schermreflecties"});
    link(Surface,Global,{"Global illumination","Indirect wereldlicht"},
         {"Trace loaded geometry using a compatible world pass.","Volg licht door geladen geometrie met een geschikte wereldstap."});
    link(Surface,RayQuality,{"World ray quality","Kwaliteit wereldstralen"});
    link(Surface,-4,{"Display and shadows","Beeld en schaduw"},
         {"Native display, shadow and resolution settings.","Spelinstellingen voor beeld, schaduw en resolutie."});
    item(Materials,K::Pom,{"Parallax depth (POM)","Parallaxdiepte (POM)"});
    item(Materials,K::Pbr,{"PBR strength","PBR-sterkte"});
    gate(Materials,"material");
    params(Materials,{"materialGGX","materialOren","materialSpecular","materialWet"});
    link(Materials,Relief,{"Relief and shadow","Reliëf en schaduw"});
    gate(Relief,"material");params(Relief,{"materialScale","materialRelief","materialShadow"});
    gate(Lamps,"lights");params(Lamps,{"power","specular","scatter","contact","lightOcclusion","lightSource"});
    gate(AO,"occlusion");params(AO,{"aoMethod","aoRadius","aoStrength","aoBias","aoFilter"});
    gate(Reflections,"reflection");params(Reflections,{"ssrStrength","ssrRoughness","ssrThickness","ssrReach","ssrEdge","ssrIndirect"});
    gate(Global,"world");params(Global,{"worldDiffuse","worldSpecular","worldRoughness","worldSecond","worldSky"});
    gate(RayQuality,"world");params(RayQuality,{"worldRays","worldResolution"});
    item(RayQuality,K::Mode,{"Lighting method","Lichttechniek"});
    link(Volume,Sky,{"Sun and moon","Zon en maan"});
    link(Volume,Clouds,{"Volumetric clouds","Volumetrische wolken"});
    link(Volume,Fog,{"Fog and haze","Mist en nevel"});
    link(Volume,Shafts,{"Light shafts","Lichtstralen"});
    link(Volume,Rain,{"Wind and rain","Wind en regen"});
    link(Volume,Ocean,{"Water surface","Wateroppervlak"});
    link(Volume,Foam,{"Underwater and foam","Onder water en schuim"});
    link(Volume,Modifiers,{"Sky scattering","Luchtverstrooiing"});
    gate(Sky,"atmosphere");params(Sky,{"airLight","airSky","airAzimuth","airElevation","airDisc","airKey","airPenumbra"});
    gate(Modifiers,"atmosphere");params(Modifiers,{"airLayer","airRayleigh","airMie","airCorona"});
    gate(Clouds,"atmosphere");params(Clouds,{"cloudShape","cloudCover","cloudDensity","cloudBase","cloudThickness","cloudShadow","cloudRim"});
    gate(Fog,"atmosphere");params(Fog,{"airHaze","airFog","airBase","airHeight","airStart","airLamp","airScale"});
    gate(Shafts,"atmosphere");params(Shafts,{"airLocal","airShafts","airRayRed","airRayGreen","airRayBlue"});
    gate(Rain,"atmosphere");params(Rain,{"airRain","airRainSpeed","cloudSpeed","cloudHeading","airDrift","airWind"});
    gate(Ocean,"water");params(Ocean,{"waterReflection","waterWorld","waterGlints","waterWaves","waterRipples","waterRoughness","waterSpeed"});
    gate(Foam,"water");params(Foam,{"waterRain","waterRefraction","waterFoam","waterMedium","waterClarity","waterCaustics"});

    link(Colour,Glow,{"Bloom","Gloed"});
    link(Colour,Tone,{"Exposure and tone","Belichting en toon"});
    link(Colour,Saturation,{"Colour balance","Kleurbalans"});
    link(Colour,Detail,{"Contrast and detail","Contrast en detail"});
    link(Colour,Optics,{"Lens and grain","Lens en korrel"});
    link(Colour,LensLight,{"Lens flare","Lensreflecties"});
    link(Colour,Adapt,{"Auto exposure","Automatische belichting"});
    link(Colour,Focus,{"Depth of field","Scherptediepte"});
    gate(Glow,"bloom");params(Glow,{"amount","threshold","knee","radius"});
    gate(Tone,"grade");params(Tone,{"gradeCurve","gradeExposure","gradeLift","gradeGamma","gradeGain","gradeRecover","gradeShoulder"});
    gate(Saturation,"grade");params(Saturation,{"gradeTemperature","gradeTint","gradeShadows","gradeHighlights","gradeSaturation","gradeVibrance","gradeLut"});
    gate(Detail,"grade");params(Detail,{"gradeContrast","gradeLocal","gradeSharpen","gradeDeband","gradeDither","gradeGamut"});
    gate(Optics,"lens");params(Optics,{"lensDistortion","lensDispersion","lensVignette","lensGrain","lensGrainRate"});
    gate(LensLight,"lens");params(LensLight,{"lensHalation","lensDiffusion","lensStreak","lensGhost","lensRadius","lensThreshold"});
    gate(Adapt,"adapt");params(Adapt,{"adaptKey","adaptLimit","adaptUp","adaptDown"});
    gate(Focus,"focus");params(Focus,{"focusAuto","focusDistance","focusRange","focusRadius"});

    item(Viewport,K::First,{"First-person view","Eerste persoon"},
         {"Follows the head on foot. Special cameras and blocked eyes use the game view.","Volgt het hoofd te voet. Speciale camera's en obstakels krijgen voorrang."});
    item(Viewport,K::Fov,{"Vertical FOV","Verticale kijkhoek"},
         {"Vertical angle on foot. Select to restore the game's field of view.","Verticale hoek te voet. Bevestig om de spelwaarde te herstellen."});
    link(Viewport,AntiAlias,{"Post-process AA","AA na het tekenen"});
    link(Viewport,-3,{"MSAA","MSAA"},{"Choose Custom in Display. Disable MSAA and FSR for TAA.","Kies Aangepast bij Beeld. Zet MSAA en FSR uit voor TAA."});
    link(Viewport,-4,{"Display options","Beeldinstellingen"});
    item(Viewport,K::Buffer,{"Depth and buffers","Diepte en buffers"});
    gate(AntiAlias,"resolve");params(AntiAlias,{"aaMode","aaEdge","aaWeight","aaJitter","aaMotion","aaDenoise"});
    item(Render,K::Mode,{"Lighting method","Lichttechniek"});
    item(Render,K::Buffer,{"Buffer view","Bufferweergave"});
    item(Render,K::Original,{"Show final image","Toon eindbeeld"});
    item(Render,K::Read,{"World geometry","Wereldgeometrie"},
         {"A world pass needs loaded triangles. Screen effects use visible pixels.","Een wereldstap vereist geladen driehoeken. Schermeffecten gebruiken zichtbare pixels."});
    link(Render,-4,{"Native display","Spelbeeld"});
    item(Preferences,K::Save,{"Save settings","Instellingen opslaan"},
         {"Camera is global. Save other adjustments for this exact shader in Settings.ini.","Bewaar je camera en de afstelling voor deze shader in Settings.ini."});
    item(Preferences,K::Revert,{"Revert changes","Wijzigingen terugdraaien"},
         {"Restore the last saved view and shader settings.","Herstel de laatst opgeslagen camera en shaderinstellingen."});
    item(Preferences,K::Reset,{"Restore defaults","Standaardwaarden"},
         {"Try the original camera and shader values. Save to keep them.","Probeer de originele camera en shader. Sla op om die te behouden."});
    return t;
}
const Tree& tree() { static const auto ui=buildMenu();return ui; }
const Row* lookup(int page,int row) {
    if(page<0 || page>=Total || row<0) return nullptr;
    const auto& rows=tree()[page].rows;
    return size_t(row)<rows.size()?&rows[row]:nullptr;
}
bool nl() {return string_view(packs::uiText().code)=="nl";}
string tr(Text t) {return string(nl()?t.nl:t.en);}
string tr(const char* en,const char* du) {return nl()?du:en;}
string toggle(bool yes) {return yes?packs::uiText().on:packs::uiText().off;}
string pct(int v) {return std::to_string(v)+"%";}
string number(double v,string_view unit={}) {
    char s[44]{};
    auto len=std::snprintf(s,sizeof(s),"%.3f",v);
    while(len>0 && s[len-1]=='0') --len;
    if(len>0 && (s[len-1]=='.'||s[len-1]==',')) --len;
    string result(s,size_t(std::max(len,0)));
    if(nl())std::replace(result.begin(),result.end(),'.',',');
    if(unit=="°")return result+tr(" deg"," gr");
    if(unit=="×")return result+"x";
    if(unit=="τ/100 m")unit="/100 m";
    if(unit=="τ" || unit=="sRGB" || unit=="linear")unit={};
    if(!unit.empty()) result+=" "+string(unit);
    return result;
}
int percent(int value,float initial) {return value>=0?value:int(std::lround(100*initial));}
int requested(int v,int fallback) {return v<0?fallback:v;}
string_view method() {return session.next.method(session.base);}
bool pass(string_view id){return session.next.pass(session.base,id);}
bool world() {return pass("world") && (method()=="hybrid" || method()=="software");}
bool screenOnly(string_view pass) {
    return pass=="lights" || pass=="occlusion" || pass=="water" || pass=="atmosphere" ||
        pass=="reflection" || pass=="focus" || pass=="resolve" || pass=="world";
}
int choice() {
    const auto& ids=browser.library.ids;
    if(session.candidate>=0 && size_t(session.candidate)<=size(ids)) return session.candidate;
    const auto pos=std::find(ids.begin(),ids.end(),browser.active);
    return pos==ids.end()?0:int(pos-ids.begin())+1;
}
string name(int i) {return i<=0?string{}:browser.library.ids[size_t(i)-1];}
string currentTitle() {
    return browser.active.empty()?toggle(false):browser.library.displayTitle(browser.active,session.v2?2:1);
}
bool visibleBuffer(size_t i) {
    if(!session.next.inspectable(session.base,i,session.resolves))return false;
    const auto needs=catalog::debug[i].needs;
    return (needs!="atmosphere" || session.hasAir) && (needs!="world" || session.worldReady);
}
int inspection() {
    const auto& s=session;
    int i=requested(s.next.inspection,int(findRow(catalog::debug,s.base.debug)));
    return visibleBuffer(size_t(i))?i:0;
}
// The world pass consumes valid screen hits without applying a second reflection.
// Keep the fallback editable even when native geometry supplies the final result.
bool fallbackReflection() {
    if (!session.v2 || !session.worldReady || !world() || !pass("reflection")) return false;
    return catalog::debug[inspection()].needs != "reflection";
}
string techniqueTitle() {
    if(method()=="raster")return "Raster";
    if(method()=="software")return "BVH";
    if(method()=="screen")return tr("Screen","Scherm");
    return tr("Hybrid","Hybride");
}
string status() {
    switch(session.notice){
        case Notice::Pending:return tr("Pending","Bezig");
        case Notice::Rejected:return tr("Not applied","Niet toegepast");
        case Notice::Saved:return tr("Saved","Opgeslagen");
        case Notice::Restored:return tr("Restored","Hersteld");
        case Notice::SaveFailed:return tr("Save failed","Opslag mislukt");
        case Notice::Ignored:return tr("Check settings","Kijk opties na");
        default:return session.dirty()?tr("Unsaved","Niet opgeslagen"):string{};
    }
}
int effective(const Row& r) {
    return r.kind==K::Pom?requested(session.next.parallax,browser.requested.parallax):
                         requested(session.next.pbr,browser.requested.pbr);
}
int limit(const Row& r) {
    return r.kind==K::Pom?sly3::quality::limits.parallax:sly3::quality::limits.pbr;
}
int panelVersion(int p) {
    switch(p){
        case Pack:case Surface:case Materials:case Legacy:return 1;
        case Home:case Viewport:case Preferences:return 0;
        default:return 2;
    }
}
bool needsV2(K k){
    return k==K::Buffer || k==K::Mode || k==K::Pass || k==K::Number || k==K::Original || k==K::Read;
}
bool waterLocked(const Row& r) {
    if(!session.v2 || sly3::quality::studioLimits().water) return false;
    return (r.kind==K::Pass && catalog::passes[r.arg].id=="water") ||
           (r.kind==K::Number && catalog::controls[r.arg].pass=="water");
}
bool usable(const Row& r) {
    if(r.kind==K::Page){
        if(r.arg==-2)return shaderOptionsAvailable;
        if(r.arg<0)return true;
        if(r.arg==Surface || r.arg==Pack)return browser.available();
        if(panelVersion(r.arg)==2)return session.v2;
        return panelVersion(r.arg)==0 || session.active();
    }
    if(r.kind==K::First || r.kind==K::Fov || r.kind==K::Save ||
        r.kind==K::Reset || r.kind==K::Revert)return true;
    if(r.kind==K::PackChoice || r.kind==K::Select || r.kind==K::Reload)return browser.available();
    if(!session.active() || (needsV2(r.kind) && !session.v2))return false;
    if(waterLocked(r))return false;
    if(r.kind==K::Watch)return browser.canWatch();
    if(r.kind==K::Read)return false;
    if(r.kind==K::Number){
        const auto& d=catalog::controls[r.arg];
        if(!pass(d.pass) || (d.pass=="world" && !world()) ||
           (screenOnly(d.pass) && method()=="raster")) return false;
        if(d.id=="gradeLut" && session.base.lut.empty()) return false;
        if(d.pass=="resolve" && !session.resolves)return false;
        if(session.next.prerequisite(session.base,d.id)!=Tuning::Needs::None)return false;
    }
    return true;
}
}

// Public pause and camera interface. Callers hold row numbers only, never
// pointers into the shader library or its replaceable frame targets.
bool available(){return true;}
int cameraFov(){return session.camera.fov;}
bool firstPerson(){return session.camera.first;}
void cameraState(bool eligible,bool applied){session.eligible=eligible;session.userEye=applied;}
int count(int page){return page>=0 && page<Total?int(tree()[page].rows.size()):0;}
string title(int page){return page>=0 && page<Total?tr(tree()[page].name):string{};}
bool enabled(int page,int row){const auto r=lookup(page,row);return r && usable(*r);}
int child(int page,int row){const auto r=lookup(page,row);return r && r->kind==K::Page?r->arg:-1;}
string label(int page,int row){const auto r=lookup(page,row);return r?tr(r->name):string{};}

string value(int page,int row){
    const auto r=lookup(page,row);
    if(!r)return {};
    const auto& s=session;
    const auto& v=s.next;
    switch(r->kind) {
        case K::Page:
            if(r->arg==Pack)return currentTitle();
            if(r->arg==Preferences)return status();
            if(r->arg==Render && s.v2)return techniqueTitle();
            if(r->arg==Viewport && s.camera.first)return tr("First person","Eerste persoon");
            return {};
        case K::First:return toggle(firstPerson());
        case K::Fov:return cameraFov()?number(cameraFov(),"°"):tr("Game","Spel");
        case K::PackChoice:return choice()?browser.library.displayTitle(name(choice())):toggle(false);
        case K::Enable:return toggle(!s.bypassed);
        case K::Watch:return toggle(browser.watching());
        case K::Strength:return pct(percent(v.intensity,s.strength));
        case K::Pom:case K::Pbr:
            return effective(*r)>limit(*r)?pct(effective(*r))+" / "+pct(limit(*r)):pct(effective(*r));
        case K::Paths:return std::to_string(requested(v.bounces,browser.requested.paths));
        case K::Rough:return pct(percent(v.roughness,s.roughness));
        case K::Metal:return pct(percent(v.metallic,s.metallic));
        case K::Key:return pct(percent(v.keyLight,s.keyLight));
        case K::Mode:return techniqueTitle();
        case K::Buffer:return s.v2?tr(catalog::debug[inspection()].label):"-";
        case K::Read:return s.worldReady?tr("In use","In gebruik"):tr("Inactive","Inactief");
        case K::Pass:
            if(catalog::passes[r->arg].id=="reflection" && fallbackReflection()) return tr("Fallback","Terugval");
            return s.v2?toggle(!waterLocked(*r) && pass(catalog::passes[r->arg].id)):"-";
        case K::Number:{
            const auto idx=size_t(r->arg);
            const auto& d=catalog::controls[idx];
            const double n=v.numbers[idx].value_or(s.base.values[idx]);
            if(s.v2 && !waterLocked(*r)) {
                const float applied=sly3::quality::studioLimits().apply(d.id,float(n));
                if(applied<float(n))return number(n)+" / "+number(applied);
            }
            if(d.id=="aaMode") {
                if(!s.resolves) return tr("Bypassed","Overgeslagen");
                if(int(n)==1) return tr("FXAA-style","FXAA-stijl");
                const char* methods[]={"Native","FXAA-style","Subpixel","TAA"};
                return methods[std::clamp(int(n),0,3)];
            }
            if(d.id=="aoMethod")return int(n)?"GTAO":"SSAO";
            if(d.count && n>=0 && n<d.count) return tr(catalog::choices[d.start+unsigned(n)]);
            return number(n,d.unit);
        }
        default:return {};
    }
}

string help(int page,int row){
    const auto r=lookup(page,row);
    if(!r)return {};
    if(!browser.message.empty() && page==Pack)return browser.message;
    if(r->kind==K::Page && r->arg==-2 && !shaderOptionsAvailable)
        return tr("No active mod supplies a level atmosphere.","Geen actieve mod levert een levelsfeer.");
    if((r->kind==K::Page && r->arg>=0 && panelVersion(r->arg)>0 && !browser.available()))
        return tr("Import and approve a Shader Studio look in SafeHouse first.",
                  "Importeer een stijl van Shader Studio in SafeHouse en keur die goed.");
    if((r->kind==K::Page && r->arg>=0 && panelVersion(r->arg)==2 && !session.v2) ||
       (needsV2(r->kind) && !session.v2))
        return tr("Select a v2 look in Active shader. Original v1 looks keep their own controls.",
                  "Kies een v2-stijl bij Actieve shader. V1-stijlen hebben hun eigen bediening.");
    if(page==Reflections && fallbackReflection())
        return tr("World reflections are active. These settings affect SSR views and fallback.",
                  "Wereldreflecties actief. Deze waarden gelden voor SSR-weergaven en terugval.");
    if(waterLocked(*r))
        return tr("Water is off in Custom graphics. The look keeps its water settings.",
                  "Water staat uit bij Aangepast. De stijl behoudt de waterinstellingen.");
    if(r->kind==K::Pass){
        auto id=catalog::passes[r->arg].id;
        if(screenOnly(id) && method()=="raster")
            return tr("Raster bypasses this effect. Choose a method in Renderer and buffers.",
                      "Raster slaat dit effect over. Kies een techniek bij Renderer en buffers.");
        if(id=="world" && !world() && method()=="screen")
            return tr("World lighting requires Hybrid or BVH.","Wereldlicht vereist Hybride of BVH.");
        if(id=="resolve" && !session.resolves)
            return tr("Disable MSAA and FSR for post-process AA.","Zet MSAA en FSR uit voor AA achteraf.");
        return tr("Changes the native passes. The game may need to rebuild their shaders.",
                  "Wijzigt de tekenstappen. Het spel moet de shaders mogelijk opnieuw opbouwen.");
    }
    if(r->kind==K::Pom || r->kind==K::Pbr) {
        return tr("Needs material maps. Selected quality caps this at ","Vereist materiaalkaarten. De gekozen kwaliteit begrenst dit tot ")+pct(limit(*r))+".";
    }
    if(r->kind==K::Number){
        const auto& d=catalog::controls[r->arg];
        if(!pass(d.pass))return tr("Switch on the effect at the top of this page.","Zet het effect bovenaan deze pagina aan.");
        if(d.id=="gradeLut" && session.base.lut.empty())
            return tr("Add a colour table in Shader Studio first.","Voeg eerst een kleurentabel toe in Shader Studio.");
        if(screenOnly(d.pass) && method()=="raster")return tr("Choose a screen or world method first.","Kies eerst een scherm- of wereldtechniek.");
        if(d.pass=="world" && !world())return tr("Choose Hybrid or BVH first.","Kies eerst Hybride of BVH.");
        if(d.pass=="resolve" && !session.resolves)
            return tr("Turn off MSAA and FSR in Display options for post-process AA.",
                      "Zet MSAA en FSR uit bij Beeldinstellingen voor AA achteraf.");
        using Need=Tuning::Needs;
        switch(session.next.prerequisite(session.base,d.id)) {
        case Need::EdgeAA:return tr("Choose an edge AA method first.","Kies eerst een AA-methode voor randen.");
        case Need::TemporalAA:return tr("Select Temporal AA first.","Kies eerst temporele AA.");
        case Need::Lighting:return tr("Enable Atmosphere or world lighting.","Schakel Atmosfeer of wereldlicht in.");
        case Need::Geometry:return tr("Enable World and choose Hybrid or BVH.","Zet Wereld aan en kies Hybride of BVH.");
        case Need::LampShadows:return tr("Increase geometry shadows first.","Verhoog eerst Geometrieschaduwen.");
        case Need::AboveHorizon:return tr("Raise the light above the horizon.","Plaats het licht boven de horizon.");
        case Need::KeyLight:return tr("Increase directional light first.","Verhoog eerst Gericht licht.");
        case Need::Rain:return tr("Increase rain streaks first.","Verhoog eerst Regenstrepen.");
        case Need::Shafts:return tr("Increase light shafts first.","Verhoog eerst Lichtbundels.");
        case Need::Lights:return tr("Enable Lights first.","Zet eerst Lampen aan.");
        case Need::LocalFog:return tr("Turn on local fog first.","Zet eerst lokale mist aan.");
        case Need::NoScatter:return tr("Set lamp scatter to zero to use mist lighting.","Zet lampverstrooiing op nul voor licht in mist.");
        case Need::None:break;
        }
        if(Tuning::usesGeometry(d.id) && !session.worldReady)
            return tr("No geometry for this view. The setting is retained.",
                      "Geen geometrie in beeld. Je instelling blijft bewaard.");
        const auto n=float(session.next.numbers[r->arg].value_or(session.base.values[r->arg]));
        const auto applied=sly3::quality::studioLimits().apply(d.id,n);
        if(applied<n)
            return tr("Look / limit. Custom graphics caps this at ",
                      "Stijl / limiet. Aangepast begrenst deze waarde tot ")+number(applied,d.unit)+".";
    }
    if(r->kind==K::Buffer && session.next.inspection>0 && !visibleBuffer(size_t(session.next.inspection)))
        return tr("That buffer is currently unavailable. Showing the final image.",
                  "Deze buffer is nu niet beschikbaar. Je ziet het eindbeeld.");
    if(r->kind==K::Buffer)return tr("Inspect available buffers. Final returns to normal. This view is temporary.",
                                   "Inspecteer beschikbare buffers. Eindbeeld herstelt de weergave. Deze keuze is tijdelijk.");
    if(r->kind==K::Mode)return tr("Raster, screen, hybrid or software BVH. Hardware rays stay opt-in.",
                                 "Raster, scherm, hybride of BVH via software. Hardwarestralen blijven optioneel.");
    if(r->kind==K::Watch && !usable(*r))return tr("Only active local files can be watched.","Volgen kan alleen bij actieve lokale bestanden.");
    if(r->kind==K::Save && session.notice==Notice::SaveFailed)
        return tr("Settings could not be written. Your preview remains active.","Opslaan is mislukt. Je voorbeeld blijft actief.");
    if(session.notice==Notice::Rejected)return tr("Could not apply. Last working settings restored.",
                                                  "Toepassen mislukt. De vorige werkende instellingen zijn hersteld.");
    if(r->kind==K::First && session.camera.first && !session.userEye)
        return tr("Resume on foot to try it. Special scenes keep the game camera.","Hervat te voet. Speciale scènes behouden de spelcamera.");
    if(r->kind==K::Page && r->hint.en.empty())return tr("Confirm to open this group.","Bevestig om deze groep te openen.");
    if(r->hint.en.empty())return tr("Left and right to adjust. Back keeps the preview.","Pas aan met links en rechts. Terug behoudt het voorbeeld.");
    return tr(r->hint);
}

void change(int page,int row,int direction) {
    const auto* r=lookup(page,row);
    if(!r || !usable(*r) || direction < -1 || direction > 1)return;
    const int dir=direction==0?1:direction;
    const auto step=[&](int n,int lo,int hi,int by=1) {
        return !direction && n>=hi?lo:std::clamp(n+by*dir,lo,hi);
    };
    auto cycle=[&](int index,int count){return (index+dir+count)%count;};
    const auto flag=[&](bool current){ return direction==0?!current:direction>0; };
    auto& s=session;
    auto& v=s.next;
    switch(r->kind) {
        case K::Page:case K::Read:return;
        case K::First:s.camera.first=flag(s.camera.first);s.notice=Notice::Ready;return;
        case K::Fov:
            s.camera.fov=direction==0?0:std::clamp((s.camera.fov?s.camera.fov:70)+dir,40,100);
            s.notice=Notice::Ready;
            return;
        case K::Save:
            if(direction)return;
            s.saveRequested=true;s.finishSave();return;
        case K::Reset:
            if(direction)return;
            s.camera={};v={};s.bypassed=false;s.request();return;
        case K::Revert:
            if(direction)return;
            s.camera=s.savedCamera;v=s.saved;s.bypassed=false;s.request();return;
        case K::PackChoice:s.candidate=cycle(choice(),int(browser.library.ids.size()+1));return;
        case K::Select:
            if(!direction) {
                const auto chosen=name(choice());
                browser.select(chosen,browser.requested.watch);
                s.candidate=-1;
            }
            return;
        case K::Watch:
            if(flag(browser.requested.watch)!=browser.requested.watch)
                browser.select(browser.active,!browser.requested.watch);
            return;
        case K::Reload:
            if(!direction){s.candidate=-1;browser.scan();browser.select(browser.active,browser.requested.watch);}
            return;
        case K::Enable:
            if(flag(!s.bypassed)==!s.bypassed) return;
            s.bypassed=!s.bypassed;break;
        case K::Strength:v.intensity=step(percent(v.intensity,s.strength),0,100,5);break;
        case K::Rough:v.roughness=step(percent(v.roughness,s.roughness),5,100,5);break;
        case K::Metal:v.metallic=step(percent(v.metallic,s.metallic),0,100,5);break;
        case K::Key:v.keyLight=step(percent(v.keyLight,s.keyLight),0,400,5);break;
        case K::Pom:v.parallax=step(effective(*r),0,200,5);break;
        case K::Pbr:v.pbr=step(effective(*r),0,200,5);break;
        case K::Paths:v.bounces=cycle(requested(v.bounces,browser.requested.paths),3);break;
        case K::Original:if(direction)return;v.inspection=0;break;
        case K::Mode:
            v.technique=cycle(int(findRow(catalog::techniques,method())),int(size(catalog::techniques)));
            v.inspection=0;break;
        case K::Buffer:{
            int target=inspection();
            for(size_t n=0;n<size(catalog::debug);++n) {
                target=cycle(target,int(size(catalog::debug)));
                if(visibleBuffer(size_t(target)))break;
            }
            v.inspection=target;
            break;
        }
        case K::Pass:{
            auto id=catalog::passes[r->arg].id;
            if(flag(pass(id))==pass(id))return;
            if(pass(id) && std::none_of(std::begin(order),std::end(order),
                [&](string_view key){return key!=id && pass(key);})){
                s.notice=Notice::Rejected;
                return;
            }
            v.passes[r->arg]=!pass(id);
            v.inspection=0;
            break;
        }
        case K::Number:{
            const auto idx=size_t(r->arg);
            const auto& d=catalog::controls[idx];
            const auto& range=contract::parameters[idx];
            double n=v.numbers[idx].value_or(s.base.values[idx]);
            if(d.count)n=cycle(int(n),int(d.count));
            else if(!direction){v.numbers[idx].reset();break;}
            else n=std::round((n+d.step*dir)*10000.)/10000.;
            v.set(idx,std::clamp(n,range.low,range.high));
            if(d.id=="aaMode")v.inspection=0;
            break;
        }
    }
    if(v==s.accepted && r->kind!=K::Enable && !s.pending)return;
    s.request();
    if(s.trace) std::printf("studio-menu: edit page=%d row=%d key=%d next=%s\n",
                            page,row,r->arg,v.encode().c_str());
}
}
