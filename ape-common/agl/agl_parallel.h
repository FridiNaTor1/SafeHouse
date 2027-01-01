// The render layer's helper threads: the frame's CPU-heavy, independent per-item work (the draws' constants, the
// cel outlines' silhouettes, the instances' culling) split into contiguous chunks run at once on a few threads and the
// calling one. The results never depend on how many chunks or threads there are: each chunk writes only its own items
// (or its own list, which the caller joins in chunk order), so the draw lists, constants and vertices are the same bytes
// as the one-threaded loop's. Nothing here calls the graphics API. BENTLEY_AGL_THREADS=N: at most N threads in all
// (1: everything on the calling thread, as before).
#pragma once
#include <cstddef>
#include <functional>

namespace agl {
// the chunks ParallelFor(n, minChunk, ...) cuts [0, n) into (at least 1, each at least minChunk items but the last)
int ParallelChunks(size_t n, size_t minChunk);
// fn(chunk, begin, end) for each chunk of ParallelChunks(n, minChunk), returning when all are done; the chunks are
// [chunk * n / chunks, (chunk + 1) * n / chunks)
void ParallelFor(size_t n, size_t minChunk, const std::function<void(int chunk, size_t begin, size_t end)>& fn);
}  // namespace agl
