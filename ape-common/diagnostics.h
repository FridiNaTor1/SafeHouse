#pragma once
// Ape name hashing, logging and boot traces.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "name_hash.h"

namespace ape {

// ---------------------------------------------------------------- boot trace
// --boot-trace FILE: one line per key call, in call order, in the same terms as an hp_ref PPU trace of the original
// (tools/hackpack/routes/boot_trace.json), so tools/hackpack/hp_boot_compare.py can line the two up:
//   <fn> [<arg>...]          e.g. "ApeFile_Open Scripts/Tuning.xmb rb"
// Off unless the option is given; costs one branch per call otherwise.
void TraceOpen(const char* path);
void TraceClose();
bool TraceOn();
void TraceCall(const char* fn, const char* fmt = nullptr, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

// Ape's debug print (the original's ApeStr_Format + debug output: kept for messages it prints on error)
void Log(const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

} // namespace ape
