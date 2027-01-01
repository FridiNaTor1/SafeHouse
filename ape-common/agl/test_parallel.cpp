// The render layer's helper threads (agl_parallel.h) under many short jobs of different sizes, one right after the
// other: every chunk runs exactly once, on its own range, and no helper that wakes late touches the next job's work.
// The ctest agl-parallel. Argument: the seconds to run (3).
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

#include "agl_parallel.h"

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 3.0;
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    std::atomic<long> failures{0}, jobs{0};
    auto user = [&](unsigned seed) {
        std::vector<std::atomic<int>> hits(64);
        while (std::chrono::steady_clock::now() < end)
            for (int k = 0; k < 500; ++k) {
                seed = seed * 1664525u + 1013904223u;
                const size_t n = 1 + (seed >> 16) % 64, minChunk = 1 + (seed >> 8) % 8;
                for (auto& h : hits) h.store(0, std::memory_order_relaxed);
                const int chunks = agl::ParallelChunks(n, minChunk);
                {
                    // (its own allocation each time: a call after the return reads freed memory)
                    auto count = std::make_unique<std::atomic<int>>(0);
                    agl::ParallelFor(n, minChunk, [&, p = count.get()](int c, size_t b, size_t e) {
                        if (c < 0 || c >= chunks || e > n) ++failures;
                        else
                            for (size_t i = b; i < e; ++i) hits[i].fetch_add(1, std::memory_order_relaxed);
                        p->fetch_add(1);
                    });
                    if (count->load() != chunks) ++failures;
                }
                for (size_t i = 0; i < hits.size(); ++i)
                    if (hits[i].load(std::memory_order_relaxed) != (i < n ? 1 : 0)) ++failures;
                ++jobs;
            }
    };
    user(1);
    std::printf("one caller: %ld jobs, %ld failures\n", jobs.load(), failures.load());
    return failures.load() ? 1 : 0;
}
