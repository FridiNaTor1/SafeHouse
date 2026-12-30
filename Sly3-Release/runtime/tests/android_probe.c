/* Standalone Android platform checks. No disc, external services or guest files. */
#include <platform_api_vmcore.h>
#include <platform_api_extension.h>
#include <wasm_export.h>

#include <stdio.h>
#include <string.h>

#if !defined(__ANDROID__) || !defined(BH_PLATFORM_ANDROID) || __ANDROID_API__ < 21
#error Requires the WAMR Android platform with API 21 or newer
#endif
#if WASM_ENABLE_INSTRUCTION_METERING != 1 || WASM_DISABLE_HW_BOUND_CHECK != 1 || \
    WASM_ENABLE_FAST_INTERP || WASM_ENABLE_AOT || WASM_ENABLE_JIT || WASM_ENABLE_FAST_JIT
#error Requires the metered classic interpreter with software bounds checks
#endif

#define CHECK(expression) do { if (!(expression)) { \
    fprintf(stderr, "android probe failed at %d: %s\n", __LINE__, #expression); return 1; \
} } while (0)

/* One memory page, add(n) = n + 7, spin(n) loops unconditionally. */
static uint8_t module_bytes[] = {
    0, 'a', 's', 'm', 1, 0, 0, 0,
    1, 6, 1, 0x60, 1, 0x7f, 1, 0x7f,
    3, 3, 2, 0, 0,
    5, 4, 1, 1, 1, 1,
    7, 23, 3, 3, 'a', 'd', 'd', 0, 0, 4, 's', 'p', 'i', 'n', 0, 1,
    6, 'm', 'e', 'm', 'o', 'r', 'y', 2, 0,
    10, 19, 2, 7, 0, 0x20, 0, 0x41, 7, 0x6a, 0x0b,
    9, 0, 3, 0x40, 0x0c, 0, 0x0b, 0x41, 0, 0x0b
};

typedef struct {
    korp_mutex lock;
    korp_tid parent;
    int passed;
} Worker;

static void *check_worker(void *arg)
{
    Worker *w = arg;
    if (os_mutex_lock(&w->lock) != 0)
        return NULL;
    unsigned char *p = os_malloc(64);
    if (p) {
        memset(p, 0xa5, 64);
        unsigned char *q = os_realloc(p, 4096);
        if (q) {
            w->passed = q[0] == 0xa5 && q[63] == 0xa5 &&
                        !pthread_equal(w->parent, os_self_thread()) &&
                        os_thread_get_stack_boundary() != NULL &&
                        os_time_get_boot_us() != 0 && os_time_thread_cputime_us() != 0;
        }
        os_free(q ? q : p);
    }
    if (os_mutex_unlock(&w->lock) != 0)
        w->passed = 0;
    return NULL;
}

int main(void)
{
    CHECK(sizeof(void *) == 8);
    CHECK(wasm_runtime_init());
    CHECK(wasm_runtime_is_running_mode_supported(Mode_Interp));
    uint64_t before = os_time_get_boot_us();
    Worker w = {0};
    w.parent = os_self_thread();
    korp_tid child;
    CHECK(os_mutex_init(&w.lock) == 0);
    CHECK(os_thread_create(&child, check_worker, &w, 256 * 1024) == 0);
    CHECK(os_thread_join(child, NULL) == 0);
    CHECK(os_mutex_destroy(&w.lock) == 0);
    CHECK(w.passed && before > 0 && os_time_get_boot_us() > before);
    size_t size = (size_t)os_getpagesize();
    unsigned char *mem = os_mmap(NULL, size, MMAP_PROT_READ | MMAP_PROT_WRITE,
                                  MMAP_MAP_NONE, os_get_invalid_handle());
    CHECK(mem && mem != MAP_FAILED);
    mem[0] = 17;
    mem[size - 1] = 85;
    CHECK(mem[0] == 17 && mem[size - 1] == 85);
    os_munmap(mem, size);
    printf("Android API %d target, page %zu: worker, mutex, clocks, heap and mmap passed\n",
           __ANDROID_API__, size);

    char error[256] = {0};
    wasm_module_t module = wasm_runtime_load(module_bytes, sizeof module_bytes, error, sizeof error);
    if (!module) fprintf(stderr, "%s\n", error);
    CHECK(module);
    wasm_module_inst_t inst = wasm_runtime_instantiate(module, 128 * 1024, 0, error, sizeof error);
    if (!inst) fprintf(stderr, "%s\n", error);
    CHECK(inst && wasm_runtime_get_running_mode(inst) == Mode_Interp);
    wasm_exec_env_t env = wasm_runtime_create_exec_env(inst, 128 * 1024);
    CHECK(env);
    wasm_function_inst_t add = wasm_runtime_lookup_function(inst, "add");
    wasm_function_inst_t spin = wasm_runtime_lookup_function(inst, "spin");
    CHECK(add && spin);
    uint32_t arg = 35;
    wasm_runtime_set_instruction_count_limit(env, 1000);
    CHECK(wasm_runtime_call_wasm(env, add, 1, &arg) && arg == 42);
    CHECK(wasm_runtime_validate_app_addr(inst, 65535, 1));
    CHECK(!wasm_runtime_validate_app_addr(inst, 65535, 2));
    wasm_runtime_clear_exception(inst);
    wasm_runtime_set_instruction_count_limit(env, 1000);
    CHECK(!wasm_runtime_call_wasm(env, spin, 1, &arg));
    const char *why = wasm_runtime_get_exception(inst);
    CHECK(why && strstr(why, "instruction limit exceeded"));
    wasm_runtime_destroy_exec_env(env);
    wasm_runtime_deinstantiate(inst);
    wasm_runtime_unload(module);
    wasm_runtime_destroy();
    puts("Android WAMR probe passed: classic interpreter, 35+7=42, bounds and instruction limit");
    return 0;
}
