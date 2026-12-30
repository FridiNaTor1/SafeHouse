#pragma once

// The frame's helper threads, for the per-frame loops over the whole scene (render.cpp's records, scene.cpp's lighting,
// scenesw.cpp's placement): Run(cpart, fn) calls fn(0) on the caller and fn(1) .. fn(cpart - 1) on the helpers,
// returning when all have; ForBlocks hands out [0, c) in blocks to whichever thread is free. Written for the Switch, on
// every platform since perf-4 (fastpaths.h; SLY2_FASTPATHS 0: everything on the calling thread). The helpers live as
// long as the process, in an object that is never destroyed (libnx has no thread detach, and a joinable thread's
// destructor terminates). Every user writes only its own block's results, so the results are the same whatever the
// number of helpers (SLY2N_HELPERS=0: none, everything on the calling thread).

#include "fastpaths.h"
#include "../platform/cpu_cores.h"
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#ifdef __SWITCH__
#include "../platform/switch/runtime.h"   // (AtGameEnd)
#endif
#if SLY2_FASTPATHS
#include <chrono>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#endif
#endif

class PASSHELPERS
{
public:
    static constexpr int kcHelperMax = 6;
    void Run(int cpart, const std::function<void(int)>& fn)
    {
        Dispatch(cpart, fn, false);
    }
    // fnBlock(begin, end) over [0, c) in blocks of cblock, on every thread there is
    void ForBlocks(size_t c, size_t cblock, const std::function<void(size_t, size_t)>& fnBlock)
    {
        if (c == 0) return;
        cblock = std::max<size_t>(cblock, 1);
        const size_t cblocks = (c + cblock - 1) / cblock;
        std::atomic<size_t> iNext{0};
        const std::function<void(int)> work = [&](int) {
            for (size_t ib; (ib = iNext.fetch_add(1, std::memory_order_relaxed)) < cblocks;)
                fnBlock(ib * cblock, std::min(c, (ib + 1) * cblock));
        };
        Dispatch(int(std::min<size_t>(cblocks, size_t(kcHelperMax) + 1)), work, true);
    }

private:
    void Dispatch(int cpart, const std::function<void(int)>& fn, bool sharedBlocks)
    {
#if SLY2_FASTPATHS
        if (!m_fStarted) Start();
        cpart = std::min(cpart, m_chelper + 1);
        if (cpart > 1)
        {
            RunShared(cpart, fn, sharedBlocks);
            return;
        }
#else
        (void)cpart;
        (void)sharedBlocks;
#endif
        fn(0);
    }

#if SLY2_FASTPATHS
    // Both words carry the same generation. In m_sectionSpin the low byte describes
    // the work. In m_workers it counts participating helpers and closes admission.
    static constexpr uint64_t kGenerationMask = ~uint64_t(0xff);
    static constexpr uint64_t kSharedBlocks = 0x80;
    static constexpr uint64_t kClosed = 0x80;
    static_assert(kcHelperMax + 1 < kSharedBlocks);

    bool TryJoin(uint64_t generation)
    {
        uint64_t state = m_workers.load(std::memory_order_relaxed);
        while ((state & (kGenerationMask | kClosed)) == generation)
            if (m_workers.compare_exchange_weak(state, state + 1, std::memory_order_acq_rel))
                return true;
        return false;
    }

    // The helpers and the caller spin a while before they sleep: the frame's sections are mostly a fraction of a
    // millisecond apart, and a wake-up from the condition variable costs tens of microseconds.
    void RunShared(int cpart, const std::function<void(int)>& fn, bool sharedBlocks)
    {
        const uint64_t generation = (m_sectionSpin.load(std::memory_order_relaxed) & kGenerationMask) + 0x100;
        m_pfn = &fn;
        // Run needs every assigned part. ForBlocks lets the caller drain the queue
        // without waiting for a sleeping worker that has yet to take any work.
        m_workers.store(generation | (sharedBlocks ? 0 : kClosed | uint64_t(cpart - 1)), std::memory_order_relaxed);
        bool fNotify;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_sectionSpin.store(generation | (sharedBlocks ? kSharedBlocks : 0) | uint64_t(cpart), std::memory_order_release);
            fNotify = m_csleeping > 0;
        }
        if (fNotify) m_cvWork.notify_all();
        fn(0);
        // The last block has been claimed. Close before checking for outstanding
        // workers so a late wakeup cannot access a callback after its return.
        if (sharedBlocks) m_workers.fetch_or(kClosed, std::memory_order_acq_rel);
        const auto done = [&] { return m_workers.load(std::memory_order_acquire) == (generation | kClosed); };
        if (done()) { m_pfn = nullptr; return; }
        const auto tSpinEnd = std::chrono::steady_clock::now() + Spin();
        for (unsigned n = 1; !done(); ++n)
        {
            CpuRelax();
            if (n % kcSpinClock == 0 && std::chrono::steady_clock::now() >= tSpinEnd) break;
        }
        if (!done())
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_fWaiting = true;
            m_cvDone.wait(lock, done);
            m_fWaiting = false;
        }
        m_pfn = nullptr;
    }
    void Start()
    {
        m_fStarted = true;
        // (the Switch: two helpers, the runtime starts threads on cores 1 and 2, the game thread keeps core 0. Elsewhere
        // two fewer than the fast cores the process may run on (cpu_cores.h: no little cores, no SMT siblings), at most
        // six: the game thread and the GPU driver's / Vulkan layer's thread keep theirs (on two CPUs the helpers
        // measured slower: they and the driver take turns). SLY2N_HELPERS=0..6 sets the count, 0: everything on the
        // calling thread)
        int chelper = 2;
        int ccore = 0;
#ifndef __SWITCH__
        ccore = cane::CFastCores();
        if (ccore <= 0) ccore = int(std::thread::hardware_concurrency());
        if (ccore > 0) chelper = std::clamp(ccore - 2, 0, kcHelperMax);
        if (const char* psz = std::getenv("SLY2N_HELPERS")) chelper = std::clamp(std::atoi(psz), 0, kcHelperMax);
#endif
        m_athread.reserve(size_t(std::max(chelper, 0)));
        for (int i = 0; i < chelper; ++i)
        {
            try { m_athread.emplace_back([this, i] { Helper(i + 1); }); }
            catch (const std::exception&) { break; }
            m_chelper = i + 1;
        }
        std::printf("pass helpers: %d (fast cores %d)\n", m_chelper, ccore);
#ifdef __SWITCH__
        CaneSwitch::AtGameEnd([this] { Stop(); });
#endif
    }
#ifdef __SWITCH__
    void Stop()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_fStop.store(true, std::memory_order_relaxed);
            m_sectionSpin.store(((m_sectionSpin.load(std::memory_order_relaxed) >> 8) + 1) << 8, std::memory_order_release);
        }
        m_cvWork.notify_all();
        for (std::thread& t : m_athread) t.join();
        m_athread.clear();
        m_chelper = 0;   // (sections run on the caller's thread from here)
    }
#endif
    void Helper(int ipart)
    {
        uint64_t genSeen = 0;
        for (;;)
        {
            // the next section: watched a while (yielding to the core's other threads of its priority), then slept for
            uint64_t section = m_sectionSpin.load(std::memory_order_acquire);
            if (section == genSeen)
            {
                const auto tSpinEnd = std::chrono::steady_clock::now() + Spin();
                for (unsigned n = 1; (section = m_sectionSpin.load(std::memory_order_acquire)) == genSeen; ++n)
                {
                    CpuRelax();
                    if (n % kcSpinClock == 0)
                    {
                        if (std::chrono::steady_clock::now() >= tSpinEnd) break;
                        std::this_thread::yield();
                    }
                }
            }
            if (section == genSeen)
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                ++m_csleeping;
                m_cvWork.wait(lock, [&] { return m_sectionSpin.load(std::memory_order_acquire) != genSeen; });
                --m_csleeping;
                section = m_sectionSpin.load(std::memory_order_acquire);
            }
            genSeen = section;
#ifdef __SWITCH__
            if (m_fStop.load(std::memory_order_relaxed)) return;
#endif
            // (the part count comes with the section's number: a helper left out of a section never reads the caller's
            // other fields, which the next section may be rewriting; one taking part holds the caller until it is done)
            const int cpart = int(section & (kSharedBlocks - 1));
            if (ipart >= cpart) continue;
            const uint64_t generation = section & kGenerationMask;
            if ((section & kSharedBlocks) && !TryJoin(generation)) continue;
            (*m_pfn)(ipart);
            if (m_workers.fetch_sub(1, std::memory_order_acq_rel) == (generation | kClosed | 1))
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_fWaiting) m_cvDone.notify_one();
            }
        }
    }
    std::vector<std::thread> m_athread;
    std::mutex m_mutex;
    std::condition_variable m_cvWork, m_cvDone;
    const std::function<void(int)>* m_pfn = nullptr;
    int m_chelper = 0;
    bool m_fStarted = false;
    // (the hand-off: the section (its number << 8 | its part count) and its finished parts as atomics; the sleepers
    // counted and the caller's wait flagged under m_mutex, so a notify is only sent to a thread that sleeps)
    // (vkalpha) the spin: a pause instruction per poll of the atomic (the core's sibling and the power draw), the clock
    // read and the helpers' yield every kcSpinClock polls, not each (they were ~39 % of a desktop profile's samples).
    // How long: kSpinDefault, per platform (battery devices may want less: measured on the device first, so the same
    // everywhere for now); SLY2N_HELPERSPIN=us sets it (0: sleep at once).
#if defined(__SWITCH__)
    // (waking a sleeping helper is slow there)
    static constexpr int kSpinDefault = 600;
#else
    static constexpr int kSpinDefault = 200;
#endif
    static constexpr unsigned kcSpinClock = 32;
    static std::chrono::microseconds Spin()
    {
        static const std::chrono::microseconds s_spin{[] {
            const char* psz = std::getenv("SLY2N_HELPERSPIN");
            return psz ? std::max(std::atoi(psz), 0) : kSpinDefault;
        }()};
        return s_spin;
    }
    static void CpuRelax()
    {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        _mm_pause();
#elif defined(__aarch64__) || defined(__arm__)
        __asm__ __volatile__("yield");
#endif
    }
    std::atomic<uint64_t> m_sectionSpin{0};
    std::atomic<uint64_t> m_workers{0};
#ifdef __SWITCH__
    std::atomic<bool> m_fStop{false};
#endif
    int m_csleeping = 0;
    bool m_fWaiting = false;
#endif
};

inline PASSHELPERS& PassHelpers()
{
    static PASSHELPERS* s_p = new PASSHELPERS;
    return *s_p;
}
