#include "voyage.h"

#include "../disc.h"
#include "../epmenu3.h"
#include "../game/sly3.h"
#include "../game/task3.h"
#include "../mod_test_world.h"
#include "../savedata.h"
#include "../sw.h"
#include "../transition.h"
#include "../../platform/platform.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>

namespace slyforge::voyage {
namespace {
struct State {
    std::string file;
    int frontier=sly3::EP_Venice;
    bool visiting=false, returning=false;
    GAMESAVE snapshot{};
} state;

bool done(const char* key) {
    const auto flag=RefGetProgress({key,"is_complete"});
    if (flag.m_tagk==TAGK_Bool && flag.m_bool) return true;
    const auto status=RefGetProgress({key,"state"});
    return status.m_tagk==TAGK_S32 && status.m_n>=2;
}

void refresh() {
    // The sea itself uses Pirate's world ID, so episodeBest is never proof
    // of completing a chapter. Follow the actual job table for this disc.
    state.frontier=sly3::EP_Venice;
    while (state.frontier < sly3::EP_Max && FEpisodeComplete3(state.frontier)) ++state.frontier;
}

bool startAfterTraining() {
    ResetGameSave3(g_gamesave,true);
    CRef complete,closed,first;
    complete.SetBool(true);
    closed.SetS32(3);
    first.SetS32(sly3::EP_Venice);
    // The open-water campaign starts after the prologue and the Hazard
    // Room. Persist their final tasks as well, since those worlds re-save
    // the job flags from their last tasks when revisited.
    for (auto key:{"m0_jbintro","m0_navigate","m0_climb"})
        if (!FSetProgress({key,"is_complete"},complete)) return false;
    for (auto key:{"t0_intro","t0_attract_mode","t0_jbintro_complete","t0_navigate_complete","t0_climb_complete"})
        if (!FSetProgress({key,"state"},closed)) return false;
    for (auto key:{"t0_jbintro_complete","t0_navigate_complete","t0_climb_complete"})
        FSetProgress({key,"is_complete"},complete);
    return FSetProgress({"episodeCurrent"},first) && FSetProgress({"episodeBest"},first) &&
        FEpisodeComplete3(sly3::EP_Intro) && FEpisodeComplete3(sly3::EP_Trainer);
}

void report(const char* event) {
    const auto best=RefGetProgress({"episodeBest"});
    std::printf("voyage: %s next=%d best=%d crew=%d%d%d explore=%d\n",event,nextEpisode(),
        best.m_tagk==TAGK_S32?best.m_n:-1,int(crewAvailable(24)),int(crewAvailable(25)),int(crewAvailable(26)),int(exploring()));
}
}

bool active() { return !state.file.empty(); }
bool exploring() { return active() && state.visiting; }
void clear() { state={}; }
int episodeFor(std::string_view code) {
    constexpr std::string_view codes[]={"v_ext","o_ext","h_ext","c_ext","p_ext","m_ext"};
    for (int i=0;i<6;++i) if (code==codes[i]) return sly3::EP_Venice+i;
    return -1;
}
int nextEpisode() { return active() && state.frontier<sly3::EP_Max ? state.frontier : -1; }
bool open(int chapter) {
    return !active() || (chapter>=sly3::EP_Venice && chapter<=state.frontier && chapter<sly3::EP_Max);
}
bool crewAvailable(int oid) {
    if (oid==24) return true;
    if (oid!=25 && oid!=26) return false;
    if (!active()) return true;
    return done(oid==25?"t1_recon_complete":"t1_heist_complete");
}
bool begin(std::string_view owner) {
    if (practice) return true;
    if (owner.empty() || owner.size()>128 || !std::all_of(owner.begin(),owner.end(),[](char c) {
            return (c>='a'&&c<='z') || (c>='0'&&c<='9') || c=='-' || c=='_' || c=='.';
        }) || owner=="." || owner==".." || cane::userOverride.empty() || !sly3::FModTestWorld(g_psw)) return false;
    auto file=cane::userDirectory()/"Voyages"/std::string(owner)/"campaign.sav";
    if (active()) return state.file==cane::utf8(file);
    const auto before=g_gamesave;
    std::string err;
    std::error_code ec;
    bool existing=std::filesystem::exists(file,ec);
    if (ec || !(existing ? FLoadGameSave(cane::utf8(file),err) && FGameSaveIdentityValid(g_gamesave)
                         : startAfterTraining())) {
        g_gamesave=before;
        std::fprintf(stderr,"voyage: could not initialize campaign, file left untouched (%s)\n",err.c_str());
        return false;
    }
    state.file=cane::utf8(file);
    g_gametasks3={};
    refresh();
    report(existing ? "resumed" : "after training");
    return true;
}
bool save() {
    if (!active()) return false;
    // An early trip owns a scratch copy. Even a manual save during the
    // visit must preserve the state the player had when they set sail.
    GAMESAVE data;
    if (exploring() || state.returning) data=state.snapshot;
    else CopyGameSaveForSlot(data);
    std::string error;
    if (!FWriteGameSaveBlock(state.file,data,error)) {
        std::fprintf(stderr,"voyage: %s\n",error.c_str());
        return false;
    }
    return true;
}
bool nativeStart(int chapter) {
    if (!active() || chapter!=nextEpisode()) return false;
    if (DtEpisode3(chapter)==0) return true;
    // The real chooser handles cross-world jobs and forced checkpoints.
    switch (chapter) {
    case sly3::EP_Venice: return !done("t1_intro_outside_safehouse");
    case sly3::EP_Outback: return !done("t2_intro_outside_safehouse");
    case sly3::EP_Holland: return !done("t3_intro");
    case sly3::EP_China: return !done("t4_recon_complete");
    case sly3::EP_Pirate: return !done("t5_recon_complete") || done("t5_treasure_complete");
    case sly3::EP_Isle: return true;
    default: return false;
    }
}
void visit(int chapter) {
    if (!active()) return;
    state.visiting=!open(chapter);
    state.snapshot=g_gamesave;
    if (state.visiting) g_gametasks3={};
    report(state.visiting?"exploration only":"story access");
}
void cancelVisit() { state.visiting=false; }
bool changeEpisode(SW* world, int chapter, int hub, bool& nativeEntry) {
    // A code can jump straight from one disposable visit into another.
    // Never use the first visit's primed tasks as the next campaign save.
    const auto previous=state;
    const auto previousTasks=g_gametasks3;
    const auto previousSave=g_gamesave;
    if (active()) {
        if (exploring()) g_gamesave=state.snapshot;
        else if (!save()) return false;
        refresh();
        visit(chapter);
    }
    g_gametasks3={};
    nativeEntry=nativeStart(chapter);
    // Keep the original code's episode selector for real story starts. For
    // example, a Pirate mission may start at sea rather than in the harbour.
    if (nativeEntry) StartEpisode3(world,chapter);
    else RequestWorldWarp(world,hub,sly3::POINT_DEFAULT,-1);
    if (g_transition.fPending) return true;
    state=previous;
    g_gametasks3=previousTasks;
    g_gamesave=previousSave;
    return false;
}
void enteredHub() {
    if (!active()) return;
    if (!exploring()) refresh();
    else {
        // Do not let the destination (e.g. Pirate) expose future shop stock.
        const auto temporary=g_gamesave;
        g_gamesave=state.snapshot;
        const auto best=RefGetProgress({"episodeBest"});
        g_gamesave=temporary;
        FSetProgress({"episodeBest"},best);
    }
    report("ashore");
}
void leavingHub() {
    if (!active()) return;
    if (!exploring()) {
        refresh();
        state.snapshot=g_gamesave;
        save();
    }
    state.returning=true;
}
void restoreAtSea() {
    if (!active() || !state.returning) return;
    // The ocean and the real Pirate chapter share tasks. Discard progress
    // written by the ocean's bootstrap, without affecting native sea jobs.
    g_gamesave=state.snapshot;
    g_gametasks3={};
    state.visiting=state.returning=false;
    refresh();
    report("back at sea");
}
}
