// 64-bit atomics for the Wii U. The Espresso (PowerPC 750) has only 32-bit lwarx/stwcx., so GCC calls libatomic's
// __atomic_*_8 for std::atomic<uint64_t> / <int64_t> / <double>, and devkitPPC ships no libatomic. These take one
// uninterruptible spin lock (shared by all three cores), which is what libatomic's lock-based fallback does too.
#include <coreinit/spinlock.h>

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static OSSpinLock s_lock;
static volatile int s_init;

static void Lock(void)
{
    if (!s_init)
    {
        // (the first use is the program's start, one thread: the C++ statics)
        OSInitSpinLock(&s_lock);
        s_init = 1;
    }
    OSUninterruptibleSpinLock_Acquire(&s_lock);
}
static void Unlock(void) { OSUninterruptibleSpinLock_Release(&s_lock); }

uint64_t __atomic_load_8(const volatile void* p, int order)
{
    (void)order;
    Lock();
    const uint64_t v = *(const volatile uint64_t*)p;
    Unlock();
    return v;
}
void __atomic_store_8(volatile void* p, uint64_t v, int order)
{
    (void)order;
    Lock();
    *(volatile uint64_t*)p = v;
    Unlock();
}
uint64_t __atomic_exchange_8(volatile void* p, uint64_t v, int order)
{
    (void)order;
    Lock();
    const uint64_t old = *(volatile uint64_t*)p;
    *(volatile uint64_t*)p = v;
    Unlock();
    return old;
}
bool __atomic_compare_exchange_8(volatile void* p, void* expected, uint64_t desired, bool weak, int success, int failure)
{
    (void)weak; (void)success; (void)failure;
    Lock();
    const uint64_t cur = *(volatile uint64_t*)p;
    uint64_t exp;
    memcpy(&exp, expected, 8);
    const bool ok = cur == exp;
    if (ok) *(volatile uint64_t*)p = desired;
    else memcpy(expected, &cur, 8);
    Unlock();
    return ok;
}

#define CANE_FETCH_OP(name, op)                                                   \
    uint64_t __atomic_fetch_##name##_8(volatile void* p, uint64_t v, int order)   \
    {                                                                             \
        (void)order;                                                              \
        Lock();                                                                   \
        const uint64_t old = *(volatile uint64_t*)p;                              \
        *(volatile uint64_t*)p = old op v;                                        \
        Unlock();                                                                 \
        return old;                                                               \
    }                                                                             \
    uint64_t __atomic_##name##_fetch_8(volatile void* p, uint64_t v, int order)   \
    {                                                                             \
        (void)order;                                                              \
        Lock();                                                                   \
        const uint64_t now = *(volatile uint64_t*)p op v;                         \
        *(volatile uint64_t*)p = now;                                             \
        Unlock();                                                                 \
        return now;                                                               \
    }
CANE_FETCH_OP(add, +)
CANE_FETCH_OP(sub, -)
CANE_FETCH_OP(and, &)
CANE_FETCH_OP(or, |)
CANE_FETCH_OP(xor, ^)
#undef CANE_FETCH_OP
