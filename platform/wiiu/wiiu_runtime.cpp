// See wiiu_runtime.h.
#include "wiiu_runtime.h"

#include <coreinit/core.h>
#include <coreinit/atomic.h>
#include <coreinit/exception.h>
#include <coreinit/foreground.h>
#include <coreinit/mutex.h>
#include <coreinit/semaphore.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <gx2/event.h>
#include <coreinit/debug.h>
#include <sysapp/launch.h>
#include <coreinit/alarm.h>
#include <proc_ui/procui.h>
#include <whb/proc.h>
#include <whb/sdcard.h>
#include <whb/log.h>
#include <whb/log_udp.h>
#include <whb/log_cafe.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <pthread.h>
#include <cstdarg>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

int Sly2Main(int argc, char** argv);   // Sly2-Release/main.cpp's main (renamed there for the Wii U)
void snd_StopThreadsForExit();         // (Sly2-Release/snd989.cpp)

extern "C" {   // (aroma_locks.cpp, fsa_direct.cpp)
bool sly2WiiUInstalled();
bool sly2WiiUOpenSaveArea(char* szNote, size_t cch);
bool sly2WiiUSaveDirty();
int sly2WiiUFlushSaves();
void sly2WiiUFsaReport();
void sly2WiiUStartAromaGuard();
OSThread* sly2WiiUStopAromaGuard();
unsigned sly2WiiUFreeLostAromaLocks();
unsigned sly2WiiUAromaLocksFreed(unsigned* holder);
unsigned sly2WiiUCoreAwake(unsigned* before);
}
namespace
{
CaneWiiU::Paths g_paths;
bool g_foreground = true;
bool g_running = true;

void MakeDir(const std::string& path) { mkdir(path.c_str(), 0777); }

// The logs (stdout, stderr): lines go into memory, and a thread of its own on core 0 writes them to the SD card. A written
// line held the game for a millisecond, the 300-frame report for 20 to 25, and recording the files' sizes for 20 to 40 more
// every 10 s. (The sizes are recorded because a crash or a hang left log.txt empty otherwise.)
constexpr uint32_t kLogRing = 128u << 10;
struct LOGRING
{
    FILE* pf = nullptr;
    int fd = -1;
    char* pch = nullptr;
    uint32_t head = 0, tail = 0;   // (bytes ever put in and written)
};
LOGRING g_alog[2];
OSMutex g_logPut, g_logWrite;
bool g_fLogRings = false;
volatile bool g_fLogStop = false, g_fLogStopped = true;

// everything in memory to the card
void DrainLogs()
{
    static char s_ach[8192];
    OSLockMutex(&g_logWrite);
    for (LOGRING& r : g_alog)
        while (r.pch)
        {
            OSLockMutex(&g_logPut);
            const uint32_t c = std::min<uint32_t>(r.head - r.tail, sizeof(s_ach));
            for (uint32_t i = 0; i < c; ++i) s_ach[i] = r.pch[(r.tail + i) % kLogRing];
            r.tail += c;
            OSUnlockMutex(&g_logPut);
            if (!c) break;
            for (uint32_t done = 0; done < c;)
            {
                const ssize_t n = write(r.fd, s_ach + done, c - done);
                if (n <= 0) break;
                done += uint32_t(n);
            }
        }
    OSUnlockMutex(&g_logWrite);
}
int PutLogRing(int iring, const char* pch, int cch)
{
    LOGRING& r = g_alog[iring];
    for (int done = 0; done < cch;)
    {
        OSLockMutex(&g_logPut);
        const uint32_t c = std::min<uint32_t>(uint32_t(cch - done), kLogRing - (r.head - r.tail));
        for (uint32_t i = 0; i < c; ++i) r.pch[(r.head + i) % kLogRing] = pch[done + int(i)];
        r.head += c;
        done += int(c);
        OSUnlockMutex(&g_logPut);
        if (done < cch) DrainLogs();   // (full: written here)
    }
    return cch;
}
_ssize_t PutOut(struct _reent*, void*, const char* pch, size_t cch) { return PutLogRing(0, pch, int(cch)); }
_ssize_t PutNothing(struct _reent*, void*, const char*, size_t cch) { return _ssize_t(cch); }   // (an installed title: no log)
_ssize_t PutErr(struct _reent*, void*, const char* pch, size_t cch) { return PutLogRing(1, pch, int(cch)); }

void SyncLogs(bool fNow = false)
{
    if (g_fLogRings && !fNow) return;   // (the thread's)
    static OSTime s_last = 0;
    const OSTime now = OSGetTime();
    if (!fNow && s_last && now - s_last < OSSecondsToTicks(10)) return;
    s_last = now;
    std::fflush(stdout);
    std::fflush(stderr);
    if (g_fLogRings) DrainLogs();
    fsync(fileno(stdout));
    fsync(fileno(stderr));
}
// A crash (with the log on): the thread that crashed is parked, and the log's thread writes where it was to the log before
// the console's own error screen. (The system wrote no report of its own for the crash of build 194.)
struct CRASH
{
    volatile uint32_t state = 0;   // 1: being filled, 2: to be written, 3: written
    const char* szKind = "";
    uint32_t core = 0, thread = 0, srr0 = 0, lr = 0, dar = 0, dsisr = 0, gpr[32] = {}, aret[24] = {};
} g_crash;
alignas(16) uint8_t g_abCrashStack[16 * 1024];
void CrashPark()
{
    for (int i = 0; i < 400 && g_crash.state != 3; ++i) OSSleepTicks(OSMillisecondsToTicks(10));
    OSFatal("Sly 2 crashed. The place is in log.txt on the SD card.");
    for (;;) OSSleepTicks(OSSecondsToTicks(1));
}
BOOL NoteCrash(const char* szKind, OSContext* c)
{
    if (!OSCompareAndSwapAtomic(&g_crash.state, 0, 1)) return FALSE;
    g_crash.szKind = szKind;
    g_crash.core = OSGetCoreId();
    g_crash.thread = uint32_t(uintptr_t(OSGetCurrentThread()));
    g_crash.srr0 = c->srr0, g_crash.lr = c->lr, g_crash.dar = c->dar, g_crash.dsisr = c->dsisr;
    for (int i = 0; i < 32; ++i) g_crash.gpr[i] = c->gpr[i];
    uint32_t sp = c->gpr[1];
    for (uint32_t& ret : g_crash.aret)
    {
        if (sp < 0x10000000u || sp >= 0x4FFFFFF0u || (sp & 3)) break;
        const uint32_t next = reinterpret_cast<const uint32_t*>(uintptr_t(sp))[0];
        if (next <= sp || next >= 0x4FFFFFF0u || (next & 3)) break;
        ret = reinterpret_cast<const uint32_t*>(uintptr_t(next))[1];
        sp = next;
    }
    __sync_synchronize();
    g_crash.state = 2;
    c->srr0 = uint32_t(uintptr_t(&CrashPark));
    c->gpr[1] = uint32_t(uintptr_t(g_abCrashStack + sizeof(g_abCrashStack) - 32));
    return TRUE;
}
BOOL OnDsi(OSContext* c) { return NoteCrash("bad data address", c); }
BOOL OnIsi(OSContext* c) { return NoteCrash("bad code address", c); }
BOOL OnProgram(OSContext* c) { return NoteCrash("program exception", c); }
BOOL OnAlignment(OSContext* c) { return NoteCrash("alignment", c); }
void WriteCrash()
{
    // (straight to the file: the thread that crashed may hold the log's locks or the heap's)
    static char s_ach[2048];
    int c = std::snprintf(s_ach, sizeof(s_ach), "\nCRASH: %s at %08X (lr %08X), address %08X, dsisr %08X, core %u, thread %08X\ncode of IsCemu %p\nreturns:",
                          g_crash.szKind, unsigned(g_crash.srr0), unsigned(g_crash.lr), unsigned(g_crash.dar), unsigned(g_crash.dsisr), unsigned(g_crash.core),
                          unsigned(g_crash.thread), reinterpret_cast<const void*>(&CaneWiiU::IsCemu));
    for (uint32_t ret : g_crash.aret) if (ret) c += std::snprintf(s_ach + c, sizeof(s_ach) - size_t(c), " %08X", unsigned(ret));
    c += std::snprintf(s_ach + c, sizeof(s_ach) - size_t(c), "\nr0-31:");
    for (uint32_t r : g_crash.gpr) c += std::snprintf(s_ach + c, sizeof(s_ach) - size_t(c), " %08X", unsigned(r));
    c += std::snprintf(s_ach + c, sizeof(s_ach) - size_t(c), "\n");
    write(g_alog[0].fd, s_ach, size_t(c));
    fsync(g_alog[0].fd);
    if (OSTryLockMutex(&g_logWrite))
    {
        if (OSTryLockMutex(&g_logPut)) OSUnlockMutex(&g_logPut), DrainLogs();
        OSUnlockMutex(&g_logWrite);
        fsync(g_alog[0].fd), fsync(g_alog[1].fd);
    }
    g_crash.state = 3;
}
void LogThread()
{
    OSSetThreadPriority(OSGetCurrentThread(), 20);   // (under the sound and the helper there)
    OSSetThreadName(OSGetCurrentThread(), "Sly 2 log");
    for (unsigned i = 0; !g_fLogStop; ++i)
    {
        OSSleepTicks(OSMillisecondsToTicks(100));
        if (g_crash.state == 2) WriteCrash();
        // (not with the foreground away: the system may suspend this thread in the middle of a write)
        if (i % 5 || !g_foreground) continue;
        OSLockMutex(&g_logWrite);
        if (g_foreground)
        {
            DrainLogs();
            if (i % 100 == 0 || i < 600) fsync(g_alog[0].fd), fsync(g_alog[1].fd);
        }
        OSUnlockMutex(&g_logWrite);
    }
    g_fLogStopped = true;
}
// (logsync.txt on the SD card: every line written at once by the thread that has it, for a hang whose last lines matter)
void StartLogRings()
{
    struct stat st{};
    if (stat((g_paths.base + "/logsync.txt").c_str(), &st) == 0) return;
    OSInitMutex(&g_logPut);
    OSInitMutex(&g_logWrite);
    std::fflush(stdout);
    std::fflush(stderr);
    FILE* const apf[2] = {stdout, stderr};
    for (int i = 0; i < 2; ++i)
    {
        g_alog[i].pf = apf[i];
        g_alog[i].fd = fileno(apf[i]);
        g_alog[i].pch = static_cast<char*>(std::malloc(kLogRing));
        if (g_alog[i].fd < 0 || !g_alog[i].pch) return;
    }
    stdout->_write = PutOut;
    stderr->_write = PutErr;
    g_fLogRings = true;
    g_fLogStopped = false;
    CaneWiiU::NextThreadOnCore(0);
    std::thread(LogThread).detach();
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_DSI, OnDsi);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_ISI, OnIsi);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_PROGRAM, OnProgram);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_ALIGNMENT, OnAlignment);
}
// the log's thread out of the way before the foreground goes: a write it is in finished (half a second at most)
void RestLogThread()
{
    for (int i = 0; g_fLogRings && i < 250; ++i)
    {
        if (OSTryLockMutex(&g_logWrite)) { OSUnlockMutex(&g_logWrite); return; }
        OSSleepTicks(OSMillisecondsToTicks(2));
    }
}

// The hang watch: every 10 s the game thread is stopped for a moment and its PC, LR and the return addresses on its
// stack (the back chain) go to the log, to be looked up in wiiu/out/sly2.map. On with base/watch.txt.
OSThread* g_gameThread = nullptr;
std::thread g_watch;
std::atomic<bool> g_watchStop{false};

void WatchThread()
{
    unsigned tick = 0;
    while (!g_watchStop.load())
    {
        for (int i = 0; i < 100 && !g_watchStop.load(); ++i) OSSleepTicks(OSMillisecondsToTicks(100));
        if (g_watchStop.load() || !g_gameThread) break;
        ++tick;
        OSSuspendThread(g_gameThread);
        // (the suspend takes effect at the thread's next switch: wait for it, briefly)
        for (int i = 0; i < 50 && !OSIsThreadSuspended(g_gameThread); ++i) OSSleepTicks(OSMillisecondsToTicks(1));
        const OSContext& c = g_gameThread->context;
        char line[1024];
        int n = std::snprintf(line, sizeof(line), "watch %u: pc %08X lr %08X sp %08X r3 %08X r4 %08X r5 %08X stack", tick, unsigned(c.srr0),
                              unsigned(c.lr), unsigned(c.gpr[1]), unsigned(c.gpr[3]), unsigned(c.gpr[4]), unsigned(c.gpr[5]));
        uint32_t sp = c.gpr[1];
        for (int depth = 0; depth < 24 && sp >= 0x01000000u && sp < 0xF0000000u && (sp & 3) == 0; ++depth)
        {
            const uint32_t* frame = reinterpret_cast<const uint32_t*>(uintptr_t(sp));
            const uint32_t next = frame[0];
            if (next <= sp) break;
            const uint32_t ret = reinterpret_cast<const uint32_t*>(uintptr_t(next))[1];
            n += std::snprintf(line + n, sizeof(line) - size_t(n), " %08X", unsigned(ret));
            sp = next;
            if (n >= int(sizeof(line)) - 12) break;
        }
        OSResumeThread(g_gameThread);
        CaneWiiU::Log("%s", line);
        SyncLogs(true);
    }
}

// The profiler (base/profile.txt): a periodic alarm on the game thread's core interrupts it 1000 times a second and
// notes where it is (PC, LR and five return addresses from its stack) in a ring of 30 s. MainLoop writes the ring to
// base/profile.bin at the HOME menu's exit; the addresses are looked up in wiiu/out/sly2.elf.
constexpr uint32_t kProfileWords = 16;     // pc, lr, 13 returns, flags (1: the game thread; 2: it waits, its saved context)
constexpr uint32_t kProfileSamples = 30000;
uint32_t* g_profile = nullptr;
volatile uint32_t g_profileCount = 0;      // samples taken (the ring index is this modulo kProfileSamples)
OSAlarm g_profileAlarm;
OSTime g_profileLastDump = 0;

void ProfileAlarm(OSAlarm*, OSContext* c)
{
    // (every 1037 us: at 1000 the samples fell in step with the sound system's 3 ms interrupt, which then looked like a
    // third of the core)
    CaneWiiU::GpuTick();
    if (OSGetCoreId() != 1) return;   // (now and then it fires on another core: not this core's thread then)
    uint32_t* s = g_profile + size_t(g_profileCount % kProfileSamples) * kProfileWords;
    const bool fGame = g_gameThread && c == &g_gameThread->context;
    s[0] = c->srr0;
    s[1] = c->lr;
    uint32_t sp = c->gpr[1];
    const uint32_t lo = fGame ? uint32_t(uintptr_t(g_gameThread->stackEnd)) : 0;
    const uint32_t hi = fGame ? uint32_t(uintptr_t(g_gameThread->stackStart)) : 0;
    for (int i = 0; i < 13; ++i)
    {
        uint32_t ret = 0;
        if (fGame && sp >= lo && sp + 8 <= hi && (sp & 3) == 0)
        {
            const uint32_t next = reinterpret_cast<const uint32_t*>(uintptr_t(sp))[0];
            if (next > sp && next + 8 <= hi && (next & 3) == 0)
            {
                ret = reinterpret_cast<const uint32_t*>(uintptr_t(next))[1];
                sp = next;
            }
            else sp = 0;
        }
        s[2 + i] = ret;
    }
    s[15] = fGame ? 1u : 0u;
    if (!fGame && g_gameThread)
    {
        // (the game thread is not running: where it waits, from its saved context; flags 2)
        const OSContext& gc = g_gameThread->context;
        s[0] = gc.srr0;
        s[1] = gc.lr;
        uint32_t gsp = gc.gpr[1];
        const uint32_t glo = uint32_t(uintptr_t(g_gameThread->stackEnd)), ghi = uint32_t(uintptr_t(g_gameThread->stackStart));
        for (int i = 0; i < 13; ++i)
        {
            uint32_t ret = 0;
            if (gsp >= glo && gsp + 8 <= ghi && (gsp & 3) == 0)
            {
                const uint32_t next = reinterpret_cast<const uint32_t*>(uintptr_t(gsp))[0];
                if (next > gsp && next + 8 <= ghi && (next & 3) == 0)
                {
                    ret = reinterpret_cast<const uint32_t*>(uintptr_t(next))[1];
                    gsp = next;
                }
                else gsp = 0;
            }
            s[2 + i] = ret;
        }
        s[14] = uint32_t(uintptr_t(c));   // (the thread running instead: an OSThread begins with its context)
        s[15] = 2u;
    }
    g_profileCount = g_profileCount + 1;
}

// The same for the step thread, on core 2 (base/profile2.bin, written at the HOME menu's exit; every sample the step's own
// or, flag 0, another thread's while the step was not running or was held up)
constexpr uint32_t kStepSamples = 16000;
uint32_t* g_stepProfile = nullptr;
volatile uint32_t g_stepProfileCount = 0;
OSAlarm g_stepProfileAlarm;
OSThread* volatile g_stepThread = nullptr;
void StepProfileAlarm(OSAlarm*, OSContext* c)
{
    OSThread* const t = g_stepThread;
    if (!t || OSGetCoreId() != 2 || !CaneWiiU::g_fStepBusy) return;
    const bool fStep = c == &t->context;
    uint32_t* s = g_stepProfile + size_t(g_stepProfileCount % kStepSamples) * kProfileWords;
    for (uint32_t i = 0; i < kProfileWords; ++i) s[i] = 0;
    s[0] = c->srr0;
    s[1] = c->lr;
    s[14] = uint32_t(uintptr_t(c));
    if (fStep)
    {
        s[14] = 0;
        s[15] = 1;
        uint32_t sp = c->gpr[1];
        const uint32_t lo = uint32_t(uintptr_t(t->stackEnd)), hi = uint32_t(uintptr_t(t->stackStart));
        for (int i = 0; i < 13 && sp >= lo && sp + 8 <= hi && (sp & 3) == 0; ++i)
        {
            const uint32_t next = reinterpret_cast<const uint32_t*>(uintptr_t(sp))[0];
            if (next <= sp || next + 8 > hi || (next & 3) != 0) break;
            s[2 + i] = reinterpret_cast<const uint32_t*>(uintptr_t(next))[1];
            sp = next;
        }
    }
    g_stepProfileCount = g_stepProfileCount + 1;
}
volatile bool g_fStepAlarmDue = false;   // (stopped for the HOME menu: the step thread sets it again)
void SetStepProfileAlarm()
{
    // (called on the step thread: an alarm fires on the core that set it)
    if (!g_stepProfile) return;
    OSCreateAlarm(&g_stepProfileAlarm);
    OSSetPeriodicAlarm(&g_stepProfileAlarm, OSGetTime() + OSMillisecondsToTicks(10), OSMicrosecondsToTicks(1037), StepProfileAlarm);
}
void DumpStepProfile()
{
    if (!g_stepProfile || !g_stepProfileCount) return;
    OSCancelAlarm(&g_stepProfileAlarm);
    const uint32_t taken = g_stepProfileCount, n = std::min(taken, kStepSamples);
    if (FILE* f = std::fopen((g_paths.base + "/profile2.bin").c_str(), "wb"))
    {
        const uint32_t header[4] = {0x534C5950u, n, kProfileWords, taken};
        std::fwrite(header, sizeof(header), 1, f);
        std::fwrite(g_stepProfile, size_t(n) * kProfileWords * 4, 1, f);
        std::fclose(f);
    }
    CaneWiiU::Log("profile: %u samples of the step thread written (%u taken)", n, taken);
}

void StartProfile()
{
    struct stat st{};
    if (stat((g_paths.base + "/profile.txt").c_str(), &st) != 0) return;
    g_profile = static_cast<uint32_t*>(std::calloc(size_t(kProfileSamples) * kProfileWords, sizeof(uint32_t)));
    if (!g_profile) return;
    g_stepProfile = static_cast<uint32_t*>(std::calloc(size_t(kStepSamples) * kProfileWords, sizeof(uint32_t)));
    g_gameThread = OSGetCurrentThread();
    OSCreateAlarm(&g_profileAlarm);
    // (set here, on the game thread: an alarm fires on the core that set it)
    OSSetPeriodicAlarm(&g_profileAlarm, OSGetTime() + OSMillisecondsToTicks(10), OSMicrosecondsToTicks(1037), ProfileAlarm);
    g_profileLastDump = OSGetTime();
    CaneWiiU::Log("profile: sampling the game thread's core at 1 kHz into profile.bin");
}

void DumpProfile(bool fNow)
{
    if (!g_profile) return;
    // (only at the exit: each write to the SD card held the game for half a second)
    if (!fNow) return;
    g_profileLastDump = OSGetTime();
    const uint32_t taken = g_profileCount;
    const uint32_t n = std::min(taken, kProfileSamples);
    if (FILE* f = std::fopen((g_paths.base + "/profile.bin").c_str(), "wb"))
    {
        const uint32_t header[4] = {0x534C5950u, n, kProfileWords, taken};   // "SLYP"
        std::fwrite(header, sizeof(header), 1, f);
        // (oldest first)
        const uint32_t first = taken - n;
        for (uint32_t i = 0; i < n; ++i)
            std::fwrite(g_profile + size_t((first + i) % kProfileSamples) * kProfileWords, sizeof(uint32_t), kProfileWords, f);
        std::fclose(f);
    }
    CaneWiiU::Log("profile: %u samples written (%u taken)", n, taken);
    {
        // (the threads that ran on the game thread's core instead of it, most often first)
        std::vector<std::pair<uint32_t, uint32_t>> counts;
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint32_t* s = g_profile + size_t((taken - n + i) % kProfileSamples) * kProfileWords;
            if (s[15] != 2u) continue;
            auto it = std::find_if(counts.begin(), counts.end(), [&](const auto& p) { return p.first == s[14]; });
            if (it == counts.end()) counts.push_back({s[14], 1u});
            else ++it->second;
        }
        std::sort(counts.begin(), counts.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        for (size_t i = 0; i < counts.size() && i < 6; ++i)
        {
            const OSThread* t = reinterpret_cast<const OSThread*>(uintptr_t(counts[i].first));
            const char* name = (counts[i].first >= 0x10000000u && counts[i].first < 0x50000000u && t->tag == 0x74487244u && t->name &&
                                 uintptr_t(t->name) >= 0x02000000u && uintptr_t(t->name) < 0x50000000u) ? t->name : "?";
            CaneWiiU::Log("profile: instead of the game thread %u samples: %08X %s (priority %d), on a core for %.0f ms of %.0f in all", counts[i].second,
                          unsigned(counts[i].first), name, name[0] != '?' ? int(t->priority) : -1, name[0] != '?' ? double(t->coreTimeConsumedNs) / 1e6 : 0.0,
                          double(OSTicksToMicroseconds(OSGetSystemTime())) / 1e3);
        }
    }
}
// The game's step thread (StartStep): the stack as large as the main thread's work needs, core 2, over helper 2 (which
// the drawing then leaves alone, passhelpers.h) and under the sound.
OSSemaphore g_semStep, g_semStepDone;
void (*g_pfnStep)() = nullptr;
volatile unsigned g_cStepOtherCore = 0;
void* StepThread(void*)
{
    OSThread* const self = OSGetCurrentThread();
    OSSetThreadAffinity(self, OS_THREAD_ATTRIB_AFFINITY_CPU2);
    OSSetThreadPriority(self, 14);   // (over helper 2 (15), and both over the ftpiiu plugin's thread on this core (16))
    OSSetThreadName(self, "Sly 2 step");
    CaneWiiU::Log("thread: the step on core %u", OSGetCoreId());
    g_stepThread = self;
    if (!CaneWiiU::SwitchOn("nostepalloc.txt")) CaneWiiU::StepAllocOn();
    SetStepProfileAlarm();
    for (;;)
    {
        OSWaitSemaphore(&g_semStep);
        if (g_fStepAlarmDue) g_fStepAlarmDue = false, SetStepProfileAlarm();
        const OSTime t0 = OSGetSystemTime();
        if (OSGetCoreId() != 2) g_cStepOtherCore = g_cStepOtherCore + 1;
        g_pfnStep();
        if (OSGetCoreId() != 2) g_cStepOtherCore = g_cStepOtherCore + 1;
        CaneWiiU::g_usStepAhead = CaneWiiU::g_usStepAhead + unsigned(OSTicksToMicroseconds(OSGetSystemTime() - t0));
        CaneWiiU::g_fStepRunning = false;
        OSSignalSemaphore(&g_semStepDone);
    }
    return nullptr;
}
}  // namespace

// A thread's core is given at its birth: OSSetThreadAffinity on a running thread does not hold it there on the console
// (Cemu does; build 152 counted three of four steps on another core than 2, while core 2 idled). The runtime's threads
// (pthread_create, std::thread) are all made for any core, so OSCreateThread is wrapped (wiiu/Makefile).
namespace { uint32_t g_nextAffinity = 0; OSThread* g_nextCreator = nullptr; }
extern "C" BOOL __real_OSCreateThread(OSThread*, OSThreadEntryPointFn, int32_t, char*, void*, uint32_t, int32_t, OSThreadAttributes);
extern "C" BOOL __wrap_OSCreateThread(OSThread* t, OSThreadEntryPointFn fn, int32_t argc, char* argv, void* stack, uint32_t cb, int32_t priority,
                                      OSThreadAttributes attr)
{
    if (g_nextAffinity && g_nextCreator == OSGetCurrentThread() && (attr & OS_THREAD_ATTRIB_AFFINITY_ANY) == OS_THREAD_ATTRIB_AFFINITY_ANY)
    {
        attr = OSThreadAttributes((attr & ~uint32_t(OS_THREAD_ATTRIB_AFFINITY_ANY)) | g_nextAffinity);
        g_nextAffinity = 0;
    }
    return __real_OSCreateThread(t, fn, argc, argv, stack, cb, priority, attr);
}

namespace CaneWiiU
{
void NextThreadOnCore(int core)
{
    g_nextCreator = OSGetCurrentThread();
    g_nextAffinity = 1u << core;
}
bool SwitchOn(const char* name)
{
    struct stat st{};
    return stat((g_paths.base + "/" + name).c_str(), &st) == 0;
}
bool g_fStepBusy = false;
volatile bool g_fStepRunning = false;
volatile unsigned g_cStepsAhead = 0, g_usStepAhead = 0, g_usStepWait = 0;
bool OnStepThread() { return g_stepThread && OSGetCurrentThread() == g_stepThread; }
void StartStep(void (*pfn)())
{
    static bool s_fStarted = false, s_fThread = false;
    if (!s_fStarted)
    {
        s_fStarted = true;
        OSInitSemaphore(&g_semStep, 0);
        OSInitSemaphore(&g_semStepDone, 0);
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 2u << 20);
        pthread_t thread;
        NextThreadOnCore(2);
        s_fThread = pthread_create(&thread, &attr, StepThread, nullptr) == 0;
        pthread_attr_destroy(&attr);
        Log(s_fThread ? "step thread started" : "no step thread: the steps run on the main thread");
    }
    g_cStepsAhead = g_cStepsAhead + 1;
    if (!s_fThread)
    {
        pfn();
        return;
    }
    g_pfnStep = pfn;
    g_fStepBusy = true;
    g_fStepRunning = true;
    OSSignalSemaphore(&g_semStep);
}
void WaitStep()
{
    if (!g_fStepBusy) return;
    const OSTime t0 = OSGetSystemTime();
    OSWaitSemaphore(&g_semStepDone);
    g_usStepWait = g_usStepWait + unsigned(OSTicksToMicroseconds(OSGetSystemTime() - t0));
    g_fStepBusy = false;
}
const Paths& GetPaths() { return g_paths; }

unsigned g_releases = 0;
void LogXfWorlds(unsigned c, unsigned cwalked, unsigned cmade, unsigned clist) { Log("object records: %u, looked at %u a step, placed anew %u; listed %u times; steps on another core than 2: %u", c, cwalked, cmade, clist, g_cStepOtherCore); }
volatile bool g_fSoundRests = false, g_fMixerRests = false;
extern volatile bool g_fMovieRests;
volatile bool g_fMovieRests = true;   // (fmv.cpp: the movie's thread reads nothing)

// (aroma_locks.cpp: the plugins' shared heap lock, lost now and then, whose next user stops its core; fsa_direct.cpp)
extern "C" void sly2WiiUTrace(const char* message) { Log("%s", message); }
void AromaNews()
{
    static unsigned s_cSeen = 0;
    static bool s_fAwake = false;
    unsigned holder = 0;
    if (unsigned before = 0, after = s_fAwake ? 0 : sly2WiiUCoreAwake(&before); after)
    {
        s_fAwake = true;
        Log("core 2 kept awake: four sleeps of 1 ms took %.1f ms, now %.1f ms", double(before) / 1000.0, double(after) / 1000.0);
    }
    const unsigned c = sly2WiiUAromaLocksFreed(&holder);
    if (c == s_cSeen) return;
    s_cSeen = c;
    if (c <= 20 || c % 50 == 0) Log("aroma: %u lost lock(s) freed, the last held by thread %08X", c, holder);
}

void Rumble(int nBig, bool fSmall, int ms);   // (glfw_wiiu.cpp)
bool MainLoop()
{
    if (!g_running) return false;
    AromaNews();
    SyncLogs();
    DumpProfile(false);
    if (static unsigned s_cDirty = 0; !sly2WiiUSaveDirty()) s_cDirty = 0;
    else if (++s_cDirty >= 20) s_cDirty = 0, sly2WiiUFlushSaves();   // (saved: kept, once the files are all written)
    // (not WHBProcIsRunning: it releases the foreground and returns true, and the game then drew on in the background,
    // which crashed at the HOME menu. Here the GPU is drained, the foreground released, and the game waits until it
    // has the foreground again or must exit.)
    const OSTime tProc = OSGetTime();
    ProcUIStatus status = ProcUIProcessMessages(TRUE);
    {
        // (how long ProcUI takes in the foreground, every 300 calls: the console's profile had the game thread waiting
        // in the system a quarter of the time)
        static OSTime s_ticks = 0, s_max = 0;
        static unsigned s_calls = 0;
        const OSTime dt = OSGetTime() - tProc;
        s_ticks += dt;
        s_max = std::max(s_max, dt);
        if (++s_calls == 300)
        {
            CaneWiiU::Log("procui: %.2f ms a call (most %.2f)", double(OSTicksToMicroseconds(s_ticks)) / 300000.0,
                          double(OSTicksToMicroseconds(s_max)) / 1000.0);
            s_ticks = s_max = 0;
            s_calls = 0;
        }
    }
    while (status == PROCUI_STATUS_RELEASE_FOREGROUND || status == PROCUI_STATUS_IN_BACKGROUND)
    {
        if (status == PROCUI_STATUS_RELEASE_FOREGROUND)
        {
            // (as the Simpsons port: no SD card or network log from here until the foreground is back, as the
            // system may suspend the other threads with their locks held; OSReport only)
            // (the two sound threads first come to rest: one in the middle of an SD card read when the foreground goes may
            // hold up the system. They look every few milliseconds; half a second at most)
            if (g_stepProfile && g_stepThread) OSCancelAlarm(&g_stepProfileAlarm), g_fStepAlarmDue = true;
            if (g_profile) OSCancelAlarm(&g_profileAlarm);   // (no sampling interrupts while the system has the foreground)
            Rumble(-1, false, 0);   // (no motor left on in the HOME menu)
            g_fMixerRests = false;
            g_fSoundRests = false;
            g_foreground = false;
            ++g_releases;
            unsigned ms = 0;
            for (; ms < 500 && !(g_fSoundRests && g_fMixerRests && g_fMovieRests); ms += 2) OSSleepTicks(OSMillisecondsToTicks(2));
            // (written only with both at rest: one that never came may hold the log's lock)
            const bool fLog = g_fSoundRests && g_fMixerRests && g_fMovieRests;
            RestLogThread();
            if (sly2WiiUSaveDirty()) sly2WiiUFlushSaves();
            if (fLog) Log("HOME menu: opened; the sound at rest after %u ms", ms), SyncLogs(true);
            // (the profiles here and not only at the exit: the console may freeze in the HOME menu)
            if (fLog) DumpProfile(true), DumpStepProfile();
            OSReport("Sly 2: HOME menu, releasing the foreground\n");
            GX2DrawDone();
            std::remove((g_paths.base + "/hizrun.txt").c_str());   // (gl_gx2.cpp HizOn: no hang so far)
            if (fLog) Log("HOME menu: the GPU is done"), SyncLogs(true);
            ProcUIDrawDoneRelease();
        }
        status = ProcUIProcessMessages(TRUE);
    }
    if (!g_foreground && status == PROCUI_STATUS_IN_FOREGROUND)
    {
        if (g_profile)
            OSSetPeriodicAlarm(&g_profileAlarm, OSGetTime() + OSMillisecondsToTicks(10), OSMicrosecondsToTicks(1037), ProfileAlarm);
        CaneWiiU::Log("HOME menu: back in the foreground (%u times)", g_releases);
        SyncLogs(true);
    }
    if (status == PROCUI_STATUS_EXITING)
    {
        // (as the Simpsons port: leave at once, without the game's and the renderer's teardown. That ran after the
        // foreground was gone and hung on the "Wii U Menu" screen. The audio is stopped, the logs closed, and ProcUI
        // shut down; the saves are written when the game saves, not at exit)
        CaneWiiU::Log("HOME menu: exit to the Wii U Menu");
        if (g_profile) OSCancelAlarm(&g_profileAlarm);
        DumpProfile(true);
        DumpStepProfile();
        AromaNews();
        g_watchStop = true;
        if (g_watch.joinable()) g_watch.join();
        snd_StopThreadsForExit();
        CaneWiiU::StopAudio();
        g_fLogStop = true;
        for (int i = 0; i < 150 && !g_fLogStopped; ++i) OSSleepTicks(OSMillisecondsToTicks(2));
        SyncLogs(true);
        std::fclose(stdout);
        std::fclose(stderr);
        WHBLogCafeDeinit();
        WHBLogUdpDeinit();
        // (a lock lost now would stop the Wii U Menu: freed, and the guard's thread ended before the program is)
        sly2WiiUFreeLostAromaLocks();
        if (OSThread* t = sly2WiiUStopAromaGuard())
            for (int i = 0; i < 100 && !OSIsThreadTerminated(t); ++i) OSSleepTicks(OSMillisecondsToTicks(2));
        WHBProcShutdown();
        _exit(0);
    }
    g_foreground = g_running;
    return g_running;
}

bool Foreground() { return g_foreground; }

void PinCurrentThread(int core, int priority, const char* name)
{
    OSThread* t = OSGetCurrentThread();
    OSSetThreadAffinity(t, core == 0 ? OS_THREAD_ATTRIB_AFFINITY_CPU0 : core == 1 ? OS_THREAD_ATTRIB_AFFINITY_CPU1
                                                                              : OS_THREAD_ATTRIB_AFFINITY_CPU2);
    if (priority >= 0) OSSetThreadPriority(t, priority);
    if (name) OSSetThreadName(t, name);
    CaneWiiU::Log("thread: %s for core %d, on %u", name ? name : "?", core, OSGetCoreId());
}

void QuitToMenu()
{
    CaneWiiU::Log("quit: to the Wii U Menu");
    SyncLogs(true);
    SYSLaunchMenu();
    for (;;)
    {
        MainLoop();   // (the release, and at EXITING the program's end)
        OSSleepTicks(OSMillisecondsToTicks(10));
    }
}

unsigned Releases() { return g_releases; }
bool IsCemu() { return uintptr_t(reinterpret_cast<const void*>(&IsCemu)) < 0x0C000000u; }

void Log(const char* format, ...)
{
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    std::fputs(line, stdout);
    if (!*line || line[std::strlen(line) - 1] != '\n') std::fputc('\n', stdout);
    if (IsCemu()) WHBLogPrint(line);   // (a network packet a line, which nobody read)
}
}  // namespace CaneWiiU

int main(int, char**)
{
    WHBProcInit();
    WHBLogUdpInit();
    WHBLogCafeInit();

    // (an installed title: the disc in /vol/content, the saves in its save area; the SD card is not needed. With
    // testing.txt in the SD card's folder it logs there and reads the switches as the WUHB does)
    const bool fInstalled = sly2WiiUInstalled();
    if (fInstalled) WHBMountSdCard();
    g_paths.base = "fs:/vol/external01/wiiu/sly2";
    char achSave[200] = "";
    const bool fSaveArea = fInstalled && sly2WiiUOpenSaveArea(achSave, sizeof(achSave));
    const bool fLogs = !fInstalled || CaneWiiU::SwitchOn("testing.txt");
    if (!fInstalled || fLogs || !fSaveArea)
    {
        MakeDir("fs:/vol/external01/wiiu");
        MakeDir(g_paths.base);
    }
    g_paths.user = fSaveArea ? "fs:/vol/save/common/user" : g_paths.base + "/user";
    if (!fLogs) g_paths.base = "fs:/vol/save/common/none";   // (no such folder: no switches, nothing written)
    g_paths.data = g_paths.base + "/data";
    MakeDir(g_paths.user);

    // stdout and stderr to the log on the SD card. (Line buffered while the first builds are tested; the Simpsons port
    // saw console freezes from SD writes during play, so this is to become a RAM log written at exit.)
    const std::string log = g_paths.base + "/log.txt";
    // (stderr to a file of its own: the SD card's files take no append mode, so two streams on one file would write
    // over each other's lines)
    if (!fLogs)
    {
        std::setvbuf(stdout, nullptr, _IOLBF, 0);   // (sets the streams up: afterwards they keep what is put in)
        std::setvbuf(stderr, nullptr, _IOLBF, 0);
        stdout->_write = PutNothing;
        stderr->_write = PutNothing;
    }
    else if (std::freopen(log.c_str(), "w", stdout)) std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (fLogs && std::freopen((g_paths.base + "/log-err.txt").c_str(), "w", stderr)) std::setvbuf(stderr, nullptr, _IOLBF, 0);
    if (fLogs) StartLogRings();
    if (*achSave) CaneWiiU::Log("installed title; %s", achSave);
    CaneWiiU::Log("Sly 2 for Wii U: data %s, user %s", g_paths.data.c_str(), g_paths.user.c_str());

    struct stat st{};
    if (stat((g_paths.base + "/watch.txt").c_str(), &st) == 0)
    {
        g_gameThread = OSGetCurrentThread();
        g_watch = std::thread(WatchThread);
    }

    std::vector<std::string> args = {"sly2", "--data-dir", g_paths.data, "--user-dir", g_paths.user};
    if (fInstalled) args.insert(args.end(), {"--disc", "fs:/vol/content/disc/parts"});
    // (extra arguments for testing: one per line in base/args.txt)
    if (FILE* f = fInstalled ? nullptr : std::fopen((g_paths.base + "/args.txt").c_str(), "r"))
    {
        char line[1024];
        while (std::fgets(line, sizeof(line), f))
        {
            std::string a = line;
            while (!a.empty() && (a.back() == '\n' || a.back() == '\r' || a.back() == ' ')) a.pop_back();
            if (!a.empty()) args.push_back(a);
        }
        std::fclose(f);
    }
    // (the game's debug switches, read with getenv: one NAME=VALUE per line in base/env.txt)
    if (FILE* f = std::fopen((g_paths.base + "/env.txt").c_str(), "r"))
    {
        char line[1024];
        while (std::fgets(line, sizeof(line), f))
        {
            std::string e = line;
            while (!e.empty() && (e.back() == '\n' || e.back() == '\r' || e.back() == ' ')) e.pop_back();
            const size_t eq = e.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            setenv(e.substr(0, eq).c_str(), e.substr(eq + 1).c_str(), 1);
            CaneWiiU::Log("env: %s", e.c_str());
        }
        std::fclose(f);
    }
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);

    if (CaneWiiU::SwitchOn("crashtest.txt"))   // (test: a crash 3 s into the run)
        std::thread([] { OSSleepTicks(OSSecondsToTicks(3)); *reinterpret_cast<volatile uint32_t*>(uintptr_t(8)) = 1; }).detach();
    int result = 1;
    try
    {
        CaneWiiU::Log("runtime: %s (code at %p)", CaneWiiU::IsCemu() ? "Cemu" : "console", reinterpret_cast<const void*>(&CaneWiiU::IsCemu));
        sly2WiiUFsaReport();
        sly2WiiUStartAromaGuard();
        StartProfile();
        result = Sly2Main(int(args.size()), argv.data());
    }
    catch (const std::exception& e)
    {
        CaneWiiU::Log("fatal: %s", e.what());
    }
    CaneWiiU::Log("Sly2Main returned %d", result);
    g_watchStop = true;
    if (g_watch.joinable()) g_watch.join();
    CaneWiiU::StopAudio();
    SyncLogs(true);

    // (the program ends only through ProcUI: wait for the HOME menu's exit)
    while (WHBProcIsRunning()) OSSleepTicks(OSMillisecondsToTicks(50));
    WHBLogCafeDeinit();
    WHBLogUdpDeinit();
    WHBProcShutdown();
    return 0;
}
