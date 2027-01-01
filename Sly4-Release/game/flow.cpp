// Between the jobs. See flow.h.
#include "flow.h"
#include "game.h"
#include "progress.h"

#include "name_hash.h"

#include <cctype>

namespace cane::sly4::flow {

namespace {
// "Movies/Japan/Village/Japan_Flash_Intro.bik" -> the installation's "MOVIES/JAPAN/VILLAGE/JAPAN_FLASH_INTRO.BIK"
std::string moviePath(std::string p) {
    for (char& c : p) c = char(std::toupper(static_cast<unsigned char>(c)));
    return p;
}
}  // namespace

std::string LevelPath(const std::string& levelName) {
    if (levelName.empty()) return {};
    const auto& paths = progress::Data().levelPaths;
    for (const auto& [name, path] : paths)
        if (ape::HashName(name) == ape::HashName(levelName)) return path;
    return {};
}

const progress::EpisodeInfo* EpisodeOf(const std::string& job) {
    const progress::Catalog& data = progress::Data();
    if (const progress::JobInfo* j = job.empty() ? nullptr : data.Job(job))
        if (size_t(j->episode) < data.episodes.size()) return &data.episodes[size_t(j->episode)];
    if (progress::Loaded()) return data.Episode(progress::Current().episode);
    return nullptr;
}

std::string HideoutPath(const std::string& job) {
    const progress::EpisodeInfo* e = EpisodeOf(job);
    return e ? LevelPath(e->hideout) : std::string();
}

Next AfterJob(const std::string& job) {
    Next n;
    const progress::Catalog& data = progress::Data();
    const progress::JobInfo* j = data.Job(job);
    const progress::EpisodeInfo* e = EpisodeOf(job);
    if (!j || !e) return n;
    // (FUN_002e5414: the job's own next level, else the episode's; a replay goes to the LevelHideout)
    n.level = LevelPath(!j->next.empty() ? j->next : e->afterJob);
    if (!j->movie.empty()) n.movies.push_back(moviePath(j->movie));
    // (FUN_0048ec64: the episode complete -> FUN_002e15bc / FUN_00488d88, its outro, then the next story episode)
    if (progress::Loaded() && progress::Episode(e->id) == progress::EpisodeState::Complete) {
        n.episodeDone = e->id;
        if (!e->endMovie.empty()) n.movies.push_back(moviePath(e->endMovie));
        const int at = data.EpisodeIndex(e->id);
        for (size_t i = size_t(at + 1); at >= 0 && i < data.episodes.size(); ++i) {
            const progress::EpisodeInfo& next = data.episodes[i];
            if (!next.gameFlow) continue;
            n.nextEpisode = next.id;
            if (!next.startMovie.empty()) n.movies.push_back(moviePath(next.startMovie));
            const std::string hideout = LevelPath(next.hideout);
            if (!hideout.empty()) n.level = hideout;
            break;
        }
        // (the last episode: the Epilogue's h_c9f8b7b3 is "FrontEnd": the credits, then the title)
        if (n.nextEpisode.empty()) n.level.clear();
    }
    if (ape::HashName(n.level) == ape::HashName("UI/Frontend")) n.level.clear();
    return n;
}

namespace {
void enterHideout(GameApp& app, const progress::EpisodeInfo* e) {
    const std::string path = e ? LevelPath(e->hideout) : std::string();
    if (path.empty()) return;
    if (progress::Loaded()) {
        // (the resume point between jobs: the episode, its hideout, no job; FUN_004888ac writes the same)
        progress::State& s = progress::Current();
        s.episode = e->id, s.hideout = e->hideout;
        s.job.clear(), s.goal.clear();
        progress::Changed();
    }
    app.Trace("flow: to the hideout %s", path.c_str());
    app.RequestLoadingScreen();
    app.RequestLevel(path, "none");
}
}  // namespace

void GoToHideout(GameApp& app, const std::string& job) { enterHideout(app, EpisodeOf(job)); }

const progress::EpisodeInfo* EpisodeOfHideout(const std::string& levelName) {
    if (levelName.empty()) return nullptr;
    for (const progress::EpisodeInfo& e : progress::Data().episodes)
        if (!e.hideout.empty() && ape::HashName(e.hideout) == ape::HashName(levelName)) return &e;
    return nullptr;
}

bool EnterHideout(GameApp& app, const std::string& levelName) {
    const progress::EpisodeInfo* e = EpisodeOfHideout(levelName);
    if (!e) return false;
    enterHideout(app, e);
    return true;
}

}  // namespace cane::sly4::flow
