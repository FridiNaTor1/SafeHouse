#pragma once
// Wii U builds: the glibc <execinfo.h> the debug backtraces use (as platform/switch/include/execinfo.h). Empty.
inline int backtrace(void**, int) { return 0; }
inline char** backtrace_symbols(void* const*, int) { return nullptr; }
inline void backtrace_symbols_fd(void* const*, int, int) {}
