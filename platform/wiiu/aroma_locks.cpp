// (from the Simpsons port, builds 126-129) Frees a lock on Aroma's shared heaps that its owner has lost.
//
// Aroma's MemoryMappingModule keeps five heaps for all modules and plugins. Its allocator takes the
// heap lock with interrupts off. On the console the ftpiiu plugin's thread was seen to end up owning
// that lock for good (Scooby port, live45-47, 2026-12): the next hooked system call from the game, or
// from the Wii U Menu after it, then stops its core. How the lock gets lost is not known.
#include <coreinit/dynload.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>

#include <atomic>
#include <cstdint>

namespace {
constexpr uint32_t kHeaps[5][2] = {{0x80000000u, 0x816C0000u}, {0x816C0000u, 0x824E0000u}, {0x824E0000u, 0x82C00000u},
                                   {0x82C00000u, 0x830C0000u}, {0x88000000u, 0x88E60000u}};
std::atomic<int> g_present{-1};
std::atomic<uint32_t> g_freed{0}, g_holder{0};

uint32_t Word(uint32_t p) { return *reinterpret_cast<volatile uint32_t*>(static_cast<uintptr_t>(p)); }

// Redirected file functions are the sign that the modules, and so their memory, are there.
bool Present()
{
    int present = g_present.load(std::memory_order_acquire);
    if (present < 0) {
        OSDynLoad_Module module = nullptr;
        void* address = nullptr;
        present = 0;
        if (OSDynLoad_Acquire("coreinit.rpl", &module) == OS_DYNLOAD_OK &&
            OSDynLoad_FindExport(module, OS_DYNLOAD_EXPORT_FUNC, "FSASetPosFile", &address) == OS_DYNLOAD_OK && address) {
            const auto a = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(address));
            present = (Word(a) >> 26) == 18u && Word(a + 4) == 0x9421FFE0u ? 1 : 0;
        }
        g_present.store(present, std::memory_order_release);
    }
    return present == 1;
}

bool ListsInOrder(uint32_t base, uint32_t end)
{
    if (Word(base) != 0x45585048u) return false;  // "EXPH"
    for (int list = 0; list < 2; ++list) {
        const uint32_t tag = list == 0 ? 0x4652u : 0x5544u;  // "FR", "UD"
        uint32_t previous = 0, count = 0;
        for (uint32_t b = Word(base + 0x40u + list * 8u); b != 0; b = Word(b + 12)) {
            if (b < base || b + 0x14u > end || (b & 3u) != 0) return false;
            if ((Word(b + 16) >> 16) != tag || Word(b + 8) != previous || Word(b + 4) > end - b) return false;
            // With all plugins on there are more than 20000 blocks (Scooby live55: the lock was then
            // never freed and the console froze). Those looked at were in order: good enough.
            if (++count > 20000u) break;
            previous = b;
        }
    }
    return true;
}
}  // namespace

// A lock is normally held for microseconds. Lost means: the same owner at every look for 20 ms, not
// a nested use, and both block lists in order. The word is only cleared while it still names that
// owner. Costs five reads when nothing is locked. Returns how many were freed.
// Build 129: one caller at a time (two could free a lock taken again in between), but none waits
// long: the other may be on a core that has stopped. Time is measured, not looks, because core 2's
// timer runs at 60 Hz once a lock is lost.
static OSMutex g_one;
static struct OneInit { OneInit() { OSInitMutexEx(&g_one, "Aroma lock guard"); } } g_oneInit;

extern "C" unsigned sly2WiiUFreeLostAromaLocks()
{
    if (!Present()) return 0;
    for (int tries = 0; !OSTryLockMutex(&g_one); ++tries) {
        if (tries == 50) return 0;
        OSSleepTicks(OSMillisecondsToTicks(2));
    }
    unsigned freed = 0;
    for (const auto& heap : kHeaps) {
        const uint32_t base = heap[0];
        uint32_t holder = Word(base + 0x20);
        bool lost = holder != 0;
        const OSTime since = OSGetTime();
        for (int k = 0; lost && (k < 3 || OSGetTime() - since < static_cast<OSTime>(OSMillisecondsToTicks(20))); ++k) {
            OSSleepTicks(OSMicrosecondsToTicks(500));
            lost = Word(base + 0x20) == holder;
        }
        if (!lost || !ListsInOrder(base, heap[1]) || Word(base + 0x28) != 0) continue;
        const uint32_t owner = holder;
        auto* lock = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(base + 0x20u));
        if (__atomic_compare_exchange_n(lock, &holder, 0u, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
            ++freed;
            g_holder.store(owner);
            g_freed.fetch_add(1);
        }
    }
    OSUnlockMutex(&g_one);
    return freed;
}

// Build 129: its own thread, as in the Scooby port. A core stopped 1.6 s after a lock was lost there.
// Core 2 is the only one the game keeps while the HOME menu is open, and the menu needs the lock too.
namespace CaneWiiU { bool Foreground(); bool SwitchOn(const char* name); }
static OSThread g_guard;
alignas(16) static unsigned char g_guardStack[16 * 1024];
static std::atomic<bool> g_guardQuit{false};
static bool g_guardStarted = false;
// (console, run 171) After a lost lock core 2 wakes from idle only about 60 times a second: neither its timer nor a
// thread made ready by another core gets through sooner, while everything works as long as a thread runs there. The game's
// step then began up to 16 ms late in each frame (17-20 -> 28-38 ms a frame for the rest of the session). So from the first
// lost lock on a thread of the lowest priority keeps the core from idling. corebusy.txt on the SD card: from the start.
static OSThread g_awake;
alignas(16) static unsigned char g_awakeStack[8 * 1024];
static bool g_awakeStarted = false;
static std::atomic<uint32_t> g_usSleepBefore{0}, g_usSleepAfter{0};
static int AwakeMain(int, void*)
{
    while (!g_guardQuit.load(std::memory_order_acquire)) {
        if (!CaneWiiU::Foreground()) {
            OSSleepTicks(OSMillisecondsToTicks(20));
            continue;
        }
        for (int i = 0; i < 2000; ++i) __asm__ __volatile__("nop");
        OSYieldThread();  // (to others of the lowest priority)
    }
    return 0;
}
static uint32_t MicrosecondsOfFourSleeps()  // (of 1 ms each)
{
    const OSTime t0 = OSGetTime();
    for (int i = 0; i < 4; ++i) OSSleepTicks(OSMillisecondsToTicks(1));
    return static_cast<uint32_t>(OSTicksToMicroseconds(OSGetTime() - t0));
}
static void KeepCoreAwake()
{
    if (g_awakeStarted) return;
    g_usSleepBefore.store(MicrosecondsOfFourSleeps());
    if (OSCreateThread(&g_awake, AwakeMain, 0, nullptr, g_awakeStack + sizeof(g_awakeStack), sizeof(g_awakeStack), 31, OS_THREAD_ATTRIB_AFFINITY_CPU2)) {
        OSSetThreadName(&g_awake, "Core 2 kept awake");
        OSResumeThread(&g_awake);
        g_awakeStarted = true;
    }
    g_usSleepAfter.store(MicrosecondsOfFourSleeps());
}
static int GuardMain(int, void*)
{
    if (CaneWiiU::SwitchOn("corebusy.txt")) KeepCoreAwake();
    while (!g_guardQuit.load(std::memory_order_acquire)) {
        bool locked = false;
        if (Present())
            for (const auto& heap : kHeaps) locked = locked || Word(heap[0] + 0x20) != 0;
        if (locked) sly2WiiUFreeLostAromaLocks();
        if (g_freed.load() != 0) KeepCoreAwake();   // (freed here or by another caller)
        OSSleepTicks(OSMillisecondsToTicks(!CaneWiiU::Foreground() ? 5 : 20));
    }
    while (g_awakeStarted && !OSIsThreadTerminated(&g_awake)) OSSleepTicks(OSMillisecondsToTicks(2));
    return 0;
}
extern "C" void sly2WiiUStartAromaGuard()
{
    if (g_guardStarted) return;
    if (OSCreateThread(&g_guard, GuardMain, 0, nullptr, g_guardStack + sizeof(g_guardStack), sizeof(g_guardStack), 6, OS_THREAD_ATTRIB_AFFINITY_CPU2)) {
        OSSetThreadName(&g_guard, "Aroma lock guard");
        OSResumeThread(&g_guard);
        g_guardStarted = true;
    }
}
extern "C" OSThread* sly2WiiUStopAromaGuard()
{
    if (!g_guardStarted) return nullptr;
    g_guardQuit.store(true, std::memory_order_release);
    return &g_guard;
}

// Room for tools/patch_stwcx.py: three instructions for each stwcx. in the program.
__asm__(".section .text.sly2StwcxPads,\"ax\",@progbits\n.align 5\n.globl sly2StwcxPads\n.globl sly2StwcxPadsEnd\n"
        "sly2StwcxPads:\n.space 65536\nsly2StwcxPadsEnd:\n.previous\n");
extern "C" const uint32_t sly2StwcxPads[];
extern "C" unsigned sly2WiiUAtomicPad() { return sly2StwcxPads[0]; } // 0 = the step did not run

extern "C" unsigned sly2WiiUAromaLocksFreed(unsigned* holder)
{
    if (holder) *holder = g_holder.load();
    return g_freed.load();
}
// (0 until the core's thread runs) four sleeps of 1 ms on core 2, before and after it began
extern "C" unsigned sly2WiiUCoreAwake(unsigned* before)
{
    *before = g_usSleepBefore.load();
    return g_usSleepAfter.load();
}
