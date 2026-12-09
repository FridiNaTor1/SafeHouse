#pragma once
// Windows builds (notes/WINDOWS.md): force-included into every Hackpack engine / Bentley-Release source (engine.cmake). <windows.h>
// comes in through the shared platform headers in some files and not others; its 16-bit era `near` / `far` macros
// (empty) break the engine's variables and functions of those names. Included once here first, with the macros
// removed: its include guard keeps the later includes from defining them again, and every file sees the same names.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef near
#undef far
#endif
