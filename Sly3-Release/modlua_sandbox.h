#pragma once
// The restricted Lua state a Sly 3 script package runs in: which library functions exist, and the memory, instruction
// and time limits. Scripts come from other players, so nothing here may trust the source.

#include <chrono>
#include <climits>
#include <cstddef>
#include <memory>
#include <string>

// The Switch toolchain's <limits.h> has these for C only, and Lua's headers need them.
#ifndef LLONG_MAX
#define LLONG_MAX __LONG_LONG_MAX__
#define LLONG_MIN (-LLONG_MAX - 1LL)
#define ULLONG_MAX (LLONG_MAX * 2ULL + 1ULL)
#endif

extern "C" {
#include <lua.h>
}

namespace sly3mod {

struct LuaSandbox {
    static constexpr std::size_t kMemoryLimit = 2 * 1024 * 1024;
    static constexpr int kInstructionStep = 100;
    static constexpr int kInstructionLimit = 100000;
    // The library's own loops (patterns, table ranges, sorting) run no Lua instructions. They charge work units.
    static constexpr std::size_t kWorkPerInstruction = 16;
    static constexpr lua_Integer kMaxTableRange = 65536;
    static constexpr auto kTimeLimit = std::chrono::milliseconds(250);

    LuaSandbox() = default;
    LuaSandbox(const LuaSandbox&) = delete;
    LuaSandbox& operator=(const LuaSandbox&) = delete;

    // False if there is no memory for the state.
    bool Open();
    // Runs `action` protected, with fresh budgets. On false the stack is empty and `error` holds a printable reason.
    bool Call(lua_CFunction action, int results, std::string& error, lua_Hook hook = nullptr, int mask = 0);
    // For the start of an action: the allowed libraries, without the functions that load code or catch errors.
    static void OpenLibraries(lua_State* vm);
    static LuaSandbox& Of(lua_State* vm);
    // Raise a Lua error once a budget is used up.
    static void Charge(lua_State* vm, std::size_t work);
    static void CountHook(lua_State* vm);

    lua_State* vm() const { return state.get(); }
    void Close() { state.reset(); }

    void* user = nullptr;
    // Time spent waiting for a developer's debugger does not count.
    std::chrono::steady_clock::time_point deadline{};

private:
    static void* Allocate(void* context, void* pointer, std::size_t oldSize, std::size_t newSize);
    std::size_t allocated = 0;
    std::size_t work = 0;
    int instructions = 0;
    std::unique_ptr<lua_State, decltype(&lua_close)> state{nullptr, lua_close};
};

} // namespace sly3mod
