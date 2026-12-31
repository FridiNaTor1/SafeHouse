#pragma once
#include "../platform/shader_packs.h"
#include "../platform/shader_text.h"
#include <cstdlib>

namespace slyforge::packs {
inline bool surfaceMapActive = false;
inline const Labels& uiText() {
    const char* code=std::getenv("SAFEHOUSE_UI_LANGUAGE");
    if(!code) code=std::getenv("SAFEHOUSE_LANGUAGE");
    return labels(code?code:"en");
}
struct MaterialLabels {
    const char *code, *depth, *light, *reset;
};
inline const MaterialLabels& materialLabels(std::string_view code) {
    static constexpr MaterialLabels list[] = {
        {"en","Parallax depth","PBR strength","Reset materials"},
        {"nl","Parallaxdiepte","PBR-sterkte","Materialen herstellen"},
        {"fr","Profondeur de parallaxe","Intensité PBR","Réinitialiser les matériaux"},
        {"de","Parallaxentiefe","PBR-Stärke","Materialien zurücksetzen"},
        {"es","Profundidad de paralaje","Intensidad PBR","Restablecer materiales"},
        {"it","Profondità parallasse","Intensità PBR","Ripristina materiali"},
        {"pt","Profundidade da paralaxe","Intensidade PBR","Repor materiais"},
        {"da","Parallaksedybde","PBR-styrke","Nulstil materialer"},
        {"fi","Parallaksin syvyys","PBR-voimakkuus","Palauta materiaalit"},
        {"nb","Parallaksedybde","PBR-styrke","Tilbakestill materialer"},
        {"sv","Parallaxdjup","PBR-styrka","Återställ material"},
        {"pl","Głębia paralaksy","Intensywność PBR","Przywróć materiały"},
        {"ru","Глубина параллакса","Сила PBR","Сбросить материалы"},
        {"ja","視差の深さ","PBR の強さ","マテリアルをリセット"},
        {"ko","시차 깊이","PBR 강도","재질 초기화"},
    };
    for (const auto& entry:list) if(code==entry.code) return entry;
    return list[0];
}
struct Browser {
    Library library;
    Choice requested, saved, applied;
    std::string active, message;
    bool refresh{}, persist{};
    bool available() const { return !library.stock.empty(); }
    bool canWatch() const { return active==requested.id && library.canWatch(active); }
    bool watching() const { return requested.watch && canWatch(); }
    void select(std::string id, bool watch) {
        requested.id = std::move(id);
        requested.watch = watch;
        refresh = persist = true;
    }
    void scan() {
        try { library.scan(); message.clear(); }
        catch(...) { message=uiText().error; }
    }
    void adjust(int Choice::*field, int dir) {
        int& current = requested.*field;
        const int value = dir ? std::clamp(current + 5*dir,0,200) : 100;
        if (value==current) return;
        current=value;
        refresh=persist=true;
    }
};
inline Browser browser;
}
