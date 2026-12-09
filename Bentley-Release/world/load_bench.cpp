// --bench-load LEVEL OUT (developers): what loading a level for drawing costs (notes/FORMATS.md "Native render data",
// the before / after table): the install read, the scene, the uploads (agl::LastLoadStats), the animation index, the
// time to the GPU having it all (glFinish), the heap and RSS the level keeps and the bytes given to the GPU. Five
// runs (the first reads the packs from disk / the page cache), the best and the median printed. OUT.level.txt:
// agl::DumpLevel of the loaded level (equal between two builds = the same draw input).
#include "agl/bentley_agl.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#if defined(__linux__)
#include <unistd.h>
#endif

#include "ape/apefs.h"
#include "ape/leveldef.h"
#include "agl/headless.h"
#include "agl/agl.h"
#include "agl/agl_internal.h"
#include "../../ape-common/world/anim.h"
#include "glfw_platform.h"
#include "vulkan/vk_game.h"

namespace world {

namespace {
using Clock = std::chrono::steady_clock;
double ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }
size_t heapUsed() {
#if defined(__GLIBC__)
    return mallinfo2().uordblks;
#else
    return 0;
#endif
}
size_t rss() {
#if defined(__linux__)
    long pages = 0, resident = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        if (std::fscanf(f, "%ld %ld", &pages, &resident) != 2) resident = 0;
        std::fclose(f);
    }
    return size_t(resident) * size_t(sysconf(_SC_PAGESIZE));
#else
    return 0;
#endif
}
}  // namespace

int Dev_BenchLoad(const std::string& level, const std::string& out) {
    ape::ApeLevelDef_LoadLevelList("Scripts/Sly4HackPackLevels.xml");
    ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(level));
    if (!def) return std::fprintf(stderr, "no level %s\n", level.c_str()), 2;
    ape::ApeLevelDef_LoadLevelXml(*def);
    if (!cane::initGlfw()) return std::fprintf(stderr, "GLFW could not start\n"), 2;
    agl::WindowOptions wo;
    wo.visible = false;
    GLFWwindow* window = agl::OpenWindow(wo);
    if (!window || !agl::Init()) return std::fprintf(stderr, "no window / renderer\n"), 2;
    ape::Headless_Verify("the bench's window", cane::vkgame::DeviceName());
    std::printf("level %s on %s%s%s\n", level.c_str(), agl::BackendName(), agl::IsVulkan() ? ", " : "", agl::IsVulkan() ? cane::vkgame::DeviceName() : "");

    struct Run {
        double open, read, parse, scene, textures, materials, geometry, place, agl, anim, finish, total, upload, fetch, pack;
        double heap, rss;   // (bytes; signed: a run can give memory back)
    };
    std::vector<Run> runs;
    agl::LoadStats last;
    // BENTLEY_BENCH_RUNS=N: N loads instead of 5 (a leak check: RSS / heap after each, the growth over the runs)
    const int nRuns = [] { const char* e = std::getenv("BENTLEY_BENCH_RUNS"); const int n = e ? std::atoi(e) : 0; return n > 0 ? n : 5; }();
    const size_t rssStart = rss(), heapStart = heapUsed();
    for (int i = 0; i < nRuns; ++i) {
        const size_t heap0 = heapUsed(), rss0 = rss();
        auto t0 = Clock::now();
        ape::ApeLevel lv;
        if (!ape::ApeLevel_Load(*def, lv) || lv.packs.empty()) return std::fprintf(stderr, "level %s did not load\n", level.c_str()), 2;
        auto t1 = Clock::now();
        agl::LoadOptions o;
        o.entityOwned = true;   // as the world loads it
        std::string error;
        std::unique_ptr<agl::Level> L = agl::LoadLevel(lv, o, &error);
        if (!L) return std::fprintf(stderr, "agl::LoadLevel: %s\n", error.c_str()), 2;
        auto t2 = Clock::now();
        AnimLib anims;
        anims.Index(L->cooked);
        auto t3 = Clock::now();
        glFinish();
        auto t4 = Clock::now();
        const agl::LoadStats& s = agl::LastLoadStats();
        last = s;
        runs.push_back({ms(t0, t1), s.readMs, s.parseMs, s.sceneMs, s.texturesMs, s.materialsMs, s.geometryMs, s.placeMs, ms(t1, t2), ms(t2, t3), ms(t3, t4),
                        ms(t0, t4), s.uploadMs, s.fetchMs, s.packMs, double(heapUsed()) - double(heap0), double(rss()) - double(rss0)});
        const Run& r = runs.back();
        std::printf("  run %d: total %.1f ms (open %.1f, agl %.1f = read %.1f + parse %.1f + scene %.1f + textures %.1f + materials %.1f + geometry %.1f + place %.1f; "
                    "anim index %.1f, GPU finish %.1f; GL upload calls %.1f, install reads %.1f, vertex packing %.1f); heap kept %.1f MB, RSS +%.1f MB\n",
                    i, r.total, r.open, r.agl, r.read, r.parse, r.scene, r.textures, r.materials, r.geometry, r.place, r.anim, r.finish, r.upload, r.fetch, r.pack, r.heap / 1048576.0,
                    double(r.rss) / 1048576.0);
        if (i == nRuns - 1 && !out.empty()) {
            agl::DumpLevel(*L, out + ".level.txt");
            std::printf("  wrote %s.level.txt\n", out.c_str());
        }
        // the level released, then a few frames: the renderer frees deleted textures / buffers when the frames that
        // could still use them retire (the Vulkan layer's garbage lists), so without frames nothing would come back
        L.reset();
        for (int f = 0; f < 3; ++f) agl::Present(window);
        glFinish();
        if (nRuns > 5)
            std::printf("    after the release: RSS %.1f MB (start %+.1f), heap %.1f MB (start %+.1f)\n", double(rss()) / 1048576.0,
                        (double(rss()) - double(rssStart)) / 1048576.0, double(heapUsed()) / 1048576.0,
                        (double(heapUsed()) - double(heapStart)) / 1048576.0);
    }
    auto median = [&](double Run::*f) {
        std::vector<double> v;
        for (const Run& r : runs) v.push_back(r.*f);
        std::sort(v.begin(), v.end());
        return v[v.size() / 2];
    };
    auto best = [&](double Run::*f) {
        double b = 1e30;
        for (const Run& r : runs) b = std::min(b, r.*f);
        return b;
    };
    std::printf("median: total %.1f, open %.1f, read %.1f, parse %.1f, scene %.1f, textures %.1f, materials %.1f, geometry %.1f, place %.1f, anim index %.1f, finish %.1f; upload calls %.1f, install reads %.1f, packing %.1f ms\n",
                median(&Run::total), median(&Run::open), median(&Run::read), median(&Run::parse), median(&Run::scene), median(&Run::textures),
                median(&Run::materials), median(&Run::geometry), median(&Run::place), median(&Run::anim), median(&Run::finish), median(&Run::upload), median(&Run::fetch), median(&Run::pack));
    std::printf("best: total %.1f ms\n", best(&Run::total));
    std::printf("memory: heap kept %.1f MB (last run), level bytes %.1f MB; GPU: textures %.1f MB (%d of %d compressed), vertices %.1f MB, indices %.1f MB; "
                "%d prims, %d instances\n",
                runs.back().heap / 1048576.0, last.levelBytes / 1048576.0, last.textureBytes / 1048576.0, last.compressedTextures, last.textures,
                last.vertexBytes / 1048576.0, last.indexBytes / 1048576.0, last.prims, last.instances);
    std::printf("growth over %d loads: RSS %+.1f MB, heap %+.1f MB (each run's level released before the next: what stays is kept or leaked)\n",
                nRuns, (double(rss()) - double(rssStart)) / 1048576.0, (double(heapUsed()) - double(heapStart)) / 1048576.0);
    ape::Headless_Verify("the end of the bench");
    agl::Shutdown();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}

}  // namespace world
