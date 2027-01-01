// Every file call on the SD card goes straight to the system, past Aroma.
//
// Aroma's content redirection replaces the first instruction of the system's file functions with a
// jump to its own code. That code allocates from a heap that all Aroma modules and plugins share,
// with interrupts off, and the lock of that heap is sometimes never released: the next file call then
// stops its core for good and the console freezes (picture still, sound buzzing).
//
// The linker sends all calls here (--wrap, see wiiu/Makefile), also those of the C library. For paths
// on the SD card the replaced instruction is run here and the system function continues after it. All
// other paths (/vol/content, /vol/save) keep the normal way, since redirection may be needed there.
// A function is only entered directly when its code is exactly the expected one. fsahooked.txt
// beside the game data switches it all off. From the Simpsons port; first proven in the Scooby port.
#include <coreinit/dynload.h>
#include <coreinit/filesystem.h>
#include <coreinit/filesystem_fsa.h>
#include <coreinit/title.h>
#include <nn/save.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" void sly2WiiUTrace(const char* message);

#define FSA_FUNCTIONS(X) \
    X(FSAOpenFileEx, "stwu 1,-48(1)", 0x9421FFD0u, 0x7C0802A6u, 0xBF010010u) \
    X(FSACloseFile, "mflr 0", 0x7C0802A6u, 0x9421FFE8u, 0x93C10010u) \
    X(FSAGetStatFile, "mflr 0", 0x7C0802A6u, 0x9421FFE0u, 0x93810010u) \
    X(FSAGetStat, "mr 6,5", 0x7CA62B78u, 0x38A00005u, 0x4BFFFC78u) \
    X(FSAReadFile, "stwu 1,-40(1)", 0x9421FFD8u, 0x7C0802A6u, 0xBF21000Cu) \
    X(FSAWriteFile, "stwu 1,-40(1)", 0x9421FFD8u, 0x7C0802A6u, 0xBF21000Cu) \
    X(FSASetPosFile, "mflr 0", 0x7C0802A6u, 0x9421FFE0u, 0x93C10018u) \
    X(FSAFlushFile, "mflr 0", 0x7C0802A6u, 0x9421FFE8u, 0x93C10010u) \
    X(FSATruncateFile, "mflr 0", 0x7C0802A6u, 0x9421FFE8u, 0x93C10010u) \
    X(FSAOpenDir, "mflr 0", 0x7C0802A6u, 0x9421FFE0u, 0x93810010u) \
    X(FSAReadDir, "mflr 0", 0x7C0802A6u, 0x9421FFE0u, 0x93810010u) \
    X(FSACloseDir, "mflr 0", 0x7C0802A6u, 0x9421FFE8u, 0x93C10010u) \
    X(FSAMakeDir, "mflr 0", 0x7C0802A6u, 0x9421FFE0u, 0x93C10018u) \
    X(FSARemove, "mflr 0", 0x7C0802A6u, 0x9421FFE8u, 0x93C10010u) \
    X(FSARename, "mflr 0", 0x7C0802A6u, 0x9421FFE0u, 0x93C10018u)

// g_body_X: the second instruction of system function X. direct_X: runs the first one, goes on there.
#define X(name, first, w0, w1, w2) \
    extern "C" { uint32_t g_body_##name = 0; decltype(name) __real_##name; decltype(name) direct_##name; decltype(name) __wrap_##name; } \
    __asm__(".section .text\n.align 2\n.globl direct_" #name "\n.type direct_" #name ",@function\ndirect_" #name ":\n" \
            "  lis 12,g_body_" #name "@ha\n  lwz 12,g_body_" #name "@l(12)\n  mtctr 12\n  " first "\n  bctr\n");
FSA_FUNCTIONS(X)
#undef X

namespace {
std::atomic<uint32_t> g_state{0};  // 0 not looked yet, 1 looking, 2 direct, 3 normal calls

// The first file call is the one that opens the log, so the result is kept and logged afterwards.
char g_note[160] = "fsa: not looked yet";
void Note(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    std::vsnprintf(g_note, sizeof(g_note), format, args);
    va_end(args);
}

struct Function { const char* name; uint32_t* body; uint32_t words[3]; };
const Function kFunctions[] = {
#define X(name, first, w0, w1, w2) {#name, &g_body_##name, {w0, w1, w2}},
    FSA_FUNCTIONS(X)
#undef X
};

bool Find()
{
    // Still state 1 here, so this open takes the normal way.
    if (const int fd = open("fs:/vol/external01/wiiu/sly2/fsahooked.txt", O_RDONLY); fd >= 0) {
        close(fd);
        Note("fsa: fsahooked.txt found, normal calls");
        return false;
    }
    OSDynLoad_Module module = nullptr;
    if (OSDynLoad_Acquire("coreinit.rpl", &module) != OS_DYNLOAD_OK) { Note("fsa: no coreinit, normal calls"); return false; }
    unsigned hooked = 0;
    for (const Function& f : kFunctions) {
        void* address = nullptr;
        if (OSDynLoad_FindExport(module, OS_DYNLOAD_EXPORT_FUNC, f.name, &address) != OS_DYNLOAD_OK || address == nullptr) {
            Note("fsa: %s not found, normal calls", f.name);
            return false;
        }
        const auto* code = static_cast<const uint32_t*>(address);
        const bool replaced = code[0] != f.words[0];
        // The first word is the original or a jump; anything else is code we do not know.
        if ((replaced && (code[0] >> 26) != 18u) || code[1] != f.words[1] || code[2] != f.words[2]) {
            Note("fsa: %s is %08X %08X %08X, not known, normal calls", f.name, static_cast<unsigned>(code[0]),
                          static_cast<unsigned>(code[1]), static_cast<unsigned>(code[2]));
            return false;
        }
        hooked += replaced;
        *f.body = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(code + 1));
    }
    Note("fsa: SD card calls go straight to the system (%u of %u functions were hooked)", hooked,
                  static_cast<unsigned>(sizeof(kFunctions) / sizeof(kFunctions[0])));
    return true;
}

// Find() itself opens a flag file: calls made meanwhile take the normal way.
bool Direct()
{
    uint32_t state = g_state.load(std::memory_order_acquire);
    if (state == 0) {
        if (!g_state.compare_exchange_strong(state, 1u)) return state == 2u;
        state = Find() ? 2u : 3u;
        g_state.store(state, std::memory_order_release);
    }
    return state == 2u;
}

// The same program runs as a WUHB (everything on the SD card) and as an installed title (the disc in /vol/content, the
// saves in the title's own save area /vol/save/common; as the Scooby and Simpsons ports).
bool g_fInstalled = false, g_fSaveNormal = false;
bool OnSd(const char* path)
{
    return path != nullptr && (std::strncmp(path, "/vol/external01", 15) == 0 ||
                               (g_fInstalled && (std::strncmp(path, "/vol/content", 12) == 0 ||
                                                 (!g_fSaveNormal && std::strncmp(path, "/vol/save", 9) == 0)))) && Direct();
}
// What is written in the save area is only kept after a flush: g_fSaveDirty asks for one (wiiu_runtime.cpp MainLoop).
std::atomic<bool> g_fSaveDirty{false};
FSClient g_saveClient;
FSCmdBlock g_saveCommand;
bool g_fSaveFs = false;
FSAClientHandle g_saveFsa = -1;
void NoteSave(const char* path, const char* mode)
{
    if (g_fInstalled && path && std::strncmp(path, "/vol/save", 9) == 0 && (!mode || std::strpbrk(mode, "wa+"))) g_fSaveDirty = true;
}

// Handles opened past Aroma. A handle that finds no room is used the normal way, which passes it on.
struct Handles {
    std::atomic<uint32_t> slot[64] = {};
    void Add(uint32_t handle)
    {
        for (auto& s : slot) { uint32_t empty = 0; if (s.compare_exchange_strong(empty, handle)) return; }
    }
    bool Has(uint32_t handle) const
    {
        if (handle == 0) return false;
        for (const auto& s : slot) if (s.load(std::memory_order_acquire) == handle) return true;
        return false;
    }
    // Before the close: afterwards the system may give the same number to another thread.
    bool Take(uint32_t handle)
    {
        if (handle == 0) return false;
        for (auto& s : slot) { uint32_t same = handle; if (s.compare_exchange_strong(same, 0u)) return true; }
        return false;
    }
};
Handles g_files, g_dirs;
}  // namespace

extern "C" unsigned sly2WiiUAtomicPad();
extern "C" void sly2WiiUFsaReport()
{
    sly2WiiUTrace(g_note);
    sly2WiiUTrace(sly2WiiUAtomicPad() ? "atomics: dcbst before stwcx. is in place" : "atomics: NOT patched");
}

extern "C" {
FSError __wrap_FSAOpenFileEx(FSAClientHandle client, const char* path, const char* mode, FSMode createMode,
                             FSOpenFileFlags flags, uint32_t preallocSize, FSAFileHandle* handle)
{
    NoteSave(path, mode);
    if (!OnSd(path)) return __real_FSAOpenFileEx(client, path, mode, createMode, flags, preallocSize, handle);
    const FSError result = direct_FSAOpenFileEx(client, path, mode, createMode, flags, preallocSize, handle);
    if (result >= 0) g_files.Add(static_cast<uint32_t>(*handle));
    return result;
}
FSError __wrap_FSACloseFile(FSAClientHandle client, FSAFileHandle file)
{
    return g_files.Take(static_cast<uint32_t>(file)) ? direct_FSACloseFile(client, file) : __real_FSACloseFile(client, file);
}
FSError __wrap_FSAGetStatFile(FSAClientHandle client, FSAFileHandle file, FSAStat* stat)
{
    return g_files.Has(static_cast<uint32_t>(file)) ? direct_FSAGetStatFile(client, file, stat) : __real_FSAGetStatFile(client, file, stat);
}
FSError __wrap_FSAGetStat(FSAClientHandle client, const char* path, FSAStat* stat)
{
    return OnSd(path) ? direct_FSAGetStat(client, path, stat) : __real_FSAGetStat(client, path, stat);
}
FSError __wrap_FSAReadFile(FSAClientHandle client, void* buffer, uint32_t size, uint32_t count, FSAFileHandle file, uint32_t flags)
{
    return g_files.Has(static_cast<uint32_t>(file)) ? direct_FSAReadFile(client, buffer, size, count, file, flags)
                                                    : __real_FSAReadFile(client, buffer, size, count, file, flags);
}
FSError __wrap_FSAWriteFile(FSAClientHandle client, void* buffer, uint32_t size, uint32_t count, FSAFileHandle file, uint32_t flags)
{
    return g_files.Has(static_cast<uint32_t>(file)) ? direct_FSAWriteFile(client, buffer, size, count, file, flags)
                                                    : __real_FSAWriteFile(client, buffer, size, count, file, flags);
}
FSError __wrap_FSASetPosFile(FSAClientHandle client, FSAFileHandle file, uint32_t position)
{
    return g_files.Has(static_cast<uint32_t>(file)) ? direct_FSASetPosFile(client, file, position) : __real_FSASetPosFile(client, file, position);
}
FSError __wrap_FSAFlushFile(FSAClientHandle client, FSAFileHandle file)
{
    return g_files.Has(static_cast<uint32_t>(file)) ? direct_FSAFlushFile(client, file) : __real_FSAFlushFile(client, file);
}
FSError __wrap_FSATruncateFile(FSAClientHandle client, FSAFileHandle file)
{
    return g_files.Has(static_cast<uint32_t>(file)) ? direct_FSATruncateFile(client, file) : __real_FSATruncateFile(client, file);
}
FSError __wrap_FSAOpenDir(FSAClientHandle client, const char* path, FSADirectoryHandle* handle)
{
    if (!OnSd(path)) return __real_FSAOpenDir(client, path, handle);
    const FSError result = direct_FSAOpenDir(client, path, handle);
    if (result >= 0) g_dirs.Add(static_cast<uint32_t>(*handle));
    return result;
}
FSError __wrap_FSAReadDir(FSAClientHandle client, FSADirectoryHandle dir, FSADirectoryEntry* entry)
{
    return g_dirs.Has(static_cast<uint32_t>(dir)) ? direct_FSAReadDir(client, dir, entry) : __real_FSAReadDir(client, dir, entry);
}
FSError __wrap_FSACloseDir(FSAClientHandle client, FSADirectoryHandle dir)
{
    return g_dirs.Take(static_cast<uint32_t>(dir)) ? direct_FSACloseDir(client, dir) : __real_FSACloseDir(client, dir);
}
FSError __wrap_FSAMakeDir(FSAClientHandle client, const char* path, FSMode mode)
{
    return OnSd(path) ? direct_FSAMakeDir(client, path, mode) : __real_FSAMakeDir(client, path, mode);
}
FSError __wrap_FSARemove(FSAClientHandle client, const char* path)
{
    NoteSave(path, nullptr);
    return OnSd(path) ? direct_FSARemove(client, path) : __real_FSARemove(client, path);
}
FSError __wrap_FSARename(FSAClientHandle client, const char* from, const char* to)
{
    NoteSave(to, nullptr);
    return OnSd(from) && OnSd(to) ? direct_FSARename(client, from, to) : __real_FSARename(client, from, to);
}
}

extern "C" bool sly2WiiUInstalled()
{
    static const bool s_f = OSGetTitleID() == 0x0005000010F100F2ull;
    g_fInstalled = s_f;
    return s_f;
}
extern "C" bool sly2WiiUSaveDirty() { return g_fSaveDirty; }
extern "C" int sly2WiiUFlushSaves()   // (0, or the last error)
{
    g_fSaveDirty = false;
    int error = -1;
    if (g_fSaveFs) error = SAVEFlushQuota(&g_saveClient, &g_saveCommand, 0xFF, FS_ERROR_FLAG_ALL);
    if (error != 0 && g_saveFsa >= 0) error = FSAFlushQuota(g_saveFsa, "/vol/save/common");
    return error;
}
namespace
{
// (judged by writing, flushing and reading a small file, not by the set-up calls' answers: the Simpsons port's build 153)
bool SaveAreaWorks()
{
    static const char s_szName[] = "fs:/vol/save/common/test.tmp";
    static const char s_szText[] = "sly2";
    std::FILE* f = std::fopen(s_szName, "wb");
    if (!f) return false;
    const bool fWritten = std::fwrite(s_szText, 1, sizeof(s_szText), f) == sizeof(s_szText);
    if (std::fclose(f) != 0 || !fWritten) return std::remove(s_szName), false;
    const int flushed = sly2WiiUFlushSaves();
    char ach[sizeof(s_szText)] = {};
    f = std::fopen(s_szName, "rb");
    const bool fSame = f && std::fread(ach, 1, sizeof(ach), f) == sizeof(ach) && std::memcmp(ach, s_szText, sizeof(ach)) == 0;
    if (f) std::fclose(f);
    std::remove(s_szName);
    return fSame && flushed == 0;
}
bool CopyFile(const std::string& from, const std::string& to)
{
    std::FILE* in = std::fopen(from.c_str(), "rb");
    if (!in) return false;
    std::string s;
    char ach[4096];
    for (size_t c; (c = std::fread(ach, 1, sizeof(ach), in)) != 0 && s.size() < (1u << 20);) s.append(ach, c);
    const bool fRead = !std::ferror(in) && !s.empty();
    std::fclose(in);
    std::FILE* out = fRead ? std::fopen(to.c_str(), "wb") : nullptr;
    if (!out) return false;
    const bool fWritten = std::fwrite(s.data(), 1, s.size(), out) == s.size();
    if (std::fclose(out) == 0 && fWritten) return true;
    std::remove(to.c_str());
    return false;
}
}  // namespace
// Opens the title's save area; the first time, the WUHB's saves and settings on the SD card (left as they are) are
// copied in. False: no save area (the saves then go to the SD card).
extern "C" bool sly2WiiUOpenSaveArea(char* szNote, size_t cch)
{
    FSInit();   // (FSAddClient needs it; the C library starts FSA alone)
    const int init = SAVEInit(), common = SAVEInitCommonSaveDir();
    mkdir("fs:/vol/save/common", 0777);
    const int added = FSAddClient(&g_saveClient, FS_ERROR_FLAG_ALL);
    g_fSaveFs = added == FS_STATUS_OK;
    if (g_fSaveFs) FSInitCmdBlock(&g_saveCommand);
    else g_saveFsa = FSAAddClient(nullptr);
    bool f = SaveAreaWorks();
    if (!f) g_fSaveNormal = true, f = SaveAreaWorks();
    int cCopied = 0;
    struct stat st{};
    if (f && stat("fs:/vol/save/common/user", &st) != 0)
    {
        const std::string to = "fs:/vol/save/common/user", from = "fs:/vol/external01/wiiu/sly2/user";
        mkdir(to.c_str(), 0777);
        mkdir((to + "/Saves").c_str(), 0777);
        for (const char* sz : {"/Settings.ini", "/Saves/save1", "/Saves/save2", "/Saves/save3", "/Saves/newest.txt"}) cCopied += CopyFile(from + sz, to + sz);
        sly2WiiUFlushSaves();
    }
    std::snprintf(szNote, cch, "save area: %s (SAVEInit %d, common folder %d, FSAddClient %d%s), %d files copied from the SD card",
                  f ? "in use" : "NOT available", init, common, added, g_fSaveNormal ? ", normal calls" : "", cCopied);
    return f;
}
