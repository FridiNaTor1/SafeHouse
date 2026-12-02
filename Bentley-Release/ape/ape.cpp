#include "ape.h"

#include <mutex>

namespace ape {

namespace {
std::FILE* g_trace = nullptr;
std::mutex g_traceLock;   // (the loading-screen thread traces too)
}

void TraceOpen(const char* path) {
    g_trace = std::fopen(path, "w");
    if (!g_trace) std::fprintf(stderr, "Bentley-Release: cannot write the boot trace %s\n", path);
}
void TraceClose() {
    if (g_trace) std::fclose(g_trace);
    g_trace = nullptr;
}
bool TraceOn() { return g_trace != nullptr; }

void TraceCall(const char* fn, const char* fmt, ...) {
    if (!g_trace) return;
    std::lock_guard<std::mutex> lock(g_traceLock);
    std::fputs(fn, g_trace);
    if (fmt) {
        std::fputc(' ', g_trace);
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(g_trace, fmt, ap);
        va_end(ap);
    }
    std::fputc('\n', g_trace);
    std::fflush(g_trace);
}

void Log(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::fputs("[ape] ", stderr);
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    va_end(ap);
}

} // namespace ape
