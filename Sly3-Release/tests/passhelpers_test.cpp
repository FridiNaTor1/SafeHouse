#include "../passhelpers.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <thread>

int main()
{
    auto& pool = PassHelpers();
    constexpr int parts = PASSHELPERS::kcHelperMax + 1;
    std::array<std::atomic<int>, parts> calls{};
    std::array<std::atomic<int>, 257> visits{};
    std::atomic<bool> bad{false};
    int participating = 0;
    // Alternate short passes (late wakeups) with passes that keep workers busy.
    // An indexed pass still has to execute every part, even after an empty queue.
    for (int pass = 0; pass < 2048; ++pass)
    {
        const size_t count = pass % 2 ? visits.size() : size_t(pass % 9);
        const size_t block = size_t(pass % 13);
        pool.ForBlocks(count, block, [&, pass, count](size_t first, size_t end) {
            if (first >= end || end > count) { bad = true; return; }
            if ((pass + first) % 97 == 0) std::this_thread::yield();
            for (size_t i = first; i < end; ++i)
                if (visits[i].exchange(pass + 1) != 0) bad = true;
        });
        for (size_t i = 0; i < visits.size(); ++i)
            if (visits[i].exchange(0) != (i < count ? pass + 1 : 0)) bad = true;

        pool.Run(parts, [&](int part) {
            if (part < 0 || part >= parts || ++calls[part] != 1) bad = true;
        });
        int seen = 0;
        for (int i = 0; i < parts; ++i)
            if (calls[i].exchange(0)) seen |= 1 << i;
        if (pass == 0)
        {
            participating = seen;
#if SLY2_FASTPATHS && !defined(__SWITCH__)
            if (const char* n = std::getenv("SLY2N_HELPERS"))
                participating = (1 << (1 + std::clamp(std::atoi(n), 0, parts - 1))) - 1;
#endif
        }
        if (!(seen & 1) || seen != participating || (seen & (seen + 1)) || bad.load())
        {
            std::fprintf(stderr, "Incorrect work or unfinished callback at pass %d\n", pass);
            return 1;
        }
    }
    return 0;
}
