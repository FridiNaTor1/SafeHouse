#pragma once
#include "resource_store.h"
#include "mod_guest.h"
#include "../ui/shell.h"
#include "../ui/widgets.h"
#include "../../platform/shader_text.h"
#include "../../platform/sly3_material_support.h"

#include <chrono>
#include <cmath>
#include <future>
#include <memory>

namespace cane::ui {
namespace packsui = mods::resource;

inline std::string resourceError(const std::exception& e) {
    const std::string_view reason=e.what();
    if (reason=="Cancelled") return tr("Cancelled");
    if (reason=="Select a newer pack version.") return tr("Choose a newer version of this resource pack.");
    if (reason==packsui::changed) return tr("The resource pack was changed. Your files have been kept.");
    if (reason=="This folder already contains a different pack.") return tr("This folder already contains a different pack.");
    if (reason=="Not enough free space for this resource pack.") return tr("Not enough free space for this resource pack.");
    return trf("Cannot use this resource pack: %s",e.what());
}

inline bool supportsPackShaders() {
#ifdef _WIN32
    return modguest::supported();
#else
    return false;
#endif
}

inline bool supportsPackMaterials() {
    return slyforge::packs::materialAtlasShader && modguest::supported();
}

inline void resourceDependency(const packsui::Info& info,bool enabled) {
    if (!supportsPackMaterials())
        textWrapped(tr("HD textures only. This build cannot load materials or shaders."),fonts().body,color::warning);
    else if (!info.preset.empty() && !supportsPackShaders())
        textWrapped(tr("HD textures and materials work here. The included shader requires SafeHouse for Windows."),fonts().body,color::text2);
    else if (!info.preset.empty()) {
        const auto preset=slyforge::packs::title(info.preset);
        const char* message=supportsPackShaders() && enabled ? tr("The shader is available under Shaders.") :
            tr("Textures work without Shader Engine. Enable it for the included shader.");
        textWrapped((preset+" · "+message).c_str(),fonts().body,color::text2);
    }
}

class ResourceDialog {
    using Review=packsui::Review;
    using Action=packsui::Action;
    using Progress=packsui::Progress;
    std::optional<Review> item;
    std::shared_ptr<Progress> progress;
    std::future<void> worker;
    bool pending=false, textures=true, shader=false;
    std::string error;
public:
    bool active() const { return item.has_value(); }
    bool busy() const { return worker.valid(); }
    ~ResourceDialog() { if (progress) progress->cancel=true; }

    void open(Review review, const fs::path& mods) {
        textures=true;
        shader=false;
        if (review.current) {
            slyforge::packs::Library lib;
            lib.root=mods;
            lib.resources=true;
            textures=lib.selection().id==review.info.id;
            if (review.samePreset && supportsPackShaders()) {
                lib.resources=false;
                shader=lib.selection().id==review.info.preset;
            }
        }
        if (review.same) {
            progress=std::make_shared<Progress>();
            worker=std::async(std::launch::async,[mods,info=review.info,p=progress] {
                packsui::verifyCurrent(mods,info,*p);
            });
        }
        item=std::move(review);
        error.clear();
        pending=true;
    }

    bool draw(const fs::path& mods,bool enabled,std::string& status) {
        if (!item) return false;
        const auto& r=*item;
        const bool remove=r.action==Action::Remove;
        const bool restore=r.action==Action::Restore;
        const char* action=remove?tr("Remove resource pack"):restore?tr("Restore previous version"):
            r.current?tr("Update resource pack"):tr("Install resource pack");
        const auto title=std::string(action)+"###resource-review";
        if (pending) { ImGui::OpenPopup(title.c_str()); pending=false; }
        auto* viewport=ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->GetWorkCenter(),ImGuiCond_Always,{.5f,.5f});
        ImGui::SetNextWindowSize({std::min(px(610),viewport->WorkSize.x-px(24)),
                                  std::min(px(remove?352:510),viewport->WorkSize.y-px(32))});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,px(12));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,px(1));
        const bool visible=ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_NoSavedSettings|
                                                      ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove);
        ImGui::PopStyleVar(2);
        if (!visible) return false;
        bool done=false, dismiss=false;
        if (busy() && worker.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                worker.get();
                if (!r.same) {
                    status=remove?tr("Resource pack removed."):restore?tr("Previous version restored."):
                        tr("Resource pack installed. Restart Sly 3 to apply changes.");
                    done=dismiss=true;
                }
            } catch (const std::exception& e) {
                error=resourceError(e);
            }
            progress.reset();
        }

        const bool back=ImGui::IsKeyPressed(ImGuiKey_Escape,false) ||
                        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false);
        const auto& info=r.info;
        const bool unsupported=!remove && info.materialOnly() && !supportsPackMaterials();
        const bool closeOnly=r.same || unsupported || !error.empty();
        const float width=ImGui::GetContentRegionAvail().x;
        const auto first=closeOnly && !busy()?tr("Close"):tr("Cancel");
        const float buttons=measure(fonts().body,first).x+px(40) +
            (closeOnly || busy() ? 0.f : measure(fonts().tab,action).x+px(48));
        const bool stacked=buttons>width;
        const float footer=controlHeight()+px(12)+(stacked?controlHeight()+ImGui::GetStyle().ItemSpacing.y:0);
        beginCard("##resource-summary",{0,-footer},14,true);
        if (ImGui::IsWindowAppearing() || busy()) ImGui::SetScrollY(0.f);
        else padScrollHere(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
        textWrapped(info.name.c_str(),fonts().heading,color::text);
        std::string version=tr("Version");
        if (r.current && !remove && !r.same) version+=" "+r.current->version+" ->";
        version+=" "+info.version+"  ·  PAL / USA";
        if (!info.author.empty()) version+="  ·  "+info.author;
        caption(version.c_str());
        gap(5);
        textWrapped(trf("Textures %u · Material maps %u",info.textures,info.materials).c_str(),fonts().body,color::text);
        if (!remove && !restore && !r.same) {
            const auto space=trf("%.2f GB",std::ceil(double(r.bytes+(16ull<<20))/1.e7)/100.);
            caption(trf("Required space: %s",space.c_str()).c_str(),color::text2);
        }
        gap(8);
        if (!error.empty()) {
            textWrapped(error.c_str(),fonts().body,color::warning);
        } else if (busy()) {
            const auto phase=progress->phase.load();
            const auto total=progress->total.load();
            textWrapped(r.same ? tr("Checking the installed version…") :
                        phase==Progress::Phase::Installing ? tr("Finishing installation…") :
                        phase==Progress::Phase::Checking ? tr("Checking files…") :
                        info.materialOnly() ? tr("Importing mod package…") : tr("Installing textures…"),fonts().tab,color::text);
            const auto files=progress->fileCount.load();
            if (files && phase!=Progress::Phase::Installing) {
                const auto fraction=std::min(1.0, total ? double(progress->bytes.load())/double(total) :
                                                        double(progress->files.load())/double(files));
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram,vec(color::cta));
                ImGui::ProgressBar(float(fraction),{-1,px(12)},"");
                ImGui::PopStyleColor();
                char percent[64];
                std::snprintf(percent,sizeof percent,"%.1f%%     %u / %u",fraction*100.0,
                    progress->files.load(),files);
                caption(percent,color::text);
            }
        } else if (remove) {
            textWrapped(tr("Only this resource pack, its included shader and its backup will be removed."),fonts().body,color::warning);
        } else if (r.same) {
            textWrapped(tr("This version is already installed."),fonts().body,color::text);
        } else if (unsupported) {
            resourceDependency(info,enabled);
        } else if (!dismiss) {
            if (r.current && !restore) caption(tr("The previous version will remain available."));
            toggleRow(info.materialOnly()?tr("Enabled"):tr("Use these textures"),&textures,nullptr,px(45));
            if (!info.preset.empty() && supportsPackShaders() && enabled) {
                toggleRow(tr("Use the included shader"),&shader,slyforge::packs::title(info.preset).c_str());
                textWrapped(tr("Only enable shaders from a source you trust."),fonts().caption,color::warning);
            } else resourceDependency(info,enabled);
            textWrapped(slyforge::packs::labels(l10n::current()).restart,fonts().caption,color::text2);
        }
        endCard();
        const ImVec2 size{stacked?width:0.f,controlHeight()};
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,width-buttons));
        if (busy()) {
            const bool canCancel=progress->canCancel();
            ImGui::BeginDisabled(!canCancel);
            if ((button(first,Tone::Secondary,size) || back) && canCancel) progress->cancel=true;
            ImGui::EndDisabled();
        } else if (!dismiss) {
            dismiss=button(first,Tone::Secondary,size) || back;
            if (!closeOnly) {
                if (!stacked) ImGui::SameLine(0,px(8));
                if (button(action,remove?Tone::Danger:Tone::Primary,size) && !dismiss) {
                    progress=std::make_shared<Progress>();
                    worker=std::async(std::launch::async,[mods,review=r,p=progress,use=textures,effect=shader&&enabled] {
                        packsui::apply(mods,review,*p,use,effect);
                    });
                }
            }
        }
        if (dismiss) {
            ImGui::CloseCurrentPopup();
            item.reset();
            pending=false;
        }
        ImGui::EndPopup();
        return done;
    }
};
} // namespace cane::ui
