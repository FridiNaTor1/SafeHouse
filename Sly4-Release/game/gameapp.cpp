// GameApp: the game's app object and its state machine. See game.h.
//
// One window and one renderer for the whole run: the startup cards and the movie (startup.cpp), the front end over the
// FrontEnd level (frontend.cpp), then a level (level.cpp). The GUI scenes Common and FrontEnd, the string table, the
// tuning and the options live as long as the app.
#include "game.h"
#include "perfprobe.h"
#include "data.h"
#include "debug.h"
#include "debugmenu.h"
#include "frontend.h"
#include "job.h"
#include "pilot.h"
#if SLY4_HACKPACK_GUEST
#include "minigames/hackpack_guest.h"
#endif
#include "level.h"
#include "options.h"
#include "pcsettings.h"
#include "pausemenu.h"
#include "awards.h"
#include "flow.h"
#include "actorload.h"
#include "loading.h"
#include "hideout.h"
#include "mapmenu.h"
#include "hub.h"
#include "episodemovie.h"
#include "input.h"
#include "localcoop.h"
#include "menus.h"
#include "movie.h"
#include "progress.h"
#include "save.h"
#include "startup.h"
#include "tuning.h"

#include "agl/agl.h"
#include "agl/render2d_gui.h"
#include "audio/scream.h"
#include "audio/soundmgr.h"
#include "gui/gui_host.h"
#include "gui/gui_render.h"
#include "gui/gui_widget.h"
#include "gui/hud_projection.h"
#include "gui/string_table.h"
#include "pad_state.h"
#include "platform.h"
#include "psarc.h"
#include "world/hud.h"
#include "world/world.h"
#include "xmbl.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <deque>
#include <iostream>
#include <map>
#include <optional>

namespace cane::sly4 {

namespace audio = ape::audio;

namespace {
// a level played by the hacking minigames (its LevelParams mechanic: game/level.h LevelMechanic)
bool hackLevel(const Assets& archive, const std::string& path) {
    const std::string type = LevelMechanic(archive, path);
    return type == "SystemCracker" || type == "Marble" || type == "AlterEgo";
}

constexpr uint32_t kStartupPausedGroups = 0x3;   // SoundMgr's "SFX" 0 and "Music" 1 (soundmgr.h GroupIndex)
const Tuning* g_tuning = nullptr;   // (the GUI's key repeat: GuiHost takes a plain function)

struct AudioSession {
    AudioSession(const Assets& archive, bool headless, bool diagnostics) {
        constexpr uint64_t maxAudioMemberSize = 128 * 1024 * 1024;
        audio::InitParams params;
        params.openOutput = !headless;
        params.readFile = [&archive](const std::string& path, audio::Bytes& bytes) {
            try {
                auto member = archive.tryRead(path, maxAudioMemberSize);
                if (!member) return false;
                bytes = std::move(*member);
                return true;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "audio: %s: %s\n", path.c_str(), error.what());
                return false;
            }
        };
        if (diagnostics) params.log = [](const std::string& line) { std::fprintf(stderr, "audio: %s\n", line.c_str()); };
        params.logBankSounds = std::getenv("SLY4_SOUND_LIST") != nullptr;   // (developers: every bank's sound names)
        audio::Init(params);
    }
    ~AudioSession() { audio::Shutdown(); }
};
}  // namespace

struct GameApp::Impl {
    AudioSession audio;
    Tuning tuning;
    gui::StringTable strings;
    GameOptions options;
    std::unique_ptr<ape::XmblDocument> commonGui, frontendGui, inGameGui;
    gui::Render2dGui renderer;
    std::unique_ptr<Startup> startup;
    std::unique_ptr<Frontend> frontend;
    std::unique_ptr<LevelSession> level;
    std::unique_ptr<Job> job;   // the level's game (game/job.h)
    std::string pendingLevel, pendingJob, pendingGoal;
    bool skipCinematic = false;
    // the save (notes/SAVE.md): a requested autosave (written at the end of the frame) and the "saving" icon
    std::string autosave;
    float saveIcon = -1;   // seconds the FX_AutoSave HUD stays (Game.SaveTime at least)
    bool iconMissing = false;
    bool autosaveNow = false;
    int saveFree = 0;      // frames the game has been free to save (no cutscene, the player in control)
    bool pendingFrontend = false;   // (the debug menu's warp to the title)
    bool pendingLoadGame = false;   // (the pause menu's Load Game: the front end on its Load Game page)
    std::unique_ptr<PauseMenu> pause;   // (game/pausemenu.h)
    uint32_t menuPrevious = 0;
    // (the local split screen, game/localcoop.h) the player whose START / Select opened the pause menu or the map: its
    // pad drives them and its view is the picture while they are up
    int menuOwner = 0;
    uint32_t ownerPrevious = 0;
    std::string checkpointGoal;     // the job's last checkpoint goal (the pause menu's Restart Checkpoint)
    std::string jobId;              // the job the level runs
    // between the jobs (game/flow.h, hideout.h, hub.h)
    std::unique_ptr<Hideout> hideout;
    std::unique_ptr<MapMenu> map;      // the map / status screen on Select
    std::function<void(int, int, const std::string&)> scenePicture;   // (RequestScenePicture)
    int scenePictureSeat = 0;
    std::unique_ptr<Hub> hub;
    std::string freeRoamActor;      // (RequestFreeRoam: the next level's player)
    std::string freeRoamSpawn;      // (and its spawn point, GameApp +0x128160; "" the default)
    std::vector<std::string> actors;   // (WantActor: copied into every level that lacks them)
    std::vector<std::string> coopActors;   // (CoopActors, the level being loaded's)
    LoadingScreen loading;          // (the LevelWipe page between two levels, game/loading.h)
    bool loadingNext = false;       // (RequestLoadingScreen: the next level change shows it)
    const char* loadingHud = nullptr;   // (RequestCheckpointRetry: the DeathWipe instead of the LevelWipe page)
    std::string stashLevel, stashJob, stashGoal, stashActor;
    std::string swapActor;          // (ReloadWithActor: the player after the reload, where it stood)
    float swapAt[3]{}, swapYaw = 0;
    bool swapHasPos = false;
    std::deque<std::string> movies; // the movies before the next level (a job's, an episode's outro, the next's intro)
    std::unique_ptr<EpisodeMovie> movie;
    std::string afterMovies;        // the level after them ("" the front end)
    bool moviesPending = false;
    float jobDoneTime = -1;         // seconds since the job's last goal (the flow waits for the end's cutscene)
    // a hacking mission on the Hackpack's engine (RequestMission)
    struct Mission {
        MissionRequest request;
        bool pending = false, active = false;
    } mission;
    float audioPeak = 0;
    // (dev) SLY4_AUDIO_WAV=FILE: the headless mixer's output as a 16-bit 48 kHz stereo WAV (comparisons with RPCS3's
    // audio dump); the header is rewritten about once a second so a killed run keeps a valid file
    struct WavDump {
        FILE* f = nullptr;
        uint32_t frames = 0;
        void header() {
            const uint32_t data = frames * 4, riff = 36 + data, fmtLen = 16, rate = scream::kSampleRate, bps = rate * 4;
            const uint16_t pcm = 1, ch = 2, align = 4, bits = 16;
            std::fseek(f, 0, SEEK_SET);
            std::fwrite("RIFF", 1, 4, f), std::fwrite(&riff, 4, 1, f), std::fwrite("WAVEfmt ", 1, 8, f);
            std::fwrite(&fmtLen, 4, 1, f), std::fwrite(&pcm, 2, 1, f), std::fwrite(&ch, 2, 1, f), std::fwrite(&rate, 4, 1, f);
            std::fwrite(&bps, 4, 1, f), std::fwrite(&align, 2, 1, f), std::fwrite(&bits, 2, 1, f);
            std::fwrite("data", 1, 4, f), std::fwrite(&data, 4, 1, f);
            std::fseek(f, 0, SEEK_END);
        }
        void write(const float* s, int n) {
            if (!f) return;
            std::vector<int16_t> pcm(size_t(n) * 2);
            for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = int16_t(std::clamp(s[i], -1.0f, 1.0f) * 32767);
            std::fwrite(pcm.data(), 2, pcm.size(), f);
            const uint32_t before = frames / scream::kSampleRate;
            frames += uint32_t(n);
            if (frames / scream::kSampleRate != before) header();
        }
        ~WavDump() {
            if (f) header(), std::fclose(f);
        }
    } wav;

    Impl(const Assets& archive, const Config& config)
        : audio(archive, config.headless, !config.trace.empty()) {
        if (const char* path = std::getenv("SLY4_AUDIO_WAV"); path && *path && config.headless)
            if ((wav.f = std::fopen(path, "wb"))) wav.header();
    }
};

GameApp::GameApp(const Config& config, const Assets& archive, const std::filesystem::path& root,
                 const nlohmann::json& manifest, GLFWwindow* window)
    : m(std::make_unique<Impl>(archive, config)), m_config(config), m_archive(archive), m_root(root),
      m_manifest(manifest), m_window(window) {
    if (!config.trace.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(config.trace.parent_path(), ec);
        m_trace = std::fopen(config.trace.string().c_str(), "w");
        if (!m_trace) std::fprintf(stderr, "Sly4-Release: cannot write the trace %s\n", config.trace.string().c_str());
    }
}

GameApp::~GameApp() {
    Shutdown();
    if (m_trace) std::fclose(m_trace);
}

void GameApp::Trace(const char* fmt, ...) {
    char line[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    if (m_trace) std::fprintf(m_trace, "%d %s\n", m_frame, line), std::fflush(m_trace);
    std::cout << "sly4: " << line << " @" << m_frame << '\n';
}

void GameApp::SetPhase(Phase phase) {
    if (phase == m_phase && m_frame > 0) return;
    m_phase = phase;
    Trace("phase %d", int(phase));
}

uint32_t GameApp::PlaySound(const char* name, float volume, uint32_t group, int priority) {
    audio::PlayRequest request;
    request.flags = audio::PlayRequest::kVolume;
    request.volume = volume;
    request.exclusivityGroup = group;
    request.exclusivityPriority = priority;
    const auto handle = audio::PlayByName(name, request);
    if (m_trace) Trace("audio sound %s handle=%u", name, handle);
    return handle;
}

float GameApp::TuneFloat(const char* key) const { return m->tuning.Float(key); }
std::array<float, 3> GameApp::TuneVec3(const char* key) const { return m->tuning.Vec3(key); }
bool GameApp::TuneHas(const char* key) const { return m->tuning.Has(key); }
const gui::StringTable& GameApp::Strings() const { return m->strings; }
const Tuning& GameApp::GameTuning() const { return m->tuning; }
GameOptions& GameApp::Options() { return m->options; }

void GameApp::RequestLevel(const std::string& registryPath, const std::string& job, const std::string& goal) {
    m->pendingLevel = registryPath;
    m->pendingJob = job;
    m->pendingGoal = goal;
    m->skipCinematic = false;
    m->loadingHud = nullptr;
    m->freeRoamActor.clear();
    m->freeRoamSpawn.clear();
}

bool GameApp::RequestCinematicSkip() {
    if (!m->level || !m->job || m->jobId.empty() || !m->job->CanSkipCinematic()) return false;
    RequestLevel(m->level->RegistryPath(), CurrentJobId());
    m->skipCinematic = true;
    Trace("cinematic skip: reload %s", m->pendingLevel.c_str());
    return true;
}

void GameApp::RequestLoadingScreen() { m->loadingNext = true; }

bool GameApp::RequestCheckpointRetry() {
    if (!m->level || !m->job || m->jobId.empty()) return false;
    RequestLevel(m->level->RegistryPath(), CurrentJobId());
    // (the goals' state as it is: the failed goal was activated again from its reset, its PlayOnce scripts played)
    m->skipCinematic = true;
    m->loadingNext = true;
    m->loadingHud = "DeathWipe";
    Trace("job failed: try again: reload %s", m->pendingLevel.c_str());
    return true;
}

void GameApp::WantActor(const std::string& actor) {
    if (!actor.empty() && std::find(m->actors.begin(), m->actors.end(), actor) == m->actors.end()) m->actors.push_back(actor);
}
const std::vector<std::string>& GameApp::WantedActors() const { return m->actors; }
const std::vector<std::string>& GameApp::CoopActors() const { return m->coopActors; }

// the split screen's characters for a level: the seats' choices, then the policy's preload (localcoop.h)
static std::vector<std::string> coopActorsFor(const Assets& archive, const std::string& registryPath) {
    std::vector<std::string> out = coop::WantedActors();
    if (!coop::On()) return out;
    auto add = [&out](const std::string& a) {
        if (!a.empty() && std::find(out.begin(), out.end(), a) == out.end()) out.push_back(a);
    };
    const coop::Preload policy = coop::PreloadPolicy();
    if (policy == coop::Preload::Chosen || !progress::Ready()) return out;
    const progress::Catalog& data = progress::Data();
    if (policy == coop::Preload::All) {
        for (const std::string& a : actors::Playable(archive)) add(a);
        for (const progress::EpisodeInfo& e : data.episodes) add(e.costume);
        return out;
    }
    // (Episode) the gang and Carmelita, then the episodes this level belongs to (a level or the hideout of)
    for (const char* a : {"Sly", "Bentley", "Murray", "CarmelitaFox"}) add(a);
    auto pathOf = [&data](const std::string& name) {
        const auto it = data.levelPaths.find(name);
        return it == data.levelPaths.end() ? std::string() : it->second;
    };
    const uint32_t here = ape::HashName(registryPath);
    for (const progress::EpisodeInfo& e : data.episodes) {
        bool mine = ape::HashName(pathOf(e.hideout)) == here;
        for (const std::string& l : e.levels) mine = mine || ape::HashName(pathOf(l)) == here;
        if (!mine) continue;
        add(e.costume);
        for (int j : e.jobs) {
            if (j < 0 || j >= int(data.jobs.size())) continue;
            add(data.jobs[size_t(j)].character);
            for (const std::string& a : data.jobs[size_t(j)].playable) add(a);
        }
    }
    return out;
}

bool GameApp::ReloadWithActor(const std::string& actor, const float* position, float yaw, const std::string& goalNow) {
    LevelSession* level = m->level.get();
    if (!level || !m->job) return false;
    WantActor(actor);
    m->swapActor = actor;
    m->swapHasPos = position != nullptr;
    if (position) std::copy_n(position, 3, m->swapAt);
    m->swapYaw = yaw;
    const std::string path = level->RegistryPath();
    if (CurrentJobId().empty()) {
        RequestFreeRoam(path, actor);
    } else {
        std::string goal = m->checkpointGoal.empty() ? goalNow : m->checkpointGoal;
        RequestLevel(path, CurrentJobId(), goal);
    }
    Trace("actors: %s: %s again with the actor", actor.c_str(), path.c_str());
    return true;
}

bool GameApp::TakeActorSwap(std::string* actor, float position[3], float* yaw) {
    if (m->swapActor.empty()) return false;
    *actor = std::exchange(m->swapActor, {});
    if (!m->swapHasPos) return true;
    std::copy_n(m->swapAt, 3, position);
    *yaw = m->swapYaw;
    return true;
}

void GameApp::RequestFreeRoam(const std::string& registryPath, const std::string& actor, const std::string& spawnPoint) {
    RequestLevel(registryPath, "none");
    m->freeRoamActor = actor;
    m->freeRoamSpawn = spawnPoint;
}

// ---------------------------------------------------------------- the save
bool GameApp::ContinueTarget(std::string* level, std::string* job, std::string* goal) const {
    if (!progress::Loaded()) return false;
    const progress::Catalog& data = progress::Data();
    const progress::State& s = progress::Current();
    auto pathOf = [&](const std::string& name) {
        const auto it = data.levelPaths.find(name);
        return it == data.levelPaths.end() ? std::string() : it->second;
    };
    // the saved job at its goal (the original: +0x2c job, +0x30 goal); the goal's AssociatedLevel when the job moves
    // between levels, else the job's own level
    if (const progress::JobInfo* j = data.Job(s.job); j && progress::Job(j->id) != progress::JobState::Complete) {
        *job = j->id;
        *goal = s.goal;
        *level = pathOf(j->level);
        if (!s.goal.empty() && !j->script.empty() && m_archive.contains(j->script)) {
            try {
                const auto doc = readXmb(m_archive, j->script);
                for (auto g = doc.Root(0).FirstChild("GoalSet"); g; g = g.NextSibling("GoalSet")) {
                    const char* name = g.GetString("Name");
                    if (!name || ape::HashName(name) != ape::HashName(s.goal)) continue;
                    const char* at = g.GetString("AssociatedLevel");
                    const std::string p = at ? pathOf(at) : std::string();
                    if (!p.empty() && !hackLevel(m_archive, p)) *level = p;
                    break;
                }
            } catch (const std::exception&) {}
        }
        return !level->empty();
    }
    // between the jobs: the saved hideout (the original's +0x28, FUN_004888ac / the hideout's load write it)
    if (const std::string hideout = flow::LevelPath(s.hideout); !hideout.empty() && s.job.empty()) {
        *level = hideout;
        *job = "none";
        goal->clear();
        return true;
    }
    // no hideout saved: the next available job starts (the saved episode's first, else the first open episode's)
    auto firstAvailable = [&](const progress::EpisodeInfo& e) -> const progress::JobInfo* {
        for (int ji : e.jobs)
            if (progress::Job(data.jobs[size_t(ji)].id) == progress::JobState::Available) return &data.jobs[size_t(ji)];
        return nullptr;
    };
    const progress::JobInfo* next = nullptr;
    if (const progress::EpisodeInfo* e = data.Episode(s.episode)) next = firstAvailable(*e);
    for (size_t i = 0; !next && i < data.episodes.size(); ++i)
        if (data.episodes[i].gameFlow && progress::Episode(data.episodes[i].id) == progress::EpisodeState::Open)
            next = firstAvailable(data.episodes[i]);
    if (!next) return false;
    *job = next->id;
    goal->clear();
    *level = pathOf(next->level);
    return !level->empty();
}

void GameApp::RequestAutosave(const char* reason, bool now) {
    if (!progress::Loaded() || save::CurrentSlot() < 0) return;
    if (m->autosave.empty()) m->autosave = reason;
    m->autosaveNow = m->autosaveNow || now;
}

bool GameApp::SaveFromPause() {
#if SLY4_HACKPACK_GUEST
    if (m->mission.active && progress::Loaded() && progress::Current().job == m->mission.request.job) {
        if (const std::string goal = hackpack::guest::CurrentCheckpointGoal(); !goal.empty()) progress::SetGoal(goal);
    }
#endif
    return save::Store(Strings(), "pause menu");
}

void GameApp::JobStarted(const std::string& job) {
    if (!progress::Loaded()) return;
    const std::string goal = progress::Current().job == job ? progress::Current().goal : std::string();
    progress::StartJob(job);
    if (!goal.empty()) progress::SetGoal(goal);   // (a loaded save resumes there; its first checkpoint saves again)
    RequestAutosave("level loaded");               // (0047c8c0: GameApp+0x48 = 1 when a level with a job loads)
}

void GameApp::GoalActivated(const std::string& goal, bool checkpoint) {
    if (checkpoint) m->checkpointGoal = goal;
    if (!progress::Loaded() || !checkpoint) return;
    if (progress::Current().goal == goal) return;
    progress::SetGoal(goal);
    RequestAutosave("checkpoint");                 // (002e4040: a checkpoint goal: GameApp+0x48 = 2)
}

void GameApp::JobDone(const std::string& job) {
    m->jobDoneTime = 0;   // (the flow leaves the level once the job's end has played, game/flow.h)
    if (!progress::Loaded()) return;
    progress::CompleteJob(job);
    RequestAutosave("job complete");               // (004888ac: the job / episode marked done, then AutoSaveGame)
}
const std::string& GameApp::CurrentJobId() const { return m->jobId; }

void GameApp::RequestFrontend(bool loadGame) {
    m->pendingFrontend = true;
    m->pendingLoadGame = loadGame;
}
LevelSession* GameApp::CurrentLevel() {
    if (m->mission.active) return nullptr;
    if (m->level) return m->level.get();
    if (m->frontend) return &m->frontend->Level();
    return nullptr;
}

void GameApp::RequestMission(const MissionRequest& request) {
    m->mission = {request, true, false};
    // (a MiniGames episode job from no job's level: back to the level that was loaded, with its job)
    if (m->mission.request.returnPath.empty() && m->level) m->mission.request.returnPath = m->level->RegistryPath();
}

bool GameApp::InMission() const { return m->mission.active; }

// the string table GUI/Strings_<table>.str (English, French, SpanishLtm, PortugueseBr); the GUI's $STR_ texts follow at
// their next draw (the More Settings page's Language row changes it at once, as the Hackpack's)
bool GameApp::SetLanguage(const std::string& table) {
    const std::string path = "GUI/Strings_" + table + ".str";
    if (!m_archive.contains(path)) return false;
    if (!m->strings.Load(readMember(m_archive, path, maxGuiResourceSize))) return false;
    // (FUN_0046e8bc sets the language index with the table; the movies' dialogue track follows it, FUN_0048e710)
    SetMovieLanguage(pc::RetailLanguage(table));
    Trace("language %s (movie track %d)", table.c_str(), pc::RetailLanguage(table));
    return true;
}

// the GUI's services and scenes (Init; again after a mission, whose engine had its own)
void GameApp::installGui() {
    gui::SetRenderer(&m->renderer);
    g_tuning = &m->tuning;
    gui::SetHost({
        .readResource = [this](std::string_view path) {
            return m_archive.tryRead(path, maxGuiResourceSize).value_or(hp::Bytes{});
        },
        .lookupString = [this](uint32_t name) { return m->strings.Find(name); },
        .mouse = pc::GuiMouse(),
        .keyRepeat = [] {
            const float interval = g_tuning ? g_tuning->Float("UI.KeyRepeat.Mode1.Interval") : 0;
            const float delay = g_tuning ? g_tuning->Float("UI.KeyRepeat.Mode1.Delay") : 0;
            return std::array<float, 2>{interval > 0 ? interval : 0.1f, delay > 0 ? delay : 0.5f};
        },
    });
}

// the mission: the level and its job give way to the minigame on the Hackpack's engine, which then owns the frame
void GameApp::startMission() {
    Impl::Mission& mission = m->mission;
    const MissionRequest& ms = mission.request;
    mission.pending = false;
    if (m->pause) m->pause->Close();
    m->job.reset();
    m->level.reset();
    audio::StopMusic();
    audio::StopNonMusic();
#if SLY4_HACKPACK_GUEST
    if (hackpack::guest::Active()) hackpack::guest::End();
    if (!hackpack::guest::Started()) {
        hackpack::guest::Options o;
        o.window = m_window;
        o.dataDir = cane::utf8(m_root);
        o.userDir = cane::utf8(userDirectory() / "hackpack-guest");
        o.fixedStep = m_config.fixedStep;
        o.log = [this](const std::string& line) { Trace("%s", line.c_str()); };
        o.pause.open = [this] {
            if (!m->pause) m->pause = std::make_unique<PauseMenu>(*this);
            PrepareMenus(*this);
            PauseMenu::Context context;
            context.job = true;
            context.hideout = !flow::HideoutPath(m->mission.request.job).empty();
            context.canSave = progress::Loaded() && save::CurrentSlot() >= 0;
            context.hacking = true;
            m->pause->Open(context);
        };
        o.pause.update = [this](float dt, uint32_t held, uint32_t pressed) {
            using Result = hackpack::guest::PauseResult;
            switch (m->pause->Update(dt, held, pressed)) {
            case PauseMenu::Action::Resume: return Result::Resume;
            case PauseMenu::Action::Restart: return Result::Restart;
            case PauseMenu::Action::MainMenu: return Result::MainMenu;
            case PauseMenu::Action::Hideout: flow::GoToHideout(*this, m->mission.request.job); break;
            case PauseMenu::Action::LoadGame: RequestFrontend(true); break;
            case PauseMenu::Action::Desktop: RequestQuit(); break;
            case PauseMenu::Action::None:
            case PauseMenu::Action::SkipCinematic: break;
            }
            return Result::Stay;
        };
        o.pause.close = [this] { if (m->pause) m->pause->Close(); };
        // the arcade jobs' high-score boards: the save's tables (progress.h ArcadeBoard; the next autosave keeps a new row)
        o.readBoard = [](int board, std::array<uint32_t, 5>& scores, std::array<std::string, 5>& names) {
            if (board < 0 || board >= 64) return false;
            // (no game loaded, e.g. a debug warp: the original's profile always has the tables; a new game's then)
            const progress::ArcadeBoard b = progress::Loaded() && size_t(board) < progress::Current().arcade.size()
                                                ? progress::Current().arcade[size_t(board)]
                                                : progress::DefaultArcadeBoard(board);
            scores = b.scores, names = b.names;
            return true;
        };
        o.writeBoard = [](int board, const std::array<uint32_t, 5>& scores, const std::array<std::string, 5>& names) {
            if (!progress::Loaded() || board < 0 || size_t(board) >= progress::Current().arcade.size()) return;
            progress::ArcadeBoard& b = progress::Current().arcade[size_t(board)];
            b.scores = scores, b.names = names;
            progress::Changed();
        };
        std::string why;
        if (!hackpack::guest::Begin(o, &why)) Trace("mission: the Hackpack engine did not start: %s", why.c_str());
    }
    if (hackpack::guest::Started() && hackpack::guest::StartMission({ms.goalsPath, ms.firstGoal, ms.level, ms.job})) {
        mission.active = true;
        frontendGuiPrepared = false;
        Trace("mission %s started (%s from \"%s\")%s", ms.level.c_str(), ms.goalsPath.c_str(), ms.firstGoal.c_str(),
              ms.seat > 0 ? (" by player " + std::to_string(ms.seat + 1)).c_str() : "");
        return;
    }
#endif
    // (no minigame engine in this build, or the level did not load: the job goes on as if it was won)
    Trace("mission %s: not playable here, skipped to %s", ms.level.c_str(), ms.resumeGoal.c_str());
    if (ms.returnPath.empty()) RequestFrontend();
    else RequestLevel(ms.returnPath, ms.job, ms.resumeGoal);
}

void GameApp::endMission(bool won, bool returnToTitle) {
    Impl::Mission& mission = m->mission;
    MissionRequest ms = mission.request;
#if SLY4_HACKPACK_GUEST
    // won: the job goes on at the guest's next goal (after the run, or the goal a script asked for), in its level
    const auto arcade = hackpack::guest::CurrentArcadeExit();
    if (won && !ms.goalsPath.empty() && !arcade.scoring) {
        const std::string next = hackpack::guest::NextGoal();
        if (next != ms.resumeGoal) {
            ms.resumeGoal = next;
            if (const std::string at = goalLevelPath(ms.goalsPath, next); !at.empty()) ms.returnPath = at;
        }
    }
#endif
    closeMission();
    if (returnToTitle) {
        Trace("mission %s: return to main menu", ms.level.c_str());
        RequestFrontend();
        return;
    }
    Trace("mission %s %s: back to %s at %s", ms.level.c_str(), won ? "won" : "left", ms.returnPath.c_str(), ms.resumeGoal.c_str());
#if SLY4_HACKPACK_GUEST
    // Scoring levels supply the transition in LevelParams (FUN_003f4198).
    if (arcade.scoring) {
        if (!arcade.nextJob.empty()) {
            if (const progress::JobInfo* next = progress::Data().Job(arcade.nextJob)) {
                RequestMission({next->level, next->script, {}, ms.returnPath, next->id, {}, ms.seat});
                return;
            }
            Trace("mission: no arcade job %s", arcade.nextJob.c_str());
        }
        constexpr uint32_t kTitle = 0xe4927e12u;
        const std::string path = arcade.quitLevel.empty() ? ms.returnPath : flow::LevelPath(arcade.quitLevel);
        if (ape::HashName(arcade.quitLevel) == kTitle || path.empty()) RequestFrontend();
        else RequestLevel(path, "none");
        return;
    }
#endif
    if (ms.returnPath.empty()) RequestFrontend();
    else RequestLevel(ms.returnPath, ms.goalsPath.empty() ? "none" : ms.job, won ? ms.resumeGoal : std::string());
}

void GameApp::closeMission() {
#if SLY4_HACKPACK_GUEST
    hackpack::guest::End();
#endif
    m->mission.active = false;
    frontendGuiPrepared = false;
    installGui();
    gui::Scene_Build("Common", *m->commonGui);
    gui::Scene_Build("InGame", *m->inGameGui);
}

// the registry path of the level a job's goal is in (its AssociatedLevel), "" when it has none or is a minigame's
std::string GameApp::goalLevelPath(const std::string& goalsPath, const std::string& goal) const {
    if (goal.empty() || !progress::Loaded()) return {};
    std::string member = goalsPath;   // (the job names the .xml source; the archive holds the cooked .xmb)
    if (member.size() > 4 && member.compare(member.size() - 4, 4, ".xml") == 0) member.back() = 'b';
    if (!m_archive.contains(member)) return {};
    try {
        const auto doc = readXmb(m_archive, member);
        for (auto g = doc.Root(0).FirstChild("GoalSet"); g; g = g.NextSibling("GoalSet")) {
            const char* name = g.GetString("Name");
            if (!name || ape::HashName(name) != ape::HashName(goal)) continue;
            const char* at = g.GetString("AssociatedLevel");
            if (!at) return {};
            const auto& paths = progress::Data().levelPaths;
            const auto it = paths.find(at);
            if (it == paths.end() || hackLevel(m_archive, it->second)) return {};
            return it->second;
        }
    } catch (const std::exception&) {}
    return {};
}

void GameApp::Init() {
    m->tuning.Load(readXmb(m_archive, "Scripts/Tuning.xmb"));
    progress::Init(m_archive, int(m->tuning.Float("Game.Player.MaxMonetaryCount", 999999)));
    // (trophies: game/awards.h; the thresholds of the code's award checks from the tuning)
    awards::Init(m_archive, dataDirectory(), userDirectory(),
                 int(m->tuning.Float("Game.Episode.MaxMasks", 50)), int(m->tuning.Float("Game.Episode.TreasureAwardNumTreasures", 20)));
    // the language's table ([Language] Language in Settings.ini, else the system's; game/pcsettings.h)
    if (!SetLanguage(pc::StringTable(pc::Language())) && !SetLanguage("English"))
        throw std::runtime_error("Could not load the English GUI string table.");
    pc::Install(*this);
    m->options.SetTuningVolumes(m->tuning.Float("Audio.SFXVolume", 1), m->tuning.Float("Audio.MusicVolume", 1),
                                m->tuning.Float("Audio.VoiceVolume", 1));
    m->options.SetTuningMovieVolume(m->tuning.Float("Audio.MovieVolume", 0.5f));
    m->options.Load();

    // the GUI: the archive's resources, the string table, the key repeat; the Common and FrontEnd scenes
    installGui();
    gui::Texture_AddPack(std::make_shared<const hp::Bytes>(readMember(m_archive, "GUI/GUI_Common.san", maxGuiResourceSize)));
    m->commonGui = std::make_unique<ape::XmblDocument>(readXmb(m_archive, "Scripts/UI/Common.xmb"));
    m->frontendGui = std::make_unique<ape::XmblDocument>(readXmb(m_archive, "Scripts/UI/FrontEnd.xmb"));
    gui::Scene_Build("Common", *m->commonGui);
    gui::Scene_Build("FrontEnd", *m->frontendGui);
    m->inGameGui = std::make_unique<ape::XmblDocument>(readXmb(m_archive, "Scripts/UI/InGame.xmb"));
    gui::Scene_Build("InGame", *m->inGameGui);
    audio::LoadBank("Audio/Load/MUS_All.sbnk", "MUS_All");
    // the mix states (the directors' ActivateMixState, the sound zones' MixState) and the sound zones, as the
    // SoundMgr's init loads them: Workbook rows of text cells (the first row the group names after its label cell)
    {
        auto rows = [this](const char* member) {
            std::vector<std::vector<std::string>> out;
            const ape::XmblDocument doc = readXmb(m_archive, member);
            const uint32_t kIndex = ape::HashName("ss:Index");
            for (uint32_t r = 0; r < doc.RootCount(); ++r)
                for (ape::XmbNode ws = doc.Root(r).FirstChild("Worksheet"); ws; ws = ws.NextSibling("Worksheet"))
                    for (ape::XmbNode t = ws.FirstChild("Table"); t; t = t.NextSibling("Table"))
                        for (ape::XmbNode row = t.FirstChild("Row"); row; row = row.NextSibling("Row")) {
                            std::vector<std::string> cells;
                            for (ape::XmbNode c = row.FirstChild("Cell"); c; c = c.NextSibling("Cell")) {
                                int32_t idx = 0;
                                if (c.GetInt(kIndex, &idx, 0) == 0 && idx > 0)
                                    while (int32_t(cells.size()) < idx - 1) cells.emplace_back();
                                const ape::XmbNode d = c.FirstChild("Data");
                                const char* text = d ? d.Text() : nullptr;
                                cells.emplace_back(text ? text : "");
                            }
                            out.push_back(std::move(cells));
                        }
            return out;
        };
        try {
            auto mix = rows("Audio/Global/MixStates.xmb");
            if (!mix.empty() && !mix[0].empty()) mix[0].erase(mix[0].begin());
            audio::LoadMixStates(mix);
            audio::LoadSoundZones(rows("Audio/Global/SoundZones.xmb"));
            // the zones' reverb buss presets (SoundMgr init: the bus layout Audio/Sly4.bus)
            if (auto bus = m_archive.tryRead("Audio/Sly4.bus", 1 << 20)) audio::LoadBusPresets(*bus);
        } catch (const std::exception& e) {
            Trace("audio: mix states / sound zones: %s", e.what());
        }
    }
    agl::SetOutlinesInScene(true);   // (Sly 4's cel outlines in the scene pass, under the particles and the dark screen)
    {   // the multistate music (Tuning's Audio.MultistateMusic.*; the tables are the music banks' SNED chunks)
        audio::MultistateTuning t;
        const Tuning& tu = m->tuning;
        t.sneakIncrement = tu.Float("Audio.MultistateMusic.SneakStateValueIncrement", t.sneakIncrement);
        t.sneakDecay = tu.Float("Audio.MultistateMusic.SneakStateValueDecay", t.sneakDecay);
        t.sneakTurnOn = tu.Float("Audio.MultistateMusic.SneakStateTurnOnThreshold", t.sneakTurnOn);
        t.sneakTurnOff = tu.Float("Audio.MultistateMusic.SneakStateTurnOffThreshold", t.sneakTurnOff);
        t.exciteIncrement = tu.Float("Audio.MultistateMusic.ExciteStateValueIncrement", t.exciteIncrement);
        t.exciteDecay = tu.Float("Audio.MultistateMusic.ExciteStateValueDecay", t.exciteDecay);
        t.exciteTurnOn = tu.Float("Audio.MultistateMusic.ExciteStateTurnOnThreshold", t.exciteTurnOn);
        t.exciteTurnOff = tu.Float("Audio.MultistateMusic.ExciteStateTurnOffThreshold", t.exciteTurnOff);
        audio::EnableMultistateMusic(true, t);
        audio::EnableMusicRequests(true);
        // the filter slot 1 of every sound (FUN_00441d88: Q DAT_010b03a8; the 3D curve's top DAT_010b0358)
        audio::SetGlobalLowpass(tu.Float("Audio.GlobalLPFMaxFrequency", 23999.0f), tu.Float("Audio.GlobalLPFResonance", 0.1f));
        // the radio speaker effect on the radio VO group (30: the Binocucom lines' bank records), FUN_00441d88
        scream::SpeakerEffect e;
        e.group = 30;
        e.lpfHz = tu.Float("Audio.SpeakerEffect.LPFCutoffFrequency", e.lpfHz), e.lpfQ = tu.Float("Audio.SpeakerEffect.LPFResonance", e.lpfQ);
        e.hpfHz = tu.Float("Audio.SpeakerEffect.HPFCutoffFrequency", e.hpfHz), e.hpfQ = tu.Float("Audio.SpeakerEffect.HPFResonance", e.hpfQ);
        e.thresholdDb = tu.Float("Audio.SpeakerEffect.FRSCompressorThresholdDB", e.thresholdDb);
        e.ratio = tu.Float("Audio.SpeakerEffect.FRSCompressorRatio", e.ratio);
        e.attackMs = tu.Float("Audio.SpeakerEffect.FRSCompressorAttackTimeMS", e.attackMs);
        e.releaseMs = tu.Float("Audio.SpeakerEffect.FRSCompressorReleaseTimeMS", e.releaseMs);
        e.makeUpDb = tu.Float("Audio.SpeakerEffect.FRSCompressorMakeUpGainDB", e.makeUpDb);
        e.passThruDb = tu.Float("Audio.SpeakerEffect.FRSCompressorPassThruGainDB", e.passThruDb);
        scream::SetSpeakerEffect(e);
    }
    if (m_trace) {
        int live, definitions, banks;
        audio::Counts(&live, &definitions, &banks);
        Trace("audio banks=%d definitions=%d", banks, definitions);
    }

    if (!m_config.level.empty()) {
        RequestLevel(m_config.level);
    } else if (m_config.skipIntro) {
        m->frontend = std::make_unique<Frontend>(*this, true);
    } else {
        // (the original loads the FrontEnd level at the boot and runs it behind the cards and the movie: RPCS3's title
        // camera pose matches a level started about 40 flips after the first; its music waits for the title here)
        m->startup = std::make_unique<Startup>(*this);
        m->frontend = std::make_unique<Frontend>(*this, false);
        audio::PauseGroups(kStartupPausedGroups);
    }
    DebugMenu_Init(*this);   // (Debug mode: the debug menu's hooks; off: nothing)
    dbg::SetJobStarter([this](const std::string& level, const std::string& job) {
        RequestLevel(level, job);
        return true;
    });
}

int GameApp::Players() const {
#if SLY4_HACKPACK_GUEST
    if (m->mission.active) return hackpack::guest::Players();
#endif
    if (m->hideout && m->hideout->WantsSecondPlayer()) return 2;   // (the table tennis prompt / 2 players)
    return 1;
}

bool GameApp::Update(float dt, const ape::PadState& padIn, const ape::PadState* pad2) {
    // the debug menu (Debug mode only): its input taken from the game's, its warps, the frozen / scaled game time
    ape::PadState pad = padIn;
    int debugSeat = 0;
    // (the local split screen, game/localcoop.h: another player's R1 + Select opens the debug menu for that player,
    // whose pad then drives it; player 1's otherwise)
    if (coop::On() && DebugMenu_On()) {
        if (!DebugMenu_Open()) {
            coop::SetMenuOwner(0);
            for (int i = 1; i < coop::Players(); ++i)
                if (const ape::PadState* p = coop::Pad(i); p && (p->buttons & ape::Pad_R1) && (p->pressed & ape::Pad_Select)) coop::SetMenuOwner(i);
        }
        if (coop::MenuOwner() > 0)
            if (const ape::PadState* p = coop::Pad(coop::MenuOwner())) {
                debugSeat = coop::MenuOwner();
                pad = *p;
            }
    }
    DebugMenu_FilterInput(pad);
    DebugMenu_Frame(dt);
    awards::Frame(dt);
    const bool paused = DebugMenu_WorldPaused();
    dt *= DebugMenu_TimeScale();
    if (m->mission.active && (m->pendingFrontend || !m->pendingLevel.empty())) closeMission();
    if (m->mission.pending) startMission();
    if (m->mission.active) {
#if SLY4_HACKPACK_GUEST
        if (paused) {
            ++m_frame;
            return !m_quit;
        }
        // (developers: the route pilot through the mission: its System Cracker played by the sticks, recorded)
        if (Pilot& pilot = RoutePilot(*this); pilot.Active()) {
            PilotState s;
            s.frame = int(m_frame), s.mission = true;
            hackpack::guest::ScPilotView v;
            if (hackpack::guest::SystemCrackerView(v) && v.playing) {
                s.sc = true, s.scHasTarget = v.hasTarget, s.foes = v.foes;
                std::copy_n(v.ship, 3, s.scShip), std::copy_n(v.right, 3, s.scRight), std::copy_n(v.up, 3, s.scUp);
                std::copy_n(v.target, 3, s.scTarget);
                s.scClear = v.clear;
                std::copy_n(v.ship, 3, s.pos);
            }
            pilot.Step(s, pad);
            pilot.Commit(int(m_frame), pad);
        }
        // (the local split screen: the player who used the console plays the mission's first slot, player 1 the second)
        ape::PadState user = debugSeat == 0 ? pad : padIn;
        const ape::PadState* second = debugSeat == 1 ? &pad : pad2;
        if (const int seat = m->mission.request.seat; seat > 0 && coop::On()) {
            const ape::PadState* own = coop::Pad(seat);
            if (seat == debugSeat) user = pad;
            else user = own ? *own : ape::PadState{};
            second = debugSeat == 0 ? &pad : &padIn;
        }
        const auto result = hackpack::guest::Update(dt, user, second);
        if (result != hackpack::guest::Result::Running)
            endMission(result == hackpack::guest::Result::Won, result == hackpack::guest::Result::ReturnToTitle);
#endif
        (void)paused, (void)pad2, (void)debugSeat;
        ++m_frame;
        return !m_quit;
    }
    // the menus' buttons this frame (the pause menu)
    uint32_t menuHeld = paused ? 0 : MenuButtons(pad);
    uint32_t menuPressed = menuHeld & ~m->menuPrevious;
    if (!paused) m->menuPrevious = menuHeld;
    // (the local split screen: any player's START pauses everyone, any player's Select opens the map; that player's
    // pad drives the menu)
    if (coop::On() && !paused && m->level && m->job) {
        const bool up = (m->pause && m->pause->IsOpen()) || (m->map && m->map->IsOpen());
        if (!up) {
            m->menuOwner = 0;
            if (!(menuPressed & (ape::Pad_Start | ape::Pad_Select)))
                for (int i = 1; i < coop::Players(); ++i)
                    if (const ape::PadState* p = coop::Pad(i); p && (p->pressed & (ape::Pad_Start | ape::Pad_Select)) && !(p->buttons & ape::Pad_R1)) {
                        m->menuOwner = i, m->ownerPrevious = 0;
                        break;
                    }
        }
        if (m->menuOwner > 0) {
            const ape::PadState* p = coop::Pad(m->menuOwner);
            menuHeld = p ? MenuButtons(*p) : 0;
            menuPressed = menuHeld & ~m->ownerPrevious;
            m->ownerPrevious = menuHeld;
            pad = p ? *p : ape::PadState{};
        }
    } else if (!coop::On()) {
        m->menuOwner = 0;
    }
    if (!m->pause) m->pause = std::make_unique<PauseMenu>(*this);
    auto pauseAction = [this](PauseMenu::Action a) {
        const std::string path = m->level ? m->level->RegistryPath() : std::string();
        switch (a) {
        case PauseMenu::Action::None:
        case PauseMenu::Action::Resume:
            break;
        case PauseMenu::Action::Restart:   // (the job again from its last checkpoint goal)
            if (m->job) RequestLevel(path, CurrentJobId(), m->checkpointGoal);
            break;
        case PauseMenu::Action::SkipCinematic:
            RequestCinematicSkip();
            break;
        case PauseMenu::Action::Hideout:
            flow::GoToHideout(*this, CurrentJobId());
            break;
        case PauseMenu::Action::MainMenu:
            RequestFrontend();
            break;
        case PauseMenu::Action::LoadGame:
            RequestFrontend(true);
            break;
        case PauseMenu::Action::Desktop:
            RequestQuit();
            break;
        }
    };
    if (std::exchange(m->pendingFrontend, false)) {
        m->pendingLevel.clear();
        save::Forget();   // (the title: no game in progress)
        m_loadedFromSave = false;
        m->startup.reset();
        m->hub.reset();
        m->hideout.reset();
        m->map.reset();
        m->job.reset();
        m->level.reset();
        m->frontend.reset();
        m->movies.clear(), m->movie.reset(), m->moviesPending = false, m->jobDoneTime = -1;
        if (m->pause) m->pause->Close(), m->pause->ResetScreen();
        audio::StopMusic();
        audio::StopNonMusic();
        m->frontend = std::make_unique<Frontend>(*this, true, std::exchange(m->pendingLoadGame, false), menuHeld);
    }
    // the loading screen: the old level's page comes in first, the load waits for it to cover the screen
    if (!m->pendingLevel.empty() && std::exchange(m->loadingNext, false) && m->level && !paused &&
        m->loading.Begin(m->pendingJob, unsigned(m_frame) * 2654435761u, std::exchange(m->loadingHud, nullptr))) {
        m->stashLevel = std::exchange(m->pendingLevel, {}), m->stashJob = std::exchange(m->pendingJob, {});
        m->stashGoal = std::exchange(m->pendingGoal, {}), m->stashActor = std::exchange(m->freeRoamActor, {});
        Trace("loading screen: in (%s)", m->stashLevel.c_str());
    }
    if (m->loading.InPhase() && !paused) {
        if (!m->loading.Covering(dt)) {
            ++m_frame;
            return !m_quit;
        }
        m->pendingLevel = std::exchange(m->stashLevel, {}), m->pendingJob = std::exchange(m->stashJob, {});
        m->pendingGoal = std::exchange(m->stashGoal, {}), m->freeRoamActor = std::exchange(m->stashActor, {});
    }
    if (!m->pendingLevel.empty()) {
        // (the original: loading states 0 / 1 with its loading screen; here the load happens between two frames)
        const std::string path = std::exchange(m->pendingLevel, {});
        std::optional<Job::CinematicResume> resume;
        if (std::exchange(m->skipCinematic, false) && m->job) resume = m->job->CaptureCinematicSkip();
        m->startup.reset();
        m->frontend.reset();
        m->hub.reset();
        m->hideout.reset();
        m->map.reset();
        m->job.reset();
        m->level.reset();
        m->jobDoneTime = -1;
        audio::StopMusic();
        audio::StopNonMusic();
        // (the level switch, as the Hackpack's FUN_00317718: no sound zone, no mix state active)
        audio::ResetMixStates();
        audio::SetSoundZone("");
        // (the old level's screen effect goes with it: the job-fail screen's blur under the retry's wipe)
        agl::SetScreenFx({});
        SetPhase(Phase::LoadLevel);
        if (m->pause) m->pause->Close(), m->pause->ResetScreen();
        if (!resume) m->checkpointGoal.clear();
        m->level = std::make_unique<LevelSession>(LevelSession::Host{
            .playSound = [this](const char* name, float volume, uint32_t group, int priority) {
                return PlaySound(name, volume, group, priority);
            },
            .frame = [this] { return m_frame; },
            .trace = [this](const std::string& line) { Trace("%s", line.c_str()); },
            .tuneFloat = [this](const char* key) { return m->tuning.Float(key); },
            .tuneVec3 = [this](const char* key) { return m->tuning.Vec3(key); },
            .tuneHas = [this](const char* key) { return m->tuning.Has(key); },
            .prepare = [this](hp::Cooked& cooked) {
                // the wanted actors and the free-roaming one, copied in when the level lacks them
                std::vector<std::string> want = m->actors;
                if (m->job && !m->job->PlayerActor().empty()) want.push_back(m->job->PlayerActor());
                for (const std::string& a : m->coopActors)   // (the local split screen's characters and preload, game/localcoop.h)
                    if (std::find(want.begin(), want.end(), a) == want.end()) want.push_back(a);
                std::vector<std::string> streamed;
                actors::AddActors(m_archive, cooked, want, [this](const std::string& line) { Trace("%s", line.c_str()); }, &streamed);
                if (m->job) m->job->Prepare(cooked, streamed);
            },
            .action = [this](ape::Director& d, const ape::XmbNode& a) {
                if (a.NameHash() != ape::HashName("GetJobState")) return m->job && m->job->Action(d, a);
                // FUN_0007b5e8 writes the active job and the named job's saved state independently.
                // StartLevel also runs this action between jobs, including in the West hideout.
                uint32_t jobVar = 0, stateVar = 0, jobName = 0;
                a.GetU32(ape::HashName("JobVar"), &jobVar, 0);
                a.GetU32(ape::HashName("StateVar"), &stateVar, 0);
                a.GetU32(ape::HashName("Job"), &jobName, 0);
                if (jobVar && !m->jobId.empty()) d.vars.ints[jobVar] = int32_t(ape::HashName(m->jobId));
                if (stateVar && jobName) {
                    constexpr uint32_t states[] = {
                        ape::HashName("unavailable"), ape::HashName("available"), ape::HashName("complete"),
                    };
                    const auto& jobs = progress::Data().jobs;
                    const auto job = std::find_if(jobs.begin(), jobs.end(), [jobName](const progress::JobInfo& info) {
                        return ape::HashName(info.id) == jobName;
                    });
                    const auto state = job == jobs.end() ? progress::JobState::Locked : progress::Job(job->id);
                    d.vars.ints[stateVar] = int32_t(states[size_t(state)]);
                }
                return true;
            },
            .messageBox = [this](const std::string& msg, const std::string& cont) {
                if (m->job) m->job->MessageBox(msg, cont);
            },
            .animEvent = [this](int entity, const ape::XmbNode& ev) {
                if (m->job) m->job->AnimEvent(entity, ev);
            },
            .adoptNamedEntity = [this](const std::string& instance) {
                return m->job ? m->job->AdoptPlacedProp(instance) : -1;
            },
        });
        // the level's game: the job a new game runs there (Paris/Streets: Paris_Prologue), or --job
        // (a requested one: the debug menu's warps)
        const std::string requested = std::exchange(m->pendingJob, {});
        const std::string goal = std::exchange(m->pendingGoal, {});
        std::string job = requested.empty() ? (m_config.job.empty() ? DefaultJob(m_archive, path) : m_config.job)
                        : requested == "default" ? DefaultJob(m_archive, path) : requested;
        if (job == "none") job.clear();
        m->jobId = job;
        if (!job.empty()) m->job = std::make_unique<Job>(*this, job, !goal.empty() ? goal : requested.empty() ? m_config.goal : std::string());
        // (between the jobs, the hub with no job but a player)
        std::string freeRoam = std::exchange(m->freeRoamActor, {});
        // (developers, --job none with SLY4_FREE_ROAM=<actor definition>: the hub's free roam as that actor)
        static bool freeRoamEnvUsed = false;
        if (static const char* fr = std::getenv("SLY4_FREE_ROAM"); fr && *fr && job.empty() && freeRoam.empty() && !freeRoamEnvUsed)
            freeRoam = fr, freeRoamEnvUsed = true;
        if (job.empty() && !freeRoam.empty()) {
            m->job = std::make_unique<Job>(*this, std::string(), std::string());
            m->job->SetFreeRoam(freeRoam, {});   // (the actor's clips are streamed in with the level; the spawn below)
        }
        // a level with players (a job, free roam) brings in the split screen's characters and its preload; the
        // front end and the hideout only the chosen ones
        m->coopActors = m->job ? coopActorsFor(m_archive, path) : coop::WantedActors();
        if (coop::On() && m->job)
            Trace("split screen: preload %s: %zu characters", coop::PreloadName(coop::PreloadPolicy()), m->coopActors.size());
        m->level->Load(m_archive, path);
        if (m->job && job.empty()) m->job->SetFreeRoam(freeRoam, Hub::Spawn(*this, *m->level, path, std::exchange(m->freeRoamSpawn, {})));
        if (m->job) m->job->Attach(*m->level);
        m->level->Start();
        if (m->job && !job.empty()) JobStarted(job);   // (before the goals start: the first checkpoint's resume point follows)
        if (m->job) m->job->Start(*m->level, resume ? &*resume : nullptr);
        // the hideout (its LevelParams' Mechanic) or the hub's job markers
        ape::XmbNode params, mechanic;
        if (!m->job && Hideout::Find(*m->level, &params, &mechanic)) {
            if (progress::Loaded()) {   // (the resume point between the jobs: this hideout's episode, no job)
                progress::State& st = progress::Current();
                const progress::EpisodeInfo* here = nullptr;
                for (const progress::EpisodeInfo& e : progress::Data().episodes)
                    if (ape::HashName(flow::LevelPath(e.hideout)) == ape::HashName(path) &&
                        (!here || e.id == st.episode || (progress::Episode(e.id) == progress::EpisodeState::Open &&
                                                         progress::Episode(here->id) != progress::EpisodeState::Open)))
                        here = &e;
                if (here) st.episode = here->id, st.hideout = here->hideout;
                st.job.clear(), st.goal.clear();
                progress::Changed();
                RequestAutosave("hideout");
            }
            m->hideout = std::make_unique<Hideout>(*this, *m->level, params, mechanic);
        }
        if (m->job && job.empty()) {
            m->hub = std::make_unique<Hub>(*this, *m->level, *m->job);
            Hub* hub = m->hub.get();
            m->job->SetTriggerHandler([hub](const std::string& t, int seat) { hub->Trigger(t, seat); });
        }
        SetPhase(Phase::InLevel);
        if (m->loading.InPhase()) {
            m->loading.Loaded();
            Trace("loading screen: loaded");
        }
    }
    if (paused) {
        // (the menu open or the time frozen: no update at all, the picture keeps drawing)
    } else if (m->loading.Holding(dt)) {
        // (the new level's loading page at its idle: the level waits under it)
    } else if (m->startup) {
        if (!m->startup->Update(dt, pad.pressed)) {
            m->startup.reset();
            audio::ContinueGroups(kStartupPausedGroups);
            if (m->frontend) m->frontend->ShowTitle();
        } else if (m->frontend) {
            m->frontend->Update(dt, ape::PadState{});   // (the level runs; the menus get no input yet)
        }
    } else if (m->frontend) {
        m->frontend->Update(dt, pad);
    } else if (m->movie || m->moviesPending) {
        // the movies between the jobs (an episode's outro, the next one's intro), then the next level
        if (m->movie && !m->movie->Update(dt, menuPressed)) m->movie.reset();
        if (!m->movie && !m->movies.empty()) {
            m->movie = std::make_unique<EpisodeMovie>(*this, m->movies.front());
            m->movies.pop_front();
        }
        if (!m->movie && m->movies.empty()) {
            m->moviesPending = false;
            if (m->afterMovies.empty()) RequestFrontend();
            else RequestLevel(m->afterMovies, "none");
        }
    } else if (m->level && m->pause && m->pause->IsOpen()) {
        // the pause menu (game/pausemenu.h): the world stands still, the HUD (the menu's frame) goes on
        ape::Hud_Update(dt);
        pauseAction(m->pause->Update(dt, menuHeld, menuPressed));
    } else if (m->level && m->map && m->map->IsOpen()) {
        // the map / status screen (game/mapmenu.h): the world stands still
        auto axis = [](uint8_t v) { return (float(v) - 128.0f) / 127.0f; };
        m->map->Update(dt, menuPressed, axis(pad.lx), axis(pad.ly), axis(pad.rx), axis(pad.ry));
    } else if (m->level && (menuPressed & ape::Pad_Select) && !(menuHeld & ape::Pad_R1) && !(m->hideout && m->hideout->InMenu()) &&
               !(m->hub && m->hub->InMenu()) && !(m->job && (m->job->Cinematic() || m->job->MoviePlaying()))) {
        if (!m->map) m->map = std::make_unique<MapMenu>(*this);
        m->map->Open(*m->level, m->jobId, m->job ? m->job->GoalText() : std::string(), m->job.get());
    } else if (m->level && (std::exchange(m_pauseExtras, false) || (menuPressed & ape::Pad_Start)) && !(m->hideout && m->hideout->InMenu()) &&
               !(m->hub && m->hub->InMenu()) && !(m->job && m->job->MoviePlaying())) {   // (RPCS3 yes2: START in a movie: nothing)
        const bool extras = !(menuPressed & ape::Pad_Start);   // (RequestPauseExtras: FUN_002e7694's state 0xd)
        PauseMenu::Context c;
        c.job = m->job && !m->jobId.empty();
        c.cinematic = m->job && m->job->Cinematic();
        c.skipCinematic = m->job && m->job->CanSkipCinematic();
        c.hideout = !flow::HideoutPath(CurrentJobId()).empty();
        c.canSave = progress::Loaded() && save::CurrentSlot() >= 0;
        if (extras) m->pause->OpenExtras(c);
        else m->pause->Open(c);
    } else if (m->hideout) {
        m->hideout->SetStick(paused ? 0.0f : (float(pad.rx) - 128.0f) / 127.0f, paused ? 0.0f : (float(pad.ry) - 128.0f) / 127.0f);
        m->hideout->SetPads(paused ? nullptr : &pad, paused ? nullptr : pad2);   // (the table tennis players)
        m->hideout->Update(dt, menuHeld, menuPressed);   // (the hideout's menus, then the level)
    } else if (m->job) {
        if (!m->hub || m->hub->Update(dt, menuHeld, menuPressed))
            m->job->Update(dt, pad);   // (the goals, the player, then the level)
        else
            m->level->Update(dt);
        // the job done: once its end has played (the save free again, or 6 s), the next level (game/flow.h)
        if (m->jobDoneTime >= 0 && !m->jobId.empty() && (m->jobDoneTime += dt) > 1.0f &&
            (!m->job->SaveBlocked() || m->jobDoneTime > 6.0f)) {
            m->jobDoneTime = -1;
            const flow::Next next = flow::AfterJob(m->jobId);
            Trace("flow: %s done -> %s%s%s, %zu movies", m->jobId.c_str(), next.level.empty() ? "the front end" : next.level.c_str(),
                  next.episodeDone.empty() ? "" : " (episode complete, next ", next.episodeDone.empty() ? "" : (next.nextEpisode + ")").c_str(),
                  next.movies.size());
            m->movies.assign(next.movies.begin(), next.movies.end());
            m->afterMovies = next.level;
            m->moviesPending = true;
            m->hub.reset();
            m->job.reset();
            m->level.reset();
            audio::StopMusic();
            audio::StopNonMusic();
        }
    } else if (m->level) {
        m->level->Update(dt);
    }
    if (!paused) gui::Gui_Update(dt);
    if (!paused && m->pause && m->level) m->pause->UpdateScreen(dt, m->map && m->map->BackdropActive());
    if (m->job && !m->frontend) m->job->HudsUnderMenu(m->pause && m->pause->IsOpen());
    // the save: the time played in a level, then a requested autosave with its icon (notes/SAVE.md)
    if (!paused && m->level && progress::Loaded()) progress::Current().playTime += double(dt);
    // (written once the game has been free for two frames: the goal the end of a cutscene activates is the save's,
    // as the PS3's "autosave warning"; and not while the last save's icon still shows, the original's save time)
    m->saveFree = (m->job && m->job->SaveBlocked()) ? 0 : m->saveFree + 1;
    if (!m->autosave.empty() && !m->startup && ((m->saveFree >= 2 && m->saveIcon < 0) || m->autosaveNow)) {
        const std::string reason = std::exchange(m->autosave, {});
        m->autosaveNow = false;
        const bool ok = save::Store(m->strings, reason.c_str());
        Trace("autosave %s slot %d %s", reason.c_str(), save::CurrentSlot(), ok ? "ok" : "FAILED");
        if (ok && m->level) {
            m->saveIcon = std::max(0.5f, m->tuning.Float("Game.SaveTime", 0.5f)) + 1.5f;
            if (ape::Hud_Find("FX_AutoSave")) {
                ape::Hud_Show("FX_AutoSave");
            } else if (!std::exchange(m->iconMissing, true)) {
                Trace("autosave: no FX_AutoSave HUD in this level");
            }
        }
    }
    if (m->saveIcon >= 0 && (m->saveIcon -= dt) < 0) ape::Hud_Hide("FX_AutoSave");
    perf::Lap lap;   // (developers, SLY4_PERF, game/perfprobe.h)
    {
        bool sneaking = false, alerted = false;
        if (m->job && !paused) m->job->MusicInputs(&sneaking, &alerted);
        audio::UpdateMultistateMusic(paused ? 0.0f : dt, sneaking, alerted);
        audio::UpdateMusic(paused ? 0.0f : dt);
    }
    audio::Update(dt);
    SLY4_PERF_MARK(lap, "audio");
    if (m_config.headless) {
        // (no output device: the mixer runs at the frame's pace so the music and sounds advance as they would)
        const int samples = std::max(1, int(std::lround(scream::kSampleRate * dt)));
        std::vector<float> pcm(size_t(2 * samples));
        scream::Render(pcm.data(), samples);
        m->wav.write(pcm.data(), samples);
        if (m_trace)
            for (const float sample : pcm) m->audioPeak = std::max(m->audioPeak, std::abs(sample));
        SLY4_PERF_MARK(lap, "mixer");
    }
    ++m_frame;
    return !m_quit;
}

// [Display] Aspect Ratio: the picture centred in the framebuffer, black around it (agl::SetWindowRegion: the
// frames and the 2D passes go into it). A hacking mission is drawn into the same picture: the original's minigames are
// levels of the game in its one frame (the mission was given the whole window while the last level frame's
// region was still set, so its projection had the window's shape squeezed into the picture: at 16:9 in a 32:9 window
// the picture was 32:9 squashed into 16:9 and sideways motion looked half as fast)
void GameApp::Draw(int width, int height) {
    const ape::display::Size picture = pc::Picture(width, height);
    m_region = {0, 0, 0, 0};
    agl::SetWindowRegion(0, 0, 0, 0);
    if (picture.width < width || picture.height < height) {
        const uint8_t black[4] = {0, 0, 0, 255};
        agl::Set2DScale(1, 1);
        agl::Begin2D(m_window, width, height);
        agl::Clear2D(black);
        m_region = {(width - picture.width) / 2, (height - picture.height) / 2, picture.width, picture.height};
        agl::SetWindowRegion(m_region[0], m_region[1], m_region[2], m_region[3]);
    }
#if SLY4_HACKPACK_GUEST
    if (m->mission.active) {
        hackpack::guest::Draw(picture.width, picture.height);
        DebugMenu_Draw();
        return;
    }
#endif
    drawPicture(picture.width, picture.height);
}

void GameApp::drawPicture(int width, int height) {
    if (m->startup) {
        m->startup->Draw(width, height);
        return;
    }
    if (m->movie || m->moviesPending) {
        if (m->movie) {
            m->movie->Draw();
        } else {
            const uint8_t black[4] = {0, 0, 0, 255};
            agl::Set2DScale(1, 1);
            agl::Begin2D(m_window);
            agl::Clear2D(black);
        }
        DebugMenu_Draw();
        return;
    }
    if (m->frontend) {
        m->frontend->Draw(width, height);
        agl::EndFrame(m_window, true, false, true);
    } else if (m->level) {
        // (the local split screen: a view per player, game/localcoop.h)
        // (with the split screen on, a photo's picture is its player's view, taken in drawViews)
        const int split = m->job ? m->job->Views() : 1;
        const int views = !m->scenePicture || split > 1 ? split : 1;
        const bool map = m->map && m->map->IsOpen();
        const bool menu = (m->pause && m->pause->IsOpen()) || map;
        if (views > 1 && !menu) return drawViews(views, width, height);
        // (a menu up during the split screen: its player's view, full screen)
        int view = 0;
        for (int i = 1; menu && views > 1 && i < views; ++i)
            if (m->job->ViewSeat(i) == m->menuOwner) view = i;
        // (and with others in the level, only this player's meter: Job::BeginView)
        // (EndFrame draws the HUD's 3D pass: the view's HUD states until then)
        const bool views1 = m->job && coop::On();
        if (views1) m->job->BeginView(view, float(width) / float(std::max(1, height)), false, !map);
        if (m->job) m->job->DrawSearchlights();
        m->level->Draw(width, height, !m->scenePicture);
        agl::EndFrame(m_window, true, false, true);
        if (views1) m->job->EndViews();
    } else {
        agl::EndFrame(m_window, true, false, true);
    }
    if (m->scenePicture) {   // (the scene without the GUI: the polaroid's picture)
        int w = 0, h = 0;
        std::string rgb;
        if (agl::Read2D(m_window, &w, &h, &rgb)) std::exchange(m->scenePicture, {})(w, h, rgb);
        else m->scenePicture = {};
    }
    float sx, sy;
    gui::HudGuiScale(float(width) / float(height), &sx, &sy);
    gui::SetScreenScale(sx, sy);
    agl::Set2DScale(sx, sy);
    agl::Begin2D(m_window, width, height);
    gui::Renderer().Begin();
    if (!DebugMenu_HudHidden()) {   // (F11, Debug mode)
        if (m->frontend) gui::Gui_Draw(gui::Gui_Find("FrontEnd"));
        else if (m->level) gui::Gui_Draw(gui::Gui_Find("InGame"));
        gui::Gui_Draw(gui::Gui_Find("Common"));
    }
    if (coop::On() && m->level && !m->frontend && !(m->map && m->map->IsOpen())) {
        if (m->hideout && !DebugMenu_HudHidden()) m->hideout->DrawPlayers(width, height, sx, sy);
        coop::DrawWaitingNotes(width, height, sx, sy, float(m_frame) / 60.0f, 1);
    }
    gui::Renderer().End();
    if (m->job && !m->frontend) m->job->DrawOverlay(width, height);
    awards::Draw();   // (the pause menu's Trophies page and the unlock popup)
    DebugMenu_Draw();
}

// The local split screen's frame (game/localcoop.h, docs/COOP.md "Sly 4"): each player's view drawn into its part of
// the window (agl::SetWindowRegion) with that player's camera, HUD meter and the GUI fitted to the view's shape, its
// markers over the others; then the dividers, each view's colour frame and the shared bar over the whole window.
void GameApp::drawViews(int views, int width, int height) {
    namespace cc = cane::coop;
    const cc::Layout layout = coop::ViewLayout(views, width, height);
    const float scale = float(std::clamp(coop::Settings().viewScalePercent, 50, 100)) / 100.0f;
    std::vector<coop::ViewPlayer> players;
    std::vector<int> seats;
    std::vector<std::string> characters;
    for (int i = 0; i < views; ++i) {
        characters.push_back(coop::CharacterName(m->job->ViewCharacter(i)));
        coop::ViewPlayer p;
        p.seat = m->job->ViewSeat(i);
        if (const float* pos = m->job->ViewPosition(i)) std::copy(pos, pos + 3, p.pos);
        players.push_back(p);
        seats.push_back(p.seat);
    }
    // (the window black first: the bar, the dividers and the spare cell are not drawn by the views)
    agl::SetWindowRegion(m_region[0], m_region[1], m_region[2], m_region[3]);
    agl::Set2DScale(1, 1);
    agl::Begin2D(m_window, width, height);
    const uint8_t black[4] = {0, 0, 0, 255};
    agl::Clear2D(black);
    for (int i = 0; i < views; ++i) {
        const cc::Rect& r = layout.aview[size_t(i)];
        const float aspect = float(r.w) / float(std::max(1, r.h));
        m->job->BeginView(i, aspect, !layout.bar.empty());
        agl::SetWindowRegion(m_region[0] + r.x, m_region[1] + r.y, r.w, r.h);
        // Each EndFrame consumes the beam and projector draws for that view.
        m->job->DrawSearchlights();
        // a player's photo: its view without the HUD's 3D pass (the frame), read back and cut out of the window
        // (as the single picture's frame: drawPicture)
        const bool picture = m->scenePicture && seats[size_t(i)] == m->scenePictureSeat;
        m->level->Draw(std::max(16, int(float(r.w) * scale)), std::max(16, int(float(r.h) * scale)), !picture);
        agl::EndFrame(m_window, true, false, false);
        if (picture) {
            int w = 0, h = 0;
            std::string rgb;
            auto done = std::exchange(m->scenePicture, {});
            const int x0 = m_region[0] + r.x, y0 = m_region[1] + r.y;
            if (agl::Read2D(m_window, &w, &h, &rgb) && x0 >= 0 && y0 >= 0 && x0 + r.w <= w && y0 + r.h <= h) {
                std::string cut(size_t(r.w) * size_t(r.h) * 3, '\0');
                for (int y = 0; y < r.h; ++y)
                    std::copy_n(rgb.data() + (size_t(y0 + y) * size_t(w) + size_t(x0)) * 3, size_t(r.w) * 3, cut.data() + size_t(y) * size_t(r.w) * 3);
                done(r.w, r.h, cut);
            }
        }
        float sx, sy;
        gui::HudGuiScale(aspect, &sx, &sy);
        gui::SetScreenScale(sx, sy);
        agl::Set2DScale(sx, sy);
        agl::Begin2D(m_window, r.w, r.h);
        gui::Renderer().Begin();
        if (!DebugMenu_HudHidden()) {
            gui::Gui_Draw(gui::Gui_Find("InGame"));
            gui::Gui_Draw(gui::Gui_Find("Common"));
            float cam[16], fov = 55;
            if (m->job->ViewCamera(i, cam, &fov)) coop::DrawViewOverlay(players[size_t(i)].seat, cam, coop::ViewFov(fov, aspect), aspect, sx, sy, players);
        }
        gui::Renderer().End();
        m->job->DrawOverlay(r.w, r.h);
    }
    m->job->EndViews();
    m->scenePicture = {};   // (its player has no view now: no picture)
    agl::SetWindowRegion(m_region[0], m_region[1], m_region[2], m_region[3]);
    float sx, sy;
    gui::HudGuiScale(float(width) / float(std::max(1, height)), &sx, &sy);
    gui::SetScreenScale(sx, sy);
    agl::Set2DScale(sx, sy);
    agl::Begin2D(m_window, width, height);
    gui::Renderer().Begin();
    coop::BarInfo bar;
    if (progress::Loaded()) bar.coins = progress::Coins();
    {
        int b = 0, bt = 0, mk = 0, mt = 0;
        if (m->job->BarCounts(&b, &bt, &mk, &mt)) {
            if (bt > 0) bar.bottles = b, bar.bottlesTotal = bt;
            if (mt > 0) bar.masks = mk, bar.masksTotal = mt;
        }
    }
    if (!DebugMenu_HudHidden()) {
        bar.objective = m->job->GoalText();
        coop::DrawFrameOverlay(layout, seats, characters, width, height, sx, sy, bar, float(m_frame) / 60.0f);
    }
    gui::Renderer().End();
    awards::Draw();
    // the debug menu another player opened (R1 + Select on its pad) inside that player's view, the split going on
    // (docs/COOP.md: "opens the menu in their view"); player 1's over the whole window
    int ownerView = 0;
    if (DebugMenu_Open() && coop::MenuOwner() > 0)
        for (int i = 1; i < views; ++i)
            if (m->job->ViewSeat(i) == coop::MenuOwner()) ownerView = i;
    if (ownerView > 0) {
        const cc::Rect& r = layout.aview[size_t(ownerView)];
        float vx, vy;
        gui::HudGuiScale(float(r.w) / float(std::max(1, r.h)), &vx, &vy);
        gui::SetScreenScale(vx, vy);
        agl::Set2DScale(vx, vy);
        agl::SetWindowRegion(m_region[0] + r.x, m_region[1] + r.y, r.w, r.h);
        agl::Begin2D(m_window, r.w, r.h);
        DebugMenu_Draw();
        agl::SetWindowRegion(m_region[0], m_region[1], m_region[2], m_region[3]);
        gui::SetScreenScale(sx, sy);
        agl::Set2DScale(sx, sy);
    } else {
        DebugMenu_Draw();
    }
}

void GameApp::RequestScenePicture(std::function<void(int, int, const std::string&)> done, int seat) {
    m->scenePicture = std::move(done);
    m->scenePictureSeat = seat;
}

void GameApp::Shutdown() {
    if (!m) return;
    DebugMenu_Shutdown();
    awards::Shutdown();
    m->options.Save();
    if (m_trace && m_config.headless) Trace("audio mixed ticks=%d peak=%.8f", m_frame, m->audioPeak);
    m->startup.reset();
    m->frontend.reset();
    m->movie.reset();
    m->hub.reset();
    m->hideout.reset();
    m->map.reset();
    m->pause.reset();
    m->job.reset();
    m->level.reset();
    gui::Gui_SetAnchor3D({});
    gui::Scene_Clear();
    gui::Texture_ReleaseAll();
    gui::SetHost({});
    g_tuning = nullptr;
    gui::SetRenderer(nullptr);
    m->commonGui.reset();
    m->frontendGui.reset();
    m->inGameGui.reset();
    Trace("end");
    m.reset();
}

}  // namespace cane::sly4
