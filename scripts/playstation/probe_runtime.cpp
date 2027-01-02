// Runtime glue for the stand-alone OpenOrbis display test, never a desktop target.
#include <orbis/libkernel.h>
#include <pthread.h>
#include <cstdio>
#include <cstdlib>

extern "C" void ps4_boot_trace(const char* line)
{
    if (line) std::fprintf(stderr, "%s\n", line);
}

extern "C" void ps4_boost_thread()
{
    // Match PS4 Kit's submit-thread default, without lowering an existing priority.
    auto self = scePthreadSelf();
    int32_t priority = 0;
    if (scePthreadGetprio(self, &priority) == 0 && priority > 650)
        scePthreadSetprio(self, 650);
}

namespace {
struct Destructor {
    void (*fn)(void*);
    void* arg;
    Destructor* next;
};
pthread_key_t key;
pthread_once_t once = PTHREAD_ONCE_INIT;
int keyError = -1;

// POSIX clears the key before this callback. Restore the rest of the stack
// before calling user code, so a destructor can register a new one in turn.
void drain(void* value)
{
    auto* entry = static_cast<Destructor*>(value);
    while (entry) {
        if (pthread_setspecific(key, entry->next) != 0) std::abort();
        entry->fn(entry->arg);
        std::free(entry);
        entry = static_cast<Destructor*>(pthread_getspecific(key));
    }
}
void createKey() { keyError = pthread_key_create(&key, drain); }
}

// The probe is statically linked and never unloads a module.
extern "C" int __cxa_thread_atexit_impl(void (*fn)(void*), void* arg, void*)
{
    if (!fn || pthread_once(&once, createKey) != 0 || keyError != 0) return -1;
    auto* entry = static_cast<Destructor*>(std::malloc(sizeof(Destructor)));
    if (!entry) return -1;
    *entry = {fn, arg, static_cast<Destructor*>(pthread_getspecific(key))};
    if (pthread_setspecific(key, entry) == 0) return 0;
    std::free(entry);
    return -1;
}
