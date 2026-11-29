#pragma once
// Resource lifetime counters and the --leak-check self-test (notes/ENGINE.md "Resource lifetime / leak check").
//
// Every system that keeps objects for the game reports what it holds now: the world (entities, their parts, the level's
// render instances / emitters / particles / lights / bone palettes, the recycling lists), agl's GPU objects (textures,
// buffers, their bytes, the queued triangles), the directors (the level's and the started instances), the sound system
// (live sounds, SCREAM voices / streams, banks), the GUI (widgets, textures), the HUD's 3D copies, the heap and the
// process's resident set, and the minigames' own (actors, physics bodies, trails: leak::Provide).
//
// --leak-check FRAMES (with --level STAGE, usually an autoplay): samples every --leak-every frames (60) after a
// warm-up (600); --leak-loads N instead leaves the stage for its arcade and comes back N times (every 600 frames each
// way) and samples after each return. At the end every counter's late values are compared with its early ones: the
// largest of the first two thirds of the samples vs the largest of the last third (the peaks) and the smallest of the
// middle third vs the smallest of the last third (the floors; loads: after the 2nd return vs after the last), and the
// run fails (exit 1) when a counter's peak and floor both grew past its limit (max(an absolute slack, a share of the
// early value)): a peak that comes and goes (a HUD shown for a moment, a stage's periodic heap peak) is no leak.
// BENTLEY_LEAK_INJECT=COUNTER:N:EVERY (developers): a fake leak of N per EVERY frames on that counter (the check's test).
// --leak-report FILE: every sample as CSV and the verdicts. Needs the headless mode (no GPU: exit 77 otherwise, unless
// BENTLEY_LEAK_GPU=1) and an explicit install (--data-dir or BENTLEY_INSTALL: exit 77 without one).
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace game {
class GameApp;
namespace leak {

struct Options {
    int frames = 0;        // --leak-check N: the main loop's frames to run (0: off)
    int every = 60;        // --leak-every N (dense: a peak that comes and goes is seen in every window)
    int warmup = 600;      // --leak-warmup N
    int loads = 0;         // --leak-loads N: stage -> arcade -> stage cycles
    int loadEvery = 600;   // frames on each side of a cycle
    std::string report;    // --leak-report FILE
};
void Configure(const Options& o);
const Options& Config();
bool Enabled();

// a game system's counter (the minigames register theirs at start-up)
void Provide(const std::string& name, std::function<double()> fn);

using Sample = std::vector<std::pair<std::string, double>>;
Sample Take();

// an autoplay run reached its results: the run ends (the window closes), or with BENTLEY_AUTOPLAY_REPLAY=1 the --level
// stage starts again (the long leak runs: a stage's spawns and its reload, over and over)
void AutoplayEnd(GameApp& app);

// the main loop's frame (frames since the boot ended): samples, the load cycles; false: the run is over
bool Frame(GameApp& app, int frame);
// the verdict (0 flat, 1 a counter grew), the report written
int Finish();

}  // namespace leak
}  // namespace game
