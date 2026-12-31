// The render layer's helper threads: see agl_parallel.h.
#include "agl_parallel.h"

#include "agl_jobs.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

namespace agl {
namespace {
#if defined(CANE_DEKO3D)
// (the game's thread and the pool's two on the spare cores: agl_jobs.h)
int threadCount() { return 3; }
#else
// the threads in all, the calling one included: the hardware's threads less one for the Vulkan layer's recording thread
// and one for the rest of the system, at most 4 (the frame's parallel parts are 0.1-1 ms: more threads wake for
// little); BENTLEY_AGL_THREADS overrides
int threadCount() {
    static const int n = [] {
        if (const char* e = std::getenv("BENTLEY_AGL_THREADS"); e && *e) return std::clamp(std::atoi(e), 1, 16);
        const int hw = int(std::thread::hardware_concurrency());
        return std::clamp(hw - 2, 1, 4);
    }();
    return n;
}

class Pool {
public:
    explicit Pool(int helpers) {
        for (int i = 0; i < helpers; ++i) m_threads.emplace_back([this] { loop(); });
    }
    ~Pool() {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_all();
        for (std::thread& t : m_threads) t.join();
    }
    void run(int chunks, size_t n, const std::function<void(int, size_t, size_t)>& fn) {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_fn = &fn;
            m_n = n;
            m_chunks = chunks;
            m_next.store(0);
            m_left.store(chunks);
            ++m_generation;
        }
        m_wake.notify_all();
        work();   // (the calling thread takes chunks too)
        // The job ends when its chunks are done and no helper is still in work(): one that woke late must not take the
        // next job's chunks with this job's state, nor call fn after the return (it did: a crash).
        for (;;) {
            // (the last chunks: short, so a spin with yields rather than a sleep)
            while (m_left.load(std::memory_order_acquire) > 0 || m_active.load(std::memory_order_acquire) > 0) std::this_thread::yield();
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_active.load(std::memory_order_acquire) > 0) continue;   // (one joined since: it finds no chunk left)
            m_fn = nullptr;
            return;
        }
    }

private:
    void work() {
        for (;;) {
            const int c = m_next.fetch_add(1);
            if (c >= m_chunks) return;
            const size_t b = size_t(c) * m_n / size_t(m_chunks), e = size_t(c + 1) * m_n / size_t(m_chunks);
            (*m_fn)(c, b, e);
            m_left.fetch_sub(1, std::memory_order_acq_rel);
        }
    }
    void loop() {
        unsigned seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_wake.wait(lock, [&] { return m_stop || (m_generation != seen && m_fn); });
                if (m_stop) return;
                seen = m_generation;
                m_active.fetch_add(1, std::memory_order_acq_rel);   // (joined under the lock: run() waits for it)
            }
            work();
            m_active.fetch_sub(1, std::memory_order_acq_rel);
        }
    }
    std::vector<std::thread> m_threads;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    const std::function<void(int, size_t, size_t)>* m_fn = nullptr;
    size_t m_n = 0;
    int m_chunks = 0;
    std::atomic<int> m_next{0}, m_left{0}, m_active{0};   // m_active: the helpers in work()
    unsigned m_generation = 0;
    bool m_stop = false;
};

Pool* pool() {
    static Pool p(threadCount() - 1);
    return &p;
}
#endif
}  // namespace

int ParallelChunks(size_t n, size_t minChunk) {
    const int threads = threadCount();
    if (threads <= 1 || n == 0) return 1;
    const size_t byItems = std::max<size_t>(1, n / std::max<size_t>(1, minChunk));
    // (twice the threads: a chunk that takes longer than the others is shared out)
    return int(std::min<size_t>(byItems, size_t(threads) * 2));
}

void ParallelFor(size_t n, size_t minChunk, const std::function<void(int, size_t, size_t)>& fn) {
    const int chunks = ParallelChunks(n, minChunk);
    if (chunks <= 1) {
        fn(0, 0, n);
        return;
    }
#if defined(CANE_DEKO3D)
    jobs::Lanes(chunks, [&](int c) { fn(c, size_t(c) * n / size_t(chunks), size_t(c + 1) * n / size_t(chunks)); });
#else
    pool()->run(chunks, n, fn);
#endif
}
}  // namespace agl
