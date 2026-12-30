// Checked interpreter on libnx. Only the game thread can enter a guest.
// Nothing here is an import available to a guest.
#include "platform_api_vmcore.h"
#include "platform_api_extension.h"
#include <switch/arm/counter.h>
#include <switch/result.h>
#include <switch/kernel/thread.h>

#if !WASM_ENABLE_INTERP || !WASM_ENABLE_INSTRUCTION_METERING || \
    !WASM_DISABLE_HW_BOUND_CHECK || WASM_ENABLE_SHARED_MEMORY || \
    WASM_ENABLE_THREAD_MGR || WASM_ENABLE_LIBC_WASI || WASM_ENABLE_AOT || \
    WASM_ENABLE_JIT || WASM_ENABLE_FAST_JIT || WASM_ENABLE_FAST_INTERP
#error This libnx adapter only supports the metered interpreter with software bounds checks
#endif

int bh_platform_init(void)
{
    return os_thread_get_stack_boundary() ? BHT_OK : BHT_ERROR;
}

void bh_platform_destroy(void) {}

// No /proc statistics in libnx. Let the optional WAMR debug logger skip it.
int os_dumps_proc_mem_info(char *out, unsigned size)
{
    if (out && size)
        out[0] = 0;
    return BHT_ERROR;
}

void *os_malloc(unsigned size) { return malloc(size); }
void *os_realloc(void *ptr, unsigned size) { return realloc(ptr, size); }
void os_free(void *ptr) { free(ptr); }

int os_vprintf(const char *format, va_list args) { return vprintf(format, args); }

int os_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int result = os_vprintf(format, args);
    va_end(args);
    return result;
}

static uint64 ticks_to_us(u64 ticks)
{
    // Split whole seconds before multiplying so long uptimes do not wrap.
    const u64 hz = armGetSystemTickFreq();
    return ticks / hz * 1000000 + (ticks % hz) * 1000000 / hz;
}

uint64 os_time_get_boot_us(void)
{
    return ticks_to_us(armGetSystemTick());
}

uint64 os_time_thread_cputime_us(void)
{
    u64 ticks;
    if (svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, TickCountInfo_Total) &&
        svcGetInfo(&ticks, InfoType_ThreadTickCountDeprecated, CUR_THREAD_HANDLE, TickCountInfo_Total))
        return 0; // Profiling only. Instruction budgets never use a clock.
    return ticks_to_us(ticks);
}

korp_tid os_self_thread(void)
{
    return (korp_tid)threadGetSelf();
}

uint8 *os_thread_get_stack_boundary(void)
{
    // stack_mem is only backing storage and is NULL for the main thread.
    Thread *thread = threadGetSelf();
    return thread ? (uint8 *)thread->stack_mirror : NULL;
}

int os_mutex_init(korp_mutex *mutex)
{
    mutex->recursive = false;
    mutexInit(&mutex->plain);
    return BHT_OK;
}

int os_recursive_mutex_init(korp_mutex *mutex)
{
    mutex->recursive = true;
    rmutexInit(&mutex->nested);
    return BHT_OK;
}

int os_mutex_lock(korp_mutex *mutex)
{
    if (mutex->recursive)
        rmutexLock(&mutex->nested);
    else
        mutexLock(&mutex->plain);
    return BHT_OK;
}

int os_mutex_unlock(korp_mutex *mutex)
{
    if (mutex->recursive)
        rmutexUnlock(&mutex->nested);
    else
        mutexUnlock(&mutex->plain);
    return BHT_OK;
}

int os_mutex_destroy(korp_mutex *mutex) { (void)mutex; return BHT_OK; }

int os_cond_init(korp_cond *cond) { condvarInit(cond); return BHT_OK; }
int os_cond_destroy(korp_cond *cond) { (void)cond; return BHT_OK; }
int os_cond_signal(korp_cond *cond) { return condvarWakeOne(cond) ? BHT_ERROR : BHT_OK; }
int os_cond_broadcast(korp_cond *cond) { return condvarWakeAll(cond) ? BHT_ERROR : BHT_OK; }

int os_cond_reltimedwait(korp_cond *cond, korp_mutex *mutex, uint64 usec)
{
    if (mutex->recursive)
        return BHT_ERROR;
    uint64 ns = usec == BHT_WAIT_FOREVER ? UINT64_MAX
                : usec > INT64_MAX / 1000 ? INT64_MAX : usec * 1000;
    Result rc = condvarWaitTimeout(cond, &mutex->plain, ns);
    if (rc == KERNELRESULT(TimedOut))
        return BHT_TIMED_OUT;
    return rc ? BHT_ERROR : BHT_OK;
}

int os_cond_wait(korp_cond *cond, korp_mutex *mutex)
{
    return os_cond_reltimedwait(cond, mutex, BHT_WAIT_FOREVER);
}

// With hardware traps and shared memory disabled WAMR reserves exactly the
// current linear memory and then asks for read/write access. Use zeroed
// non-executable heap storage. Never accept file, fixed, or code mappings.
void *os_mmap(void *hint, size_t size, int prot, int flags, os_file_handle file)
{
    if (hint || !size || flags != MMAP_MAP_NONE || file != os_get_invalid_handle() ||
        (prot != MMAP_PROT_NONE && prot != (MMAP_PROT_READ | MMAP_PROT_WRITE)))
        return NULL;
    return calloc(1, size);
}

int os_mprotect(void *ptr, size_t size, int prot)
{
    return ptr && size && prot == (MMAP_PROT_READ | MMAP_PROT_WRITE) ? BHT_OK : BHT_ERROR;
}

void *os_mremap(void *ptr, size_t old_size, size_t new_size)
{
    if (!ptr || !old_size || new_size < old_size)
        return NULL;
    uint8 *grown = realloc(ptr, new_size);
    if (grown && new_size > old_size)
        memset(grown + old_size, 0, new_size - old_size);
    return grown;
}

void os_munmap(void *ptr, size_t size)
{
    (void)size;
    free(ptr);
}
