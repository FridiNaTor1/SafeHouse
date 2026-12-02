// Resource lifetime counters and the --leak-check self-test: see leakcheck.h and notes/ENGINE.md.
#include "leakcheck.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#if defined(__GLIBC__)
#include <malloc.h>
#endif
#if defined(__linux__)
#include <unistd.h>
#endif

#include <GLFW/glfw3.h>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../middleware/sound.h"
#include "../ui/gui_widget.h"
#include "alterego.h"
#include "director.h"
#include "game.h"
#include "sparkrunner.h"
#include "systemcracker.h"
#if BENTLEY_AGL
#include "../agl/agl_internal.h"
#include "../world/hud3d.h"
#include "../world/world.h"
#include "vulkan/gl_vulkan.h"
#endif

namespace game {
namespace leak {
namespace {
Options g_opt;
std::vector<std::pair<std::string, std::function<double()>>>& providers() {
    static std::vector<std::pair<std::string, std::function<double()>>> p;
    return p;
}
#if BENTLEY_AGL
std::map<std::string, int> entityKinds() {
    std::map<std::string, int> k;
    for (const auto& e : world::Current().Entities()) ++k[e->def ? e->def->name : "?"];
    return k;
}
std::map<std::string, int> g_kindsFirst, g_kindsLast;
#endif
struct Taken {
    int frame = 0;
    int side = 0;   // loads: 0 the stage, 1 the arcade
    Sample values;
};
std::vector<Taken> g_samples;
int g_cycle = 0;           // loads: the cycles done
int g_lastSwitch = 0;
bool g_inStage = true;

// BENTLEY_LEAK_INJECT=COUNTER:N:EVERY: a fake leak for testing the check: N more on that counter every EVERY frames
// (COUNTER "heap.alloc": a real one, N bytes malloc'ed, written and never freed every EVERY frames: heap.bytes grows)
struct Inject {
    std::string counter;
    double n = 0;
    int every = 0;
};
const Inject& inject() {
    static const Inject in = [] {
        Inject r;
        if (const char* v = std::getenv("BENTLEY_LEAK_INJECT")) {
            const std::string sv = v;
            const size_t a = sv.find(':'), b = a == std::string::npos ? a : sv.find(':', a + 1);
            if (b != std::string::npos) r.counter = sv.substr(0, a), r.n = std::atof(sv.c_str() + a + 1), r.every = std::max(1, std::atoi(sv.c_str() + b + 1));
        }
        return r;
    }();
    return in;
}

double rssBytes() {
#if defined(__linux__)
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        long pages = 0, resident = 0;
        const int n = std::fscanf(f, "%ld %ld", &pages, &resident);
        std::fclose(f);
        if (n == 2) return double(resident) * double(sysconf(_SC_PAGESIZE));
    }
#endif
    return 0;
}
double heapBytes() {
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
    const struct mallinfo2 mi = mallinfo2();
    return double(mi.uordblks) + double(mi.hblkhd);
#else
    return 0;
#endif
}

// informational counters (reported, never a failure): the resident set (the software renderer's own pipelines and
// caches grow with the materials it meets), the recycling pools (their size follows the mix of what was removed; what
// they recycle, level.instances / emitters / lights, is checked)
bool informational(const std::string& name) {
    return name == "proc.rss" || name == "world.freeInstances" || name == "world.freeEmitters" || name == "world.freeLights" ||
           name == "world.spawnNames" || name == "vk.garbage" ||
           // (what one frame needed: the streamed buffers' sizes follow its draws, the layer's bytes in use peak while a
           // reload's old objects wait for their frame; what is allocated for them, gpu.buffers and vk.blockBytes, is checked)
           name == "gpu.bufferBytes" || name == "vk.usedBytes";   // (one per definition ever spawned: bounded by the level's definitions)
}
// a counter's allowed growth: an absolute slack, or a share of its early value
double limitOf(const std::string& name, double early) {
    double abs = 16, share = 0.10;
    if (name == "heap.bytes") abs = 8.0 * 1024 * 1024, share = 0.10;
    else if (name == "proc.rss") abs = 48.0 * 1024 * 1024, share = 0.10;   // (the software renderer's own memory too)
    else if (name == "snd.fileBytes") abs = 64.0 * 1024 * 1024, share = 0;   // (the stream cache's budget)
    else if (name == "vk.ringBytes") abs = 136.0 * 1024 * 1024, share = 0;   // (a frame's upload ring: up to 128 MB a slot)
    else if (name.find("Bytes") != std::string::npos) abs = 1024.0 * 1024, share = 0.05;
    else if (name == "level.particles") abs = 512, share = 0.25;            // (bursts: explosions, pickups)
    else if (name == "level.bones") abs = 12 * 32, share = 0.10;            // (32 bones of palette)
    else if (name == "snd.log") abs = 4096, share = 0;                      // (bounded at 4096)
    else if (name.rfind("snd.", 0) == 0) abs = 24, share = 0;               // (sounds come and go)
    return std::max(abs, early * share);
}

void writeReport(const std::vector<std::string>& verdicts) {
    if (g_opt.report.empty()) return;
    FILE* f = std::fopen(g_opt.report.c_str(), "w");
    if (!f) return;
    if (!g_samples.empty()) {
        std::fprintf(f, "frame");
        for (const auto& [n, v] : g_samples.front().values) std::fprintf(f, ",%s", n.c_str());
        std::fputc('\n', f);
        for (const Taken& t : g_samples) {
            std::fprintf(f, "%d", t.frame);
            for (const auto& [n, v] : t.values) std::fprintf(f, ",%.0f", v);
            std::fputc('\n', f);
        }
    }
    for (const std::string& v : verdicts) std::fprintf(f, "# %s\n", v.c_str());
    std::fclose(f);
}

// the stage being checked and its minigame's arcade
std::string stage() { return ape::Config().startLevel; }
bool inMinigame() { return sc::Active() || sr::Active() || ae::Active(); }
void startStage(GameApp& app) {
    const std::string s = stage();
    if (!ae::StartLevel(app, s) && !sr::StartLevel(app, s)) sc::StartLevel(app, s);
}
void leaveStage(GameApp& app) {
    if (ae::Active()) ae::LeaveToArcade(app);
    else if (sr::Active()) sr::LeaveToArcade(app);
    else if (sc::Active()) sc::LeaveToArcade(app);
}
}  // namespace

void AutoplayEnd(GameApp& app) {
    const char* r = std::getenv("BENTLEY_AUTOPLAY_REPLAY");
    if (r && *r && std::strcmp(r, "0") != 0 && !stage().empty()) {
        ape::Log("autoplay: %s again @%d", stage().c_str(), ape::Frame());
        startStage(app);
        return;
    }
    if (GLFWwindow* win = ape::ApeCore_Window()) glfwSetWindowShouldClose(win, GLFW_TRUE);
}

void Configure(const Options& o) { g_opt = o; }
const Options& Config() { return g_opt; }
bool Enabled() { return g_opt.frames > 0 || g_opt.loads > 0; }

void Provide(const std::string& name, std::function<double()> fn) {
    for (auto& [n, f] : providers())
        if (n == name) return void(f = std::move(fn));
    providers().emplace_back(name, std::move(fn));
}

Sample Take() {
    Sample s;
    auto add = [&](const char* n, double v) { s.emplace_back(n, v); };
    add("heap.bytes", heapBytes());
    add("proc.rss", rssBytes());
#if BENTLEY_AGL
    {
        world::World& w = world::Current();
        const world::World::Counts c = w.Count();
        add("world.entities", double(c.entities)), add("world.parts", double(c.parts)), add("world.defs", double(c.defs));
        add("world.geomDefs", double(c.geomDefs)), add("world.freeInstances", double(c.freeInstances));
        add("world.freeEmitters", double(c.freeEmitters)), add("world.freeLights", double(c.freeLights));
        add("world.clones", double(c.clones)), add("world.placedTemplates", double(c.placedTemplates));
        add("world.spawnNames", double(c.spawnNames));
        size_t instances = 0, emitters = 0, particles = 0, lights = 0, bones = 0, names = 0;
        if (const agl::Level* L = w.Render()) {
            instances = L->instances.size(), emitters = L->emitters.size(), lights = L->lights.size(), bones = L->bones.size();
            names = L->textureByName.size();
            for (const agl::EmitterState& e : L->emitters) particles += e.particles.size();
        }
        add("level.instances", double(instances)), add("level.emitters", double(emitters)), add("level.particles", double(particles));
        add("level.lights", double(lights)), add("level.bones", double(bones)), add("level.textureNames", double(names));
        const agl::GpuObjects g = agl::GpuMemory();
        add("gpu.textures", double(g.textures)), add("gpu.textureBytes", double(g.textureBytes));
        add("gpu.buffers", double(g.buffers)), add("gpu.bufferBytes", double(g.bufferBytes));
        add("gpu.vertexArrays", double(g.vertexArrays)), add("gpu.framebuffers", double(g.framebuffers));
        add("gpu.queued", double(g.queuedTriangleSets));
        // (the Vulkan layer's own: its heaps' blocks and what is in use in them, the upload rings, the deleted objects
        // waiting for their frame)
        CaneVk::MemStats vk{};
#if CANE_VULKAN
        if (agl::IsVulkan()) vk = CaneVk::MemoryStats();
#endif
        add("vk.blockBytes", double(vk.blockBytes)), add("vk.usedBytes", double(vk.usedBytes)), add("vk.ringBytes", double(vk.ringBytes));
        add("vk.garbage", double(vk.garbage));
        size_t geoms = 0, clones = 0;
        world::Hud3D_Count(&geoms, &clones);
        add("hud.geoms", double(geoms)), add("hud.clones", double(clones));
    }
#endif
    add("hud.huds", double(Hud_All().size()));
    {
        size_t main = 0, started = 0, releasing = 0;
        Director_Counts(&main, &started, &releasing);
        add("dir.main", double(main)), add("dir.started", double(started)), add("dir.releasing", double(releasing));
    }
    {
        const snd::SoundCounts c = snd::SoundMgr_Counts();
        add("snd.live", c.live), add("snd.handlers", c.handlers), add("snd.voices", c.voices), add("snd.streams", c.streams);
        add("snd.defs", c.defs), add("snd.banks", c.banks), add("snd.files", c.files), add("snd.order", c.order);
        add("snd.log", double(c.log)), add("snd.fileBytes", double(c.fileBytes));
    }
    {
        size_t uploaded = 0;
        const size_t textures = gui::Texture_Count(&uploaded);
        add("gui.widgets", double(gui::Gui_WidgetCount())), add("gui.textures", double(textures)), add("gui.texturesUploaded", double(uploaded));
    }
    for (const auto& [n, f] : providers()) s.emplace_back(n, f ? f() : 0.0);
    if (const Inject& in = inject(); in.every > 0 && in.counter != "heap.alloc")
        for (auto& [n, v] : s)
            if (n == in.counter) v += in.n * double(ape::Frame() / in.every);
    return s;
}

bool Frame(GameApp& app, int frame) {
    if (!Enabled()) return true;
    if (const Inject& in = inject(); in.every > 0 && in.counter == "heap.alloc" && frame % in.every == 0 && in.n > 0) {
        char* p = static_cast<char*>(std::malloc(size_t(in.n)));   // (never freed: the test's leak)
        if (p) std::memset(p, frame & 0xff, size_t(in.n));
        static std::vector<char*> keep;
        keep.push_back(p);
    }
    auto take = [&](int side) {
        Taken t;
        t.frame = frame, t.side = side;
        t.values = Take();
        std::string line;
        char buf[64];
        for (const auto& [n, v] : t.values) std::snprintf(buf, sizeof buf, " %s=%.0f", n.c_str(), v), line += buf;
        ape::TraceCall("Leak_Sample", "@%d side %d%s", frame, side, line.c_str());
        std::fprintf(stderr, "leak-check: sample %zu @%d\n", g_samples.size() + 1, frame);
        g_samples.push_back(std::move(t));
#if BENTLEY_AGL
        (g_samples.size() == 1 ? g_kindsFirst : g_kindsLast) = entityKinds();
#endif
    };
    if (g_opt.loads > 0) {
        // stage (loadEvery frames) -> its arcade (loadEvery) -> the stage again ...; a sample just before each leave
        if (frame - g_lastSwitch < g_opt.loadEvery) return true;
        g_lastSwitch = frame;
        if (g_inStage) {
            if (!inMinigame()) return true;   // (the stage is still loading)
            take(0);
            leaveStage(app);
            g_inStage = false;
            ape::Log("leak-check: cycle %d: left %s @%d", g_cycle + 1, stage().c_str(), frame);
        } else {
            take(1);
            if (++g_cycle >= g_opt.loads) return false;
            startStage(app);
            g_inStage = true;
        }
        return true;
    }
    if (frame >= g_opt.warmup && (frame - g_opt.warmup) % std::max(1, g_opt.every) == 0) take(0);
    return frame < g_opt.frames;
}

int Finish() {
    std::vector<std::string> verdicts;
    int bad = 0;
    if (g_samples.size() < 3) {
        verdicts.push_back("too few samples (" + std::to_string(g_samples.size()) + "): no verdict");
        std::fprintf(stderr, "leak-check: %s\n", verdicts.back().c_str());
        writeReport(verdicts);
        return 1;
    }
    // early / late: frames mode the largest of the first / last third; loads mode per side (the stage before each leave,
    // the arcade before each return) the 2nd visit (the caches filled by the first) / the last
    const size_t n = g_samples.size();
    const size_t counters = g_samples.front().values.size();
    for (int side = 0; side < (g_opt.loads > 0 ? 2 : 1); ++side) {
        std::vector<const Taken*> t;
        for (const Taken& x : g_samples)
            if (x.side == side) t.push_back(&x);
        if (t.size() < 2) continue;
        const size_t m = t.size();
        // frames: the first two thirds against the last third, on the peaks AND on the floors. Peaks: the largest of
        // the first two thirds vs the largest of the last (the pools a stage fills, bone palettes, emitter slots, reach
        // their peak some time in; a leak keeps growing after it). Floors: the smallest of the middle third vs the
        // smallest of the last third (a leak lifts the floor too; a peak that comes and goes does not: a HUD shown for
        // a moment (SC A's results: hud.clones 9 -> 29 at one sample), a heap peak once per replayed stage that a
        // sample hit only in the last third (SC A on Vulkan, +40 MB every ~1050 frames)). A steady leak grows both by a
        // third of its total; the run fails when both grew past the limit. (loads: after the 2nd visit vs the last)
        const size_t l0 = m - std::max<size_t>(1, m / 3), mid0 = std::min(l0 - 1, m / 3);
        size_t e0 = 0, e1 = std::max<size_t>(1, l0);
        const bool loads = g_opt.loads > 0;
        if (loads) e0 = m > 2 ? 1 : 0, e1 = e0 + 1;
        for (size_t k = 0; k < counters; ++k) {
            const std::string& name = g_samples.front().values[k].first;
            double early = 0, late = 0, floorEarly = 1e300, floorLate = 1e300;
            if (loads) {
                early = floorEarly = t[e0]->values[k].second;
                late = floorLate = t[m - 1]->values[k].second;
            } else {
                for (size_t i = e0; i < e1; ++i) early = std::max(early, t[i]->values[k].second);
                for (size_t i = l0; i < m; ++i) late = std::max(late, t[i]->values[k].second), floorLate = std::min(floorLate, t[i]->values[k].second);
                for (size_t i = mid0; i < l0; ++i) floorEarly = std::min(floorEarly, t[i]->values[k].second);
            }
            const double limit = limitOf(name, early);
            char buf[320];
            // (the floor's limit from the floor: a periodic peak must not widen it)
            const bool peakGrew = late - early > limit, floorGrew = floorLate - floorEarly > (loads ? limit : limitOf(name, floorEarly));
            const bool grew = peakGrew && floorGrew && !informational(name);
            std::snprintf(buf, sizeof buf, "%s%-24s early %14.0f late %14.0f growth %+14.0f floor %+14.0f limit %12.0f %s",
                          loads ? (side ? "arcade " : "stage  ") : "", name.c_str(), early, late, late - early, floorLate - floorEarly, limit,
                          grew ? "GREW" : informational(name) ? "(info)" : peakGrew ? "ok (a peak, the floor flat)" : "ok");
            verdicts.emplace_back(buf);
            if (grew) ++bad;
        }
    }
    std::fprintf(stderr, "leak-check: %zu samples (frames %d .. %d), %d counter(s) grew\n", n, g_samples.front().frame, g_samples.back().frame, bad);
#if BENTLEY_AGL
    // the entities by definition whose count changed most from the first sample to the last (where a growth comes from)
    {
        std::vector<std::pair<int, std::string>> d;
        for (const auto& [k, v] : g_kindsLast) d.emplace_back(v - (g_kindsFirst.count(k) ? g_kindsFirst[k] : 0), k);
        std::sort(d.begin(), d.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t i = 0; i < d.size() && i < 8 && d[i].first > 0; ++i) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "entities %-40s %+d (first sample -> last)", d[i].second.c_str(), d[i].first);
            verdicts.emplace_back(buf);
        }
    }
#endif
    for (const std::string& v : verdicts) std::fprintf(stderr, "  %s\n", v.c_str());
    writeReport(verdicts);
    return bad ? 1 : 0;
}

}  // namespace leak
}  // namespace game
