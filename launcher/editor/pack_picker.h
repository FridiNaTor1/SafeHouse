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
        if (const auto it=lib.stock.find(id);it!=lib.stock.end())
            return lib.displayTitle(id,it->second.pipeline.empty() ? 0u : 2u);
        auto label=slyforge::packs::title(id);
        const auto origin=included.find(id);
        return label+"  ·  "+(origin!=included.end()?origin->second:std::string(lang.local));
    }
    void refresh(bool reload) {
        try {
            error.clear();
            lib.scan();
            readOrigins();
            if(!lib.resources) {
                materialPack.clear();
                auto active=slyforge::packs::selectedResources(lib.root);
                hasMaterials=!active.empty() && slyforge::packs::plain(active/"Materials.json",false);
                if(!active.empty()) materialPack=slyforge::packs::title(cane::utf8(active.filename()));
            }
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
        lib.manifestName=manifestName;
        included.clear();
        ready=false;
        pending=true;
        resetMaterials=false;
        filter[0]=0;
        panel=0;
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
    char filter[96]{};
    int panel = 0;
    std::string materialPack;
    bool hasMaterials = false;
    bool validChoice() const {
        return draft.id.empty() || std::find(lib.ids.begin(),lib.ids.end(),draft.id)!=lib.ids.end();
    }
    void openPackFolder() {
        try {
            std::filesystem::create_directories(lib.folder());
            slyforge::packs::require(slyforge::packs::plain(lib.folder(),true),"Folder unavailable");
            cane::openFolder(lib.folder());
        } catch(const std::exception& e) { error=e.what(); }
    }
    // A package and its resource-pack preset can share a title. Keep their source
    // and stable ID visible, with full names available on focus as well as hover.
    void profileList(const slyforge::packs::Labels& lang, bool compact) {
        auto pick=[&](const std::string& id,const std::string& name){
            ImGui::PushID(id.empty()?"##disabled":id.c_str());
            const bool selected=draft.id==id;
            const auto start=ImGui::GetCursorScreenPos();
            const auto width=ImGui::GetContentRegionAvail().x;
            const float h=px(36);
            if(ImGui::Selectable("##profile",selected,0,{0,h})) draft.id=id;
            const bool focused=ImGui::IsItemFocused();
            if(selected && compact) ImGui::SetItemDefaultFocus();
            if(!compact && selected && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY(.5f);
            const auto nameSize=measure(fonts().body,name.c_str());
            const float avail=std::max(px(12),width-px(40));
            auto* dl=ImGui::GetWindowDrawList();
            const ImVec2 pos{start.x+px(8),start.y+(h-nameSize.y)*.5f};
            const ImVec2 limit{pos.x+avail,start.y+h};
            FontScope font(fonts().body);
            ImGui::PushStyleColor(ImGuiCol_Text,vec(selected?color::text:color::text2));
            ImGui::RenderTextEllipsis(dl,pos,limit,limit.x,limit.x,name.c_str(),nullptr,&nameSize);
            ImGui::PopStyleColor();
            if(selected) drawIcon(dl,Icon::Check,{start.x+width-px(16),start.y+h*.5f},px(16),ink(color::accent));
            if(!id.empty() && (ImGui::IsItemHovered() || (focused && nameSize.x>avail)))
                ImGui::SetTooltip("%s\n%s",name.c_str(),id.c_str());
            ImGui::PopID();
        };
        pick("",lang.off);
        for(const auto& id:lib.ids) {
            const auto label=display(id,lang);
            if(!compact && *filter && !ImStristr(label.c_str(),nullptr,filter,nullptr) && !ImStristr(id.c_str(),nullptr,filter,nullptr)) continue;
            pick(id,label);
        }
    }
    void adjustEffects() {
        const auto slider=[](const char* label,int& n,int maximum) {
            float v=float(n)/maximum;
            if (sliderRow(label,&v,5.f/maximum,nullptr,"%.0f%%",float(maximum),px(46),1.f/maximum))
                n=std::clamp(int(std::lround(v*maximum)),0,maximum);
        };
        slider(tr("Shader strength"),draft.mix,100);
        slider(tr("Saturation"),draft.saturation,200);
        slider(tr("Sharpness"),draft.sharpness,100);
        slider(tr("Bloom"),draft.bloom,100);
        if(button(tr("Restore defaults"),Tone::Secondary,{0,px(34)},Icon::Refresh)) {
            draft.mix=draft.saturation=100;
            draft.sharpness=draft.bloom=0;
        }
    }
    void shaderOptions(const slyforge::packs::Labels& lang) {
        const bool disabled=draft.id.empty() || !validChoice();
        const auto label=draft.id.empty()?std::string(lang.off):display(draft.id,lang);
        textWrapped(label.c_str(),fonts().heading,color::text);
        if(!validChoice()) textWrapped(lang.missing,fonts().body,color::warning);
        else if(!draft.id.empty()) caption(draft.id.c_str(),color::text2);
        if(!error.empty()) textWrapped(error.c_str(),fonts().body,color::warning);
        gap(6);
        const char* tabs[]={tr("Effects"),tr("Materials"),tr("Advanced")};
        float tabWidth=ImGui::GetContentRegionAvail().x/3.f;
        bool fits=true;
        for(auto t:tabs) fits &= std::max(measure(fonts().tab,t).x,measure(fonts().body,t).x)+px(18)<=tabWidth;
        if(fits) segmented("##sections",&panel,tabs);
        else {
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##sections",&panel,tabs,3);
        }
        gap(8);
        if(panel==1) {
            if(!materialPack.empty()) textWrapped((std::string(lang.resources)+"  ·  "+materialPack).c_str(),fonts().body,color::text);
            if(!hasMaterials) caption(tr("Requires a material pack."),color::warning);
            if(materialRows(draft,200,false)) resetMaterials=true;
            gap(8);
            caption(tr("Presets limit material depth, lighting and water effects where supported."),color::text2);
            return;
        }
        ImGui::BeginDisabled(disabled);
        if(panel==0) adjustEffects();
        else {
            textWrapped(lang.paths,fonts().tab,color::text);
            const char* modes[]={lang.off,lang.one,lang.two};
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##paths",&draft.paths,modes,3);
            caption(lang.scope,color::text2);
            gap(10);
            ImGui::Separator();
            // Embedded profiles have no files to watch. Retain the loose profile preference.
            const bool canWatch=lib.canWatch(draft.id);
            bool watch=canWatch && draft.watch;
            ImGui::BeginDisabled(!canWatch);
            if(toggleRow(lang.watch,&watch) && canWatch) draft.watch=watch;
            ImGui::EndDisabled();
            if(canWatch)
                textWrapped(cane::utf8(lib.folder()/draft.id).c_str(),fonts().caption,color::text2);
        }
        ImGui::EndDisabled();
        gap(10);
        caption(lang.notice,color::text2);
    }
    template<class Import> void drawShaders(const slyforge::packs::Labels& lang, bool enabled, bool back, Import importShader) {
        const bool browseOnly=!enabled || !ready || lib.stock.empty();
        const bool wide=ImGui::GetContentRegionAvail().x>=px(790);
        const float total=ImGui::GetContentRegionAvail().y;
        const float height=std::max(px(50),total-controlHeight()-px(14));
        const float width=ImGui::GetContentRegionAvail().x;
        bool importing=false;
        const auto state=!engineInstalled ? tr("Not installed") : (!enabled ? lang.off : lang.on);
        const auto status=std::string("Shader Engine  ·  ")+state;
        const auto selected=draft.id.empty()?std::string(lang.off):display(draft.id,lang);
        auto toolbar=[&](bool compact){
            auto next=[&](const char* label) {
                if(ImGui::GetItemRectMax().x+px(70)+measure(fonts().body,label).x <
                   ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x) ImGui::SameLine();
            };
            if(button(tr("Import shader…"),Tone::Secondary,{compact?0.f:ImGui::GetContentRegionAvail().x,px(36)},Icon::Plus))
                importing=true;
            if(compact) next(lang.folder);
            ImGui::BeginDisabled(browseOnly);
            if(button(lang.folder,Tone::Quiet,{0,px(32)},Icon::Folder)) openPackFolder();
            next(lang.refresh);
            if(button(lang.refresh,Tone::Quiet,{0,px(32)})) refresh(false);
            ImGui::EndDisabled();
        };
        if(wide) {
            beginCard("##profiles",{std::min(px(332),width*.36f),height},14,true);
            textWrapped(status.c_str(),fonts().tab,browseOnly?color::text2:color::success);
            gap(4);
            toolbar(false);
            if(lib.ids.size()>5) inputField("##search",filter,sizeof filter,launcher::Charset::Free,tr("Search"));
            else filter[0]=0;
            ImGui::Separator();
            beginCard("##profiles-list",{0,std::max(px(94),ImGui::GetContentRegionAvail().y)},6,true);
            profileList(lang,false);
            endCard();
            endCard();
            ImGui::SameLine();
        }
        beginCard("##options",{0,height},16,true);
        if(!wide) {
            textWrapped(status.c_str(),fonts().tab,browseOnly?color::text2:color::success);
            toolbar(true);
            ImGui::SetNextItemWidth(-1);
            if(ImGui::BeginCombo("##profile-choice",selected.c_str())) {
                profileList(lang,true);
                ImGui::EndCombo();
            }
            gap(4);
        }
        if(browseOnly) {
            textWrapped(tr("Read only"),fonts().tab,color::text);
            if(!error.empty()) textWrapped(error.c_str(),fonts().body,color::warning);
            else textWrapped(tr("Review what this mod can do, then turn it on"),fonts().body,color::text2);
        } else shaderOptions(lang);
        endCard();
        if(button(tr("Cancel"),Tone::Quiet) || back || importing) ImGui::CloseCurrentPopup();
        if(importing) importShader();
        if(!browseOnly) {
            ImGui::SameLine();
            ImGui::BeginDisabled(!validChoice());
            if(button(tr("Save"),Tone::Primary)) {
                try {
                    savePackChanges(lib,original,draft,resetMaterials);
                    saved=true;
                    ImGui::CloseCurrentPopup();
                } catch(const std::exception& e) { error=e.what(); }
            }
            ImGui::EndDisabled();
        }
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
        ImGui::SetNextWindowSize({std::min(px(lib.resources?570:980),work->WorkSize.x-px(24)),
                                  std::min(px(lib.resources?(managed.empty()?395:584):640),work->WorkSize.y-px(40))});
        bool show=true;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,px(12));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,px(1));
        const bool visible=ImGui::BeginPopupModal(popup,&show,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoResize);
        ImGui::PopStyleVar(2);
        if(!visible) return;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{px(8),px(6)});
        const bool back = !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
            (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
        if (!lib.resources) {
            drawShaders(lang,enabled,back,controls);
            ImGui::PopStyleVar();
            ImGui::EndPopup();
            return;
        }
        beginCard("##options",{0,-(controlHeight()+px(10))},12,true);
        textWrapped(lang.restart,fonts().body,color::text2);
        if(!error.empty()) textWrapped(error.c_str(),fonts().body,color::warning);
        ImGui::BeginDisabled(!ready);
        const float maxX=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x;
        if(button(lang.folder,Tone::Secondary,{0,px(32)},Icon::Folder)) openPackFolder();
        const auto reload=lang.refresh;
        if(ImGui::GetItemRectMax().x+px(54)+measure(fonts().body,reload).x<maxX) ImGui::SameLine();
        if(button(reload,Tone::Quiet,{0,px(32)})) refresh(false);
        // The pack list and the outer options panel scroll independently.
        beginCard("##list",{0,px(166)},10,true);
        auto pick=[&](const std::string& id,const std::string& name){
            ImGui::PushID(id.empty()?"##disabled":id.c_str());
            if(ImGui::Selectable(name.c_str(),id==draft.id,0,{0,px(24)}) && draft.id!=id) {
                draft.id=id;
                shaderChoice=originalShader;
                shaderChanged=false;
            }
            if (!id.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s",id.c_str());
            ImGui::PopID();
        };
        pick("",lang.stock);
        for(const auto& id:lib.ids) {
            const auto m=managed.find(id);
            pick(id,m!=managed.end() ? m->second.name+"  ·  "+m->second.version :
                display(id,lang));
        }
        endCard();
        bool leave=false;
        if(!validChoice())
            textWrapped(lang.missing,fonts().body,color::warning);
        if (auto it=managed.find(draft.id);it!=managed.end()) {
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
            } else if (shaderReadable || info.materialOnly()) resourceDependency(info,enabled);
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
        // An atlas-only pack has no diffuse fallback on this build. Leave removal available.
        const auto pack=managed.find(draft.id);
        const bool unsupported=pack!=managed.end() && pack->second.materialOnly() && !supportsPackMaterials();
        ImGui::BeginDisabled(!ready || unsupported || !validChoice());
        if(button(tr("Save"),Tone::Primary)) {
            try {
                savePackChanges(lib, original, draft, resetMaterials);
                if (shaderChanged && shaderReadable && enabled && supportsPackShaders()) {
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
