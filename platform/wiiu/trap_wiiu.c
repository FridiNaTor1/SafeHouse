// cane_wiiu_trap: __builtin_trap() on the Wii U (include/cane_wiiu_prelude.h).
#include <coreinit/debug.h>
#include <stdio.h>

void cane_wiiu_trap(void)
{
    fprintf(stderr, "trap at %p\n", __builtin_return_address(0));
    fflush(stderr);
    OSFatal("Sly 2: trap (see log-err.txt)");
    for (;;) {}
}
