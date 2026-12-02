#pragma once
// Ape: the Hackpack's engine core (Sanzaru's "Ape", the PS3 executable's 0x3b5000-0x474000), ported. Shared basics:
// the name hash, the boot trace and logging. Bentley-Release/notes/ENGINE.md has the map EBOOT address -> our function.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace ape {

// Xmb_HashName (EBOOT 0x434a58, 717 callers): h = h*31 + c over the bytes, a-z upper-cased, bytes signed (the PPU's
// char). Hashes XMB element / attribute names, string values, tuning keys, level names, GUI node names.
constexpr uint32_t HashName(std::string_view s) {
    uint32_t h = 0;
    for (char ch : s) {
        int c = static_cast<signed char>(ch);
        if (c > '`' && c < '{') c -= 0x20;
        h = h * 31u + static_cast<uint32_t>(c);
    }
    return h;
}
static_assert(HashName("Name") == 0x0024728bu, "Xmb_HashName");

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
