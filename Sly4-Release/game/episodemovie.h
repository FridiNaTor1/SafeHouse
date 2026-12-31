#pragma once
// The movies between the jobs (game/flow.h): a job's movieOnJobComplete, an episode's outro (endMovie) and the
// next episode's intro (startMovie), full screen over black, in the main loop like the startup movie (game/movie.h).
// START or Circle skips one (as the startup movie).
#include <cstdint>
#include <memory>
#include <string>

namespace cane::sly4 {

class GameApp;

class EpisodeMovie {
public:
    // path: the installation's MOVIES/... file; a movie that is not installed ends at once
    EpisodeMovie(GameApp& app, const std::string& path);
    ~EpisodeMovie();
    bool Update(float dt, uint32_t pressed);   // false: over
    void Draw();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
