#pragma once

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <switch/kernel/condvar.h>

#define BH_HAS_DLFCN 0
#define BH_APPLET_PRESERVED_STACK_SIZE (32 * 1024)
#define BH_THREAD_DEFAULT_PRIORITY 0x2c
#define OS_THREAD_MUTEX_INITIALIZER { 0 }
// Leave os_thread_local_attribute undefined. WAMR keys C API stores by thread ID.
#define os_getpagesize() 4096

typedef uintptr_t korp_tid;
typedef korp_tid korp_thread;
typedef struct {
    bool recursive;
    union { Mutex plain; RMutex nested; };
} korp_mutex;
typedef CondVar korp_cond;

// WAMR declares extension APIs even in a VM-only build.
// No thread manager, shared memories, sockets, or WASI file descriptors.
typedef struct NxWamrRwLock korp_rwlock;
typedef struct NxWamrSem korp_sem;
typedef int os_file_handle;
typedef int os_raw_file_handle;
typedef void *os_dir_stream;

static inline os_file_handle os_get_invalid_handle(void)
{
    return -1;
}
