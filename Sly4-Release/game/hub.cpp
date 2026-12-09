// The episode's hub between the jobs. See hub.h.
#include "hub.h"
#include "localcoop.h"
#include "data.h"
#include "flow.h"
#include "game.h"
#include "job.h"
#include "level.h"
#include "menus.h"
#include "progress.h"
#include "tuning.h"

#include "gui/string_table.h"
#include "name_hash.h"
#include "pad_state.h"
#include "world/hud.h"
#include "world/world.h"
#include "xmbl.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <vector>

namespace cane::sly4 {
namespace {

constexpr uint32_t kJobOfTrigger = 0xd5227ba8u; // TriggerJob h_d5227ba8: the job
constexpr uint32_t kNoJobAsSly = 0x0c650f18u;   // "doesn't have a job available. Would you like to start the next job as Sly?"

struct Marker {
    std::string trigger, job;
    int entity = -1;
};

}  // namespace

struct Hub::Impl {
    GameApp& app;
    LevelSession& level;
    Job& player;
    std::vector<Marker> markers;
    float time = 0;   // (the triggers the player spawns in do not count: the job marker at the hideout's door)
    bool asking = false;
    int askSeat = 0;   // (the player who was asked: its pad answers)
    float askTime = 0;
    std::string askJob;
    Impl(GameApp& a, LevelSession& l, Job& p) : app(a), level(l), player(p) {}
    std::string str(uint32_t key, const char* fallback) const {
        const char* t = app.Strings().Find(key);
        return t && *t ? t : fallback;
    }
    void start(const std::string& job) {
        const progress::JobInfo* j = progress::Data().Job(job);
        const std::string path = j ? flow::LevelPath(j->level) : std::string();
        app.Trace("hub: job %s in %s", job.c_str(), path.c_str());
        if (!path.empty()) app.RequestLoadingScreen(), app.RequestLevel(path, job);
    }
};

std::string Hub::Spawn(GameApp& app, LevelSession& level, const std::string& registryPath, const std::string& spawnPoint) {
    (void)registryPath;
    const hp::Level& scene = level.World().Scene();
    // a teleporter's DestLevelSpawnPoint (GameApp +0x128160) when the level has it
    if (!spawnPoint.empty())
        if (const auto it = scene.instanceByName.find(ape::HashName(spawnPoint)); it != scene.instanceByName.end())
            return scene.instances[size_t(it->second)].name;
    // the hideout's exit queues the hub with no spawn point (FUN_003bdd28 state 1: request +0x44 = 0, +0x48 =
    // DestLevel), so the player starts at the default spawn by the hideout's door (RPCS3 ref/hideout2 e4: Sly
    // with "Photo Op" picked -> Japan Village at the door, the Circle "Hideout" prompt; was the episode's first job's
    // checkPoint, Spawn_Player_PhotoOp: inside the Photo Op marker)
    // (GameApp's default spawn point: the tuning Game.PlayerSpawnPointName, a name hash, registered by FUN_0049b5e8
    // with HashName("Spawn_Player_Default"); Tuning.xmb names Spawn_Player_Default S3 HB1 - was the
    // first instance named spawn*player*)
    const uint32_t h = ape::HashName(app.GameTuning().String("Game.PlayerSpawnPointName", "Spawn_Player_Default"));
    if (const auto it = scene.instanceByName.find(h); it != scene.instanceByName.end()) return scene.instances[size_t(it->second)].name;
    return {};
}

Hub::Hub(GameApp& app, LevelSession& level, Job& player) : m(std::make_unique<Impl>(app, level, player)) {
    // the level's job triggers (its Entities.xmb <instances><TriggerJob Name h_d5227ba8>)
    for (const ape::XmblDocument* doc : level.EntityDocs()) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        const ape::XmbNode inst = ents ? ents.FirstChild("instances") : ape::XmbNode();
        for (auto t = inst ? inst.FirstChild("TriggerJob") : ape::XmbNode(); t; t = t.NextSibling("TriggerJob")) {
            const char* name = t.GetString("Name");
            const char* job = t.GetString(kJobOfTrigger);
            if (name && job) m->markers.push_back({name, job});
        }
    }
    // the markers of the episode's available jobs (the job's MarkerDef at its trigger)
    world::World& w = level.World();
    int shown = 0;
    for (Marker& mk : m->markers) {
        const progress::JobInfo* j = progress::Data().Job(mk.job);
        if (!j || progress::Job(j->id) != progress::JobState::Available || j->marker.empty()) continue;
        float at[3];
        if (!player.TriggerCentre(mk.trigger, at)) {
            app.Trace("hub: no trigger %s", mk.trigger.c_str());
            continue;
        }
        world::Mat4 where;
        where.at(0, 3) = at[0], where.at(1, 3) = at[1], where.at(2, 3) = at[2];
        if (world::Entity* e = w.Spawn(j->marker, where, j->marker + "_" + j->id)) mk.entity = e->id, ++shown;
        app.Trace("hub: marker %s for %s at %.1f %.1f %.1f%s", j->marker.c_str(), j->id.c_str(), at[0], at[1], at[2],
                  mk.entity < 0 ? " (no definition)" : "");
    }
    app.Trace("hub: %zu job triggers, %d markers", m->markers.size(), shown);
}

Hub::~Hub() = default;

bool Hub::InMenu() const { return m->asking; }

void Hub::Trigger(const std::string& trigger, int seat) {
    const auto it = std::ranges::find_if(m->markers, [&](const Marker& mk) { return ape::HashName(mk.trigger) == ape::HashName(trigger); });
    if (it == m->markers.end() || m->asking || m->time < 0.5f) return;
    const progress::JobInfo* j = progress::Data().Job(it->job);
    if (!j || progress::Job(j->id) != progress::JobState::Available) return;
    // (the local split screen: the character of the player who entered it)
    const std::string who = seat > 0 ? m->player.SeatCharacter(seat) : m->player.PlayerActor();
    if (who.empty()) return;
    if (ape::HashName(j->character) == ape::HashName(who)) {
        m->start(j->id);
        return;
    }
    // another character's job: the original's question (its string names Sly; the others' jobs are asked the same way)
    std::string q = who + " " + m->str(kNoJobAsSly, "doesn't have a job available. Would you like to start the next job as Sly?");
    if (ape::HashName(j->character) != ape::HashName("Sly"))
        if (const size_t at = q.rfind("Sly?"); at != std::string::npos) q.replace(at, 4, j->character + "?");
    m->asking = true;
    m->askSeat = seat;
    m->askTime = 0;
    m->askJob = j->id;
    ShowPrompt(m->app, q, true);
}

bool Hub::Update(float dt, uint32_t, uint32_t pressed) {
    Impl& h = *m;
    h.time += dt;
    if (h.asking) {
        h.askTime += dt;
        if (h.askTime < 0.25f) return false;
        if (h.askSeat > 0) {
            const ape::PadState* p = coop::Pad(h.askSeat);
            pressed = p ? p->pressed : 0;
        }
        if (pressed & ape::Pad_Cross) {
            ape::Hud_Hide("Prompt");
            h.asking = false;
            h.start(h.askJob);
        } else if (pressed & ape::Pad_Circle) {
            ape::Hud_Hide("Prompt");
            h.asking = false;
        }
        return false;
    }
    // (the hideout's door is the level's Steleporter_Hideout teleporter, used with Circle as any Interact
    // entity: game/job.cpp teleport; the old Circle-near-TriggerCamHideout stand-in is gone)
    return true;
}

}  // namespace cane::sly4
