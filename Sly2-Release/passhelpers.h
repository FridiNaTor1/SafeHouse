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
#include "vr.h"   // (vr::NoteThread)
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
#ifdef __WIIU__
#include <coreinit/core.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#endif
#endif

class PASSHELPERS
{
public:
    static constexpr int kcHelperMax = 6;
    void Run(int cpart, const std::function<void(int)>& fn)
    {
#if SLY2_FASTPATHS
#ifdef __WIIU__
        // (the game's step on its own thread: alone, the helpers are the drawing's)
        if (CaneWiiU::OnStepThread())
        {
            fn(0);
            return;
        }
#endif
        if (!m_fStarted) Start();
        cpart = std::min(cpart, m_chelper + 1);
        if (cpart > 1)
        {
            RunShared(cpart, fn);
            return;
        }
#else
        (void)cpart;
#endif
        fn(0);
    }
    // fnBlock(begin, end) over [0, c) in blocks of cblock, on every thread there is
    void ForBlocks(size_t c, size_t cblock, const std::function<void(size_t, size_t)>& fnBlock)
    {
        if (c == 0) return;
        cblock = std::max<size_t>(cblock, 1);
        const size_t cblocks = (c + cblock - 1) / cblock;
        std::atomic<size_t> iNext{0};
#ifdef __WIIU__
        const bool fBeside = FBeside();   // (the work beside the drawing: the drawing's own sections go first)
#endif
        const std::function<void(int)> work = [&]([[maybe_unused]] int ipart) {
#ifdef __WIIU__
            uint32_t cdone = 0;
#endif
            for (size_t ib; (ib = iNext.fetch_add(1, std::memory_order_relaxed)) < cblocks;)
            {
                fnBlock(ib * cblock, std::min(c, (ib + 1) * cblock));
#ifdef __WIIU__
                ++cdone;
                if (fBeside && ipart)
                {
                    FJoin(m_gate, ipart, m_agenSeen[ipart]);
                    FJoin(m_gateLate, ipart, m_agenSeenLate[ipart]);
                }
#endif
            }
#ifdef __WIIU__
            CaneWiiU::g_acHelperBlocks[ipart & 3] = CaneWiiU::g_acHelperBlocks[ipart & 3] + cdone;   // (logged by gl_gx2.cpp Present)
#endif
        };
        Run(int(std::min<size_t>(cblocks, size_t(kcHelperMax) + 1)), work);
    }

#ifdef __WIIU__
    // Items the game thread needs later in the frame (FinishLate, which helps with what is left): the helpers take them
    // between the drawing's sections, helper 2 once the step is done. fnItem writes only its own item's results.
    void StartLate(size_t c, std::function<void(size_t)> fnItem)
    {
        FinishLate();
        if (!m_fStarted) Start();
        m_fnLateItem = std::move(fnItem);
        m_cLate = c;
        m_iLate.store(0, std::memory_order_relaxed);
        if (!m_fnLate)
            m_fnLate = [this](int ipart) {
                for (size_t i; (i = m_iLate.fetch_add(1, std::memory_order_relaxed)) < m_cLate;)
                {
                    m_fnLateItem(i);
                    if (ipart) FJoin(m_gate, ipart, m_agenSeen[ipart]);
                }
            };
        m_gateLate.pfn = &m_fnLate;
        m_gateLate.word.store(((m_gateLate.word.load(std::memory_order_relaxed) >> 8) + 1) << 8 | GATE_OPEN, std::memory_order_release);
        m_fLate = true;
    }
    void FinishLate()
    {
        if (!m_fLate) return;
        m_fLate = false;
        m_fnLate(0);
        m_gateLate.word.fetch_and(~GATE_OPEN, std::memory_order_acq_rel);
        while (m_gateLate.word.load(std::memory_order_acquire) & GATE_JOINED) {}
    }
    // Work of its own beside the drawing, on helper 1 (its ForBlocks shared with whoever is free; the drawing's
    // sections go before it): started by the game thread, which must finish it (helping) before what it reads changes.
    void StartBeside(std::function<void()> fn)
    {
        FinishBeside();
        if (!m_fStarted) Start();
        if (m_chelper < 1) { fn(); return; }
        m_fnBeside = std::move(fn);
        m_beside.store(1, std::memory_order_release);
    }
    void FinishBeside()
    {
        if (!m_beside.load(std::memory_order_relaxed)) return;
        while (m_beside.load(std::memory_order_acquire) != 3) FJoin(m_gateBeside, 0, m_genBesideCaller);
        m_beside.store(0, std::memory_order_relaxed);
    }
#endif

#if SLY2_FASTPATHS
private:
#ifdef __WIIU__
    // A section: its number << 8 | open | how many helpers are in it
    static constexpr uint32_t GATE_OPEN = 0x80, GATE_JOINED = 0x0F;
    struct GATE { alignas(32) std::atomic<uint32_t> word{0}; const std::function<void(int)>* pfn = nullptr; };
    static bool FJoin(GATE& gate, int ipart, uint32_t& genSeen)
    {
        uint32_t w = gate.word.load(std::memory_order_acquire);
        for (;;)
        {
            if (w >> 8 == genSeen) return false;
            if (!(w & GATE_OPEN)) { genSeen = w >> 8; return false; }
            if (ipart == 2 && CaneWiiU::g_fStepRunning) return false;   // (the step would hold it, and the caller, up)
            if (gate.word.compare_exchange_weak(w, w + 1, std::memory_order_acq_rel, std::memory_order_acquire)) break;
        }
        genSeen = w >> 8;
        (*gate.pfn)(ipart);
        gate.word.fetch_sub(1, std::memory_order_acq_rel);
        return true;
    }
    bool FBeside() const { return m_threadBeside && m_threadBeside == OSGetCurrentThread(); }
    void HelperWiiU(int ipart)
    {
        uint32_t genBeside = 0;
        uint64_t tIdle = OSGetSystemTime();
        for (unsigned n = 1;; ++n)
        {
            bool f = FJoin(m_gate, ipart, m_agenSeen[ipart]);
            if (!f) f = FJoin(m_gateLate, ipart, m_agenSeenLate[ipart]);
            if (!f && ipart == 1 && m_beside.load(std::memory_order_acquire) == 1)
            {
                m_beside.store(2, std::memory_order_relaxed);
                m_threadBeside = OSGetCurrentThread();
                m_fnBeside();
                m_threadBeside = nullptr;
                m_beside.store(3, std::memory_order_release);
                f = true;
            }
            if (!f && ipart != 1) f = FJoin(m_gateBeside, ipart, genBeside);
            if (f) { tIdle = OSGetSystemTime(); continue; }
            // (watched a while, then polled every 50 us: the system's threads on the core get their time)
            if (n % kcSpinClock == 0 && uint64_t(OSGetSystemTime()) - tIdle > uint64_t(OSMicrosecondsToTicks(200)))
                OSSleepTicks(OSMicrosecondsToTicks(50));
        }
    }
    GATE m_gate, m_gateBeside, m_gateLate;
    uint32_t m_agenSeenLate[kcHelperMax + 1] = {};
    std::function<void(size_t)> m_fnLateItem;
    std::function<void(int)> m_fnLate;
    std::atomic<size_t> m_iLate{0};
    size_t m_cLate = 0;
    bool m_fLate = false;   // (the game thread's)
    uint32_t m_agenSeen[kcHelperMax + 1] = {};   // (the drawing's sections each helper has seen)
    uint32_t m_genBesideCaller = 0;
    std::atomic<int> m_beside{0};   // 1 to do, 2 at work, 3 done
    OSThread* volatile m_threadBeside = nullptr;
    std::function<void()> m_fnBeside;
#endif
    // The helpers and the caller spin a while before they sleep: the frame's sections are mostly a fraction of a
    // millisecond apart, and a wake-up from the condition variable costs tens of microseconds.
    void RunShared(int cpart, const std::function<void(int)>& fn)
    {
#ifdef __WIIU__
        // (the Wii U: no mutex or condition variable. With them the game thread hung in pthread_mutex_lock here (Cemu).
        // The helpers poll for an open section and join it; the caller closes it when nothing is left to hand out and
        // waits only for those that joined, not for one still asleep or whose core the game's step has)
        (void)cpart;
        const bool fBeside = FBeside();
        GATE& gate = fBeside ? m_gateBeside : m_gate;
        gate.pfn = &fn;
        gate.word.store(((gate.word.load(std::memory_order_relaxed) >> 8) + 1) << 8 | GATE_OPEN, std::memory_order_release);
        fn(fBeside ? 1 : 0);
        gate.word.fetch_and(~GATE_OPEN, std::memory_order_acq_rel);
        while (gate.word.load(std::memory_order_acquire) & GATE_JOINED) {}
        return;
#endif
        m_pfn = &fn;
        m_cdoneSpin.store(0, std::memory_order_relaxed);
        bool fNotify;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_sectionSpin.store(((m_sectionSpin.load(std::memory_order_relaxed) >> 8) + 1) << 8 | SECTION(cpart),
                                std::memory_order_release);
            fNotify = m_csleeping > 0;
        }
        if (fNotify) m_cvWork.notify_all();
        fn(0);
        const int cwait = cpart - 1;
        const auto tSpinEnd = std::chrono::steady_clock::now() + Spin();
        for (unsigned n = 1; m_cdoneSpin.load(std::memory_order_acquire) != cwait; ++n)
        {
            CpuRelax();
            if (n % kcSpinClock == 0 && std::chrono::steady_clock::now() >= tSpinEnd) break;
        }
        if (m_cdoneSpin.load(std::memory_order_acquire) != cwait)
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_fWaiting = true;
            m_cvDone.wait(lock, [&] { return m_cdoneSpin.load(std::memory_order_acquire) == cwait; });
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
#ifdef __WIIU__
        // (the Wii U: two, each pinned to a core of its own (0 and 2; the game thread has core 1). Cafe OS does not
        // share a core's time between threads of one priority: unpinned, a helper spinning on the game thread's core
        // deadlocked it. The audio mixer on core 2 has a higher priority and sleeps between its buffers)
        chelper = 2;
#endif
        if (const char* psz = std::getenv("SLY2N_HELPERS")) chelper = std::clamp(std::atoi(psz), 0, kcHelperMax);
#endif
        m_athread.reserve(size_t(std::max(chelper, 0)));
        for (int i = 0; i < chelper; ++i)
        {
#ifdef __WIIU__
            CaneWiiU::NextThreadOnCore(i == 0 ? 0 : 2);
#endif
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
        vr::NoteThread(vr::VRTHREAD_Worker);   // (the Quest: on the big cores with the game thread, vr.h)
#ifdef __WIIU__
        OSSetThreadAffinity(OSGetCurrentThread(), ipart == 1 ? OS_THREAD_ATTRIB_AFFINITY_CPU0 : OS_THREAD_ATTRIB_AFFINITY_CPU2);
        OSSetThreadPriority(OSGetCurrentThread(), 15);   // (over the ftpiiu plugin's thread on core 2 (16): the drawing waits for a helper that has begun)
        OSSetThreadName(OSGetCurrentThread(), ipart == 1 ? "Sly 2 helper 1" : "Sly 2 helper 2");
        std::printf("pass helper %d on core %d\n", ipart, int(OSGetCoreId()));
        HelperWiiU(ipart);
#endif
        SECTION genSeen = 0;
        for (;;)
        {
            // the next section: watched a while (yielding to the core's other threads of its priority), then slept for
            SECTION section = m_sectionSpin.load(std::memory_order_acquire);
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
#ifdef __WIIU__
            // (then polled every 50 us: a core of its own, but the system's threads on it get their time)
            while (section == genSeen)
            {
                OSSleepTicks(OSMicrosecondsToTicks(50));
                section = m_sectionSpin.load(std::memory_order_acquire);
            }
#endif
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
            const int cpart = int(section & 0xFF);
            if (ipart >= cpart) continue;
            (*m_pfn)(ipart);
            const bool fLast = m_cdoneSpin.fetch_add(1, std::memory_order_acq_rel) + 1 == cpart - 1;
#ifdef __WIIU__
            (void)fLast;   // (the caller spins on the count)
#else
            if (fLast)
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_fWaiting) m_cvDone.notify_one();
            }
#endif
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
    // (32 bits on the Wii U: its 64-bit atomics take a lock shared by all cores (atomic64.c), and the helpers poll this)
#ifdef __WIIU__
    using SECTION = uint32_t;
#else
    using SECTION = uint64_t;
#endif
    std::atomic<SECTION> m_sectionSpin{0};
    std::atomic<int> m_cdoneSpin{0};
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
