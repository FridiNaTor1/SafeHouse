#pragma once
#include "../../platform/shader_packs.h"
#include "../ui/shader_materials.h"
#include "resource_dialog.h"

namespace cane::ui {
// The popup is independent of the scrolling package list. Selection is a draft
// until Save, so cancelling never reloads an effect in a running game.
class PackPicker {
    slyforge::packs::Library lib;
    slyforge::packs::Choice original, draft;
    bool resetMaterials = false;
    std::string error;
    bool pending = false;
    bool ready = false;
    std::map<std::string,packsui::Info> managed;
    std::set<std::string> backups;
    std::string shaderChoice, originalShader;
    bool shaderChanged = false;
    bool shaderReadable = true;
    bool engineInstalled = false;
    std::string packageName;
    std::map<std::string,std::string> included;
    void readOrigins() {
        included.clear();
        if (lib.resources || lib.stock.size()==lib.ids.size()) return;
        // Only inspect small receipts on open/refresh. Never hash texture payloads
        // in the UI or let a stale receipt hide unrelated local shaders.
        slyforge::packs::Library resources;
        resources.root=lib.root;
        resources.resources=true;
        try { resources.scan(); }
        catch (const std::exception&) { return; }
        for (const auto& id:resources.ids) {
            try {
                if (!packsui::occupied(resources.folder()/id/mods::kManifestName)) continue;
                if (auto info=packsui::installed(lib.root,id); info && !info->preset.empty())
                    included.emplace(info->preset,info->name);
            } catch (const std::exception&) { /* Unverified origin remains local. */ }
        }
    }
    std::string display(const std::string& id,const slyforge::packs::Labels& lang) const {
        if (lib.stock.size()==1 && lib.stock.count(id) && packageName.size()<=64 &&
            packageName.find("##")==std::string::npos &&
            std::none_of(packageName.begin(),packageName.end(),[](unsigned char c){ return c<32 || c==127; })) {
            const auto first=packageName.find_first_not_of(' ');
            if (first!=std::string::npos)
                return packageName.substr(first,packageName.find_last_not_of(' ')-first+1);
        }
        auto label=slyforge::packs::title(id);
        if (lib.stock.count(id)) return label;
        const auto origin=included.find(id);
        return label+"  ·  "+(origin!=included.end()?origin->second:std::string(lang.local));
    }
    void refresh(bool reload) {
        try {
            error.clear();
            lib.scan();
            readOrigins();
            if (reload) original=draft=lib.selection();
            managed.clear();
            backups.clear();
            if (lib.resources) {
                for (const auto& id:lib.ids) {
                    // A legacy or damaged receipt is not a reason to block
                    // switching to another installed pack or the stock game.
                    try {
                        if (!packsui::occupied(lib.folder()/id/mods::kManifestName)) continue;
                        if (auto info=packsui::installed(lib.root,id)) {
                            if (packsui::installed(packsui::backup(lib.root,id),id)) backups.insert(id);
                            managed.emplace(id,*info);
                        }
                    } catch (const std::exception& e) {
                        if (error.empty()) error=id+" · "+resourceError(e);
                    }
                }
                slyforge::packs::Library effects;
                effects.root=lib.root;
                shaderReadable=true;
                try { originalShader=shaderChoice=effects.selection().id; }
                catch (const std::exception& e) {
                    shaderReadable=false;
                    originalShader.clear();
                    shaderChoice.clear();
                    if (error.empty()) error=std::string("Shader Engine · ")+resourceError(e);
                }
                shaderChanged=false;
            }
            ready=true;
        } catch (const std::exception& e) { error=e.what(); }
    }
    void prepare(const std::filesystem::path& mods, bool resources,
                 const std::filesystem::path& pkg, const std::string& manifestName) {
        using namespace slyforge::packs;
        lib={};
        lib.root=mods;
        lib.resources=resources;
        engineInstalled=!pkg.empty();
        packageName=manifestName;
        included.clear();
        ready=false;
        pending=true;
        resetMaterials=false;
        draft={};
        error.clear();
        if (engineInstalled) {
            try {
                require(plain(pkg,true) && plain(pkg/"binaries",true),"Missing binaries");
                // Match the runtime's bounded module reader. Parse data only.
                auto data=read(pkg/"binaries"/"main.wasm",8*1024*1024);
                lib.stock=embedded(reinterpret_cast<const uint8_t*>(data.data()),data.size());
            } catch (const std::exception& e) {
                // Preserve visibility of loose profiles even if the embedded
                // section is missing, corrupt or requires a newer host.
                refresh(false);
                ready=false;
                error=e.what();
                return;
            }
        }
        refresh(true);
    }
public:
    bool saved=false;
    void open(const std::filesystem::path& mods) { prepare(mods,true,{},{}); }
    void openShaders(const std::filesystem::path& mods, const std::filesystem::path& pkg={},
                     const std::string& manifestName={}) {
        prepare(mods,false,pkg,manifestName);
    }
    template<class ShaderControls> void draw(ResourceDialog& dialog, bool enabled, ShaderControls controls) {
        using namespace slyforge::packs;
        const auto& lang=labels(l10n::current());
        std::string name=lib.resources?std::string(lang.resources)+"###resources":std::string(lang.shaders)+"###shaders";
        const char* popup=name.c_str();
        if(pending){ ImGui::OpenPopup(popup); pending=false; }
        if(!ImGui::IsPopupOpen(popup)) return;
        auto work=ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(work->GetWorkCenter(),ImGuiCond_Always,{.5f,.5f});
        ImGui::SetNextWindowSize({std::min(px(570),work->WorkSize.x-px(24)),
                                  std::min(px(lib.resources?(managed.empty()?395:584):720),work->WorkSize.y-px(40))});
        bool show=true;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,px(12));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,px(1));
        const bool visible=ImGui::BeginPopupModal(popup,&show,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoResize);
        ImGui::PopStyleVar(2);
        if(!visible) return;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{px(8),px(6)});
        const bool back = !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
            (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
        beginCard("##options",{0,-(controlHeight()+px(10))},12,true);
        if (!lib.resources) {
            const bool browseOnly=!enabled || !ready || lib.stock.empty();
            const auto state=!engineInstalled ? tr("Not installed") : (browseOnly ? lang.off : lang.on);
            auto header=std::string("Shader Engine · ")+state;
            if (browseOnly) header+=" · "+std::string(tr("Read only"));
            textWrapped(header.c_str(),fonts().tab,color::text);
            controls();
            if (browseOnly) {
                // No save, selection, watch, material controls or directory creation.
                // Keep the list scrollable even when the engine is unavailable.
                if (ImGui::IsWindowAppearing()) ImGui::SetScrollY(0.f);
                else padScrollHere(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
                if (!error.empty()) textWrapped(error.c_str(),fonts().body,color::warning);
                else if (engineInstalled && !enabled)
                    textWrapped(tr("Review what this mod can do, then turn it on"),fonts().body,color::text2);
                gap(6);
                for (const auto& id:lib.ids) {
                    const auto label=display(id,lang);
                    textWrapped(label.c_str(),fonts().body,color::text);
                    caption(id.c_str(),color::text2);
                }
                endCard();
                if (button(tr("Close"),Tone::Primary) || back) ImGui::CloseCurrentPopup();
                ImGui::PopStyleVar();
                ImGui::EndPopup();
                return;
            }
        }
        textWrapped(lib.resources?lang.restart:lang.notice,fonts().body,color::text2);
        if(!error.empty()) textWrapped(error.c_str(),fonts().body,color::warning);
        ImGui::BeginDisabled(!ready);
        const float maxX=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x;
        if(button(lang.folder,Tone::Secondary,{0,px(32)},Icon::Folder)){
            try{
                std::filesystem::create_directories(lib.folder());
                require(plain(lib.folder(),true),"Folder unavailable");
                cane::openFolder(lib.folder());
            } catch(const std::exception& e) { error=e.what(); }
        }
        const auto reload=lang.refresh;
        if(ImGui::GetItemRectMax().x+px(54)+measure(fonts().body,reload).x<maxX) ImGui::SameLine();
        if(button(reload,Tone::Quiet,{0,px(32)})) refresh(false);
        // The pack list and the outer options panel scroll independently.
        // Expose the next control before the pad moves out of the list.
        bool lastPack = false;
        beginCard("##list",{0,px(166)},10,true);
        auto pick=[&](const std::string& id,const std::string& name){
            ImGui::PushID(id.empty()?"##disabled":id.c_str());
            std::string shown=name;
            const float available=ImGui::GetContentRegionAvail().x-px(8);
            if (!shown.empty() && !lib.resources && ImGui::CalcTextSize(shown.c_str()).x>available) {
                // Shorten whole UTF-8 characters only. PushID still identifies the style.
                do {
                    size_t cut=shown.size()-1;
                    while (cut && (static_cast<unsigned char>(shown[cut])&0xc0)==0x80) --cut;
                    shown.resize(cut);
                } while (!shown.empty() && ImGui::CalcTextSize((shown+"...").c_str()).x>available);
                shown+="...";
            }
            if(ImGui::Selectable(shown.c_str(),id==draft.id,0,{0,px(24)}) && draft.id!=id) {
                draft.id=id;
                shaderChoice=originalShader;
                shaderChanged=false;
            }
            if (!id.empty() && (ImGui::IsItemHovered() || (shown!=name && ImGui::IsItemFocused()))) {
                if (shown!=name) ImGui::SetTooltip("%s\n%s",name.c_str(),id.c_str());
                else ImGui::SetTooltip("%s",id.c_str());
            }
            if (ImGui::IsItemFocused() && GImGui->NavJustMovedToId)
                lastPack = lib.ids.empty() || id == lib.ids.back();
            ImGui::PopID();
        };
        pick("",lib.resources?lang.stock:lang.off);
        for(const auto& id:lib.ids) {
            const auto m=managed.find(id);
            pick(id,m!=managed.end() ? m->second.name+"  ·  "+m->second.version :
                display(id,lang));
        }
        endCard();
        if (lastPack && !lib.resources) ImGui::SetScrollHereY(0.0f);
        bool leave=false;
        if(!draft.id.empty() && std::find(lib.ids.begin(),lib.ids.end(),draft.id)==lib.ids.end())
            textWrapped(lang.missing,fonts().body,color::warning);
        if(!lib.resources) {
            toggleRow(lang.watch,&draft.watch);
            if (ImGui::IsItemFocused() && GImGui->NavJustMovedToId) ImGui::SetScrollHereY(0.3f);
            caption(lang.paths,color::text2);
            const char* modes[]={lang.off,lang.one,lang.two};
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##paths",&draft.paths,modes,3);
            if (ImGui::IsItemFocused() && GImGui->NavJustMovedToId) ImGui::SetScrollHereY(0.3f);
            textWrapped(lang.scope,fonts().caption,color::text2);
            gap(6);
            if (materialRows(draft)) resetMaterials = true;
        } else if (auto it=managed.find(draft.id);it!=managed.end()) {
            const auto& info=it->second;
            textWrapped(trf("Textures %u · Material maps %u",info.textures,info.materials).c_str(),fonts().body,color::text);
            if (!info.author.empty()) caption((std::string(tr("Author"))+" · "+info.author).c_str(),color::text2);
            if (!info.preset.empty() && enabled && shaderReadable && supportsPackShaders()) {
                bool useShader=shaderChoice==info.preset;
                if (toggleRow(tr("Use the included shader"),&useShader,title(info.preset).c_str())) {
                    shaderChoice=useShader ? info.preset :
                        (originalShader==info.preset ? std::string{} : originalShader);
                    shaderChanged=shaderChoice!=originalShader;
                }
                textWrapped(tr("Only enable shaders from a source you trust."),fonts().caption,color::warning);
            } else if (shaderReadable) resourceDependency(info,enabled);
            auto request=[&](packsui::Action action) {
                try {
                    dialog.open(packsui::reviewChange(lib.root,info.id,action),lib.root);
                    leave=true;
                } catch (const std::exception& e) { error=resourceError(e); }
            };
            const auto w=ImGui::GetContentRegionAvail().x;
            if (backups.contains(info.id)) {
                const auto label=tr("Restore previous version");
                if (button(label,Tone::Secondary,{std::min(w,measure(fonts().body,label).x+px(70)),px(34)},Icon::Refresh))
                    request(packsui::Action::Restore);
                if (ImGui::GetItemRectMax().x+px(62)+measure(fonts().body,tr("Remove")).x<maxX) ImGui::SameLine();
            }
            if (button(tr("Remove"),Tone::Quiet,{0,px(34)},Icon::Trash)) request(packsui::Action::Remove);
        } else textWrapped(lang.example,fonts().caption,color::text2);
        ImGui::EndDisabled();
        endCard();
        if(button(tr("Cancel"),Tone::Quiet) || back || leave) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        ImGui::BeginDisabled(!ready || (!draft.id.empty() && std::find(lib.ids.begin(),lib.ids.end(),draft.id)==lib.ids.end()));
        if(button(tr("Save"),Tone::Primary)) {
            try {
                savePackChanges(lib, original, draft, resetMaterials);
                if (lib.resources && shaderChanged && shaderReadable && enabled && supportsPackShaders()) {
                    Library effects;
                    effects.root=lib.root;
                    auto choice=effects.selection();
                    choice.id=shaderChoice;
                    effects.save(choice);
                }
                saved=true;
                ImGui::CloseCurrentPopup();
            } catch(const std::exception& e) { error=e.what(); }
        }
        ImGui::EndDisabled();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
};
}
