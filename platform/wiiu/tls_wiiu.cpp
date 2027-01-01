// See platform/cane_tls.h: each thread's table of CANE_TLS variables, in its OSThread's specific slot 0.
#include "../cane_tls.h"

#include <coreinit/thread.h>

cane::tls::TABLE& cane::tls::Current()
{
    void* p = OSGetThreadSpecific(OS_THREAD_SPECIFIC_0);
    if (!p)
    {
        p = new TABLE;
        OSSetThreadSpecific(OS_THREAD_SPECIFIC_0, p);
    }
    return *static_cast<TABLE*>(p);
}
