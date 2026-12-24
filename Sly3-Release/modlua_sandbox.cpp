#include "modlua_sandbox.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

// Called by the pattern matcher in Lua's string library (cmake/sly3-lua-limits.cmake adds the calls).
extern "C" void sly3_lua_charge(lua_State* vm, std::size_t work) { sly3mod::LuaSandbox::Charge(vm, work); }

namespace sly3mod {
namespace {

// Lua errors longjmp through these functions: no locals with destructors.

// Calls the original library function (upvalue 1) with the arguments on the stack.
int Forward(lua_State* vm)
{
    lua_pushvalue(vm, lua_upvalueindex(1));
    lua_insert(vm, 1);
    lua_call(vm, lua_gettop(vm) - 1, LUA_MULTRET);
    return lua_gettop(vm);
}

void ChargeRange(lua_State* vm, lua_Integer first, lua_Integer last)
{
    if (last < first) return;
    const auto count = static_cast<std::uint64_t>(last) - static_cast<std::uint64_t>(first);
    if (count >= static_cast<std::uint64_t>(LuaSandbox::kMaxTableRange)) luaL_error(vm, "table range too large");
    LuaSandbox::Charge(vm, static_cast<std::size_t>(count) + 1);
}

// A finalizer runs outside the limits, while the state is being closed too.
int SetMetatable(lua_State* vm)
{
    if (lua_istable(vm, 2)) {
        lua_pushliteral(vm, "__gc");
        if (lua_rawget(vm, 2) != LUA_TNIL) return luaL_error(vm, "__gc is not available");
        lua_pop(vm, 1);
    }
    return Forward(vm);
}

int TableConcat(lua_State* vm)
{
    luaL_checkany(vm, 1);
    const lua_Integer first = luaL_optinteger(vm, 3, 1);
    const lua_Integer last = lua_isnoneornil(vm, 4) ? luaL_len(vm, 1) : luaL_checkinteger(vm, 4);
    ChargeRange(vm, first, last);
    lua_settop(vm, 4);
    // The range that was checked is the one that is used: __len may answer differently the next time.
    lua_pushinteger(vm, last);
    lua_replace(vm, 4);
    return Forward(vm);
}

// table.insert(t, place, value) and table.remove(t, place) move everything after the place.
int TableShift(lua_State* vm)
{
    luaL_checktype(vm, 1, LUA_TTABLE);
    if (luaL_getmetafield(vm, 1, "__len") != LUA_TNIL) return luaL_error(vm, "not available for a table with __len");
    const bool insert = lua_toboolean(vm, lua_upvalueindex(2));
    if (lua_gettop(vm) == (insert ? 3 : 2)) ChargeRange(vm, luaL_checkinteger(vm, 2), luaL_len(vm, 1));
    return Forward(vm);
}

int TableMove(lua_State* vm)
{
    ChargeRange(vm, luaL_checkinteger(vm, 2), luaL_checkinteger(vm, 3));
    return Forward(vm);
}

int SortLess(lua_State* vm)
{
    std::size_t work = 16;
    if (lua_type(vm, 1) == LUA_TSTRING && lua_type(vm, 2) == LUA_TSTRING)
        work += std::min(lua_rawlen(vm, 1), lua_rawlen(vm, 2)) / 16;
    LuaSandbox::Charge(vm, work);
    lua_settop(vm, 2);
    if (lua_isnil(vm, lua_upvalueindex(1))) {
        lua_pushboolean(vm, lua_compare(vm, 1, 2, LUA_OPLT));
        return 1;
    }
    lua_pushvalue(vm, lua_upvalueindex(1));
    lua_insert(vm, 1);
    lua_call(vm, 2, 1);
    return 1;
}

int TableSort(lua_State* vm)
{
    luaL_checktype(vm, 1, LUA_TTABLE);
    if (!lua_isnoneornil(vm, 2)) luaL_checktype(vm, 2, LUA_TFUNCTION);
    if (luaL_getmetafield(vm, 1, "__len") != LUA_TNIL) return luaL_error(vm, "not available for a table with __len");
    ChargeRange(vm, 1, luaL_len(vm, 1));
    lua_settop(vm, 2);
    lua_pushcclosure(vm, SortLess, 1);
    return Forward(vm);
}

int StringRep(lua_State* vm)
{
    std::size_t text = 0, separator = 0;
    luaL_checklstring(vm, 1, &text);
    luaL_checkinteger(vm, 2);
    luaL_optlstring(vm, 3, "", &separator);
    if (!text && !separator) {
        lua_pushliteral(vm, "");
        return 1;
    }
    return Forward(vm);
}

void Wrap(lua_State* vm, const char* library, const char* name, lua_CFunction wrapper, bool option = false)
{
    lua_getglobal(vm, library);
    lua_getfield(vm, -1, name);
    lua_pushboolean(vm, option);
    lua_pushcclosure(vm, wrapper, 2);
    lua_setfield(vm, -2, name);
    lua_pop(vm, 1);
}

void DefaultHook(lua_State* vm, lua_Debug*) { LuaSandbox::CountHook(vm); }

} // namespace

void* LuaSandbox::Allocate(void* context, void* pointer, std::size_t oldSize, std::size_t newSize)
{
    auto& sandbox = *static_cast<LuaSandbox*>(context);
    if (!pointer) oldSize = 0;
    const auto remaining = sandbox.allocated - oldSize;
    if (!newSize) {
        std::free(pointer);
        sandbox.allocated = remaining;
        return nullptr;
    }
    if (newSize > kMemoryLimit - remaining) return nullptr;
    void* resized = std::realloc(pointer, newSize);
    if (resized) sandbox.allocated = remaining + newSize;
    return resized;
}

LuaSandbox& LuaSandbox::Of(lua_State* vm)
{
    void* context = nullptr;
    lua_getallocf(vm, &context);
    return *static_cast<LuaSandbox*>(context);
}

void LuaSandbox::Charge(lua_State* vm, std::size_t amount)
{
    auto& sandbox = Of(vm);
    if (amount >= kWorkPerInstruction * kInstructionLimit) luaL_error(vm, "instruction budget exceeded");
    sandbox.work += amount;
    if (sandbox.work < kWorkPerInstruction * kInstructionStep) return;
    sandbox.instructions += static_cast<int>(sandbox.work / kWorkPerInstruction) - kInstructionStep;
    sandbox.work = 0;
    CountHook(vm);
}

void LuaSandbox::CountHook(lua_State* vm)
{
    auto& sandbox = Of(vm);
    sandbox.instructions += kInstructionStep;
    if (sandbox.instructions >= kInstructionLimit) luaL_error(vm, "instruction budget exceeded");
    if (std::chrono::steady_clock::now() >= sandbox.deadline) luaL_error(vm, "time budget exceeded");
}

bool LuaSandbox::Open()
{
    state.reset(lua_newstate(Allocate, this));
    return state != nullptr;
}

void LuaSandbox::OpenLibraries(lua_State* vm)
{
    luaL_requiref(vm, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(vm, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(vm, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(vm, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(vm, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_settop(vm, 0);
    // The host reads only the entry source. Error-catching and coroutine libs cannot intercept the budget hook.
    const char* removed[] = {"load", "loadfile", "dofile", "pcall", "xpcall", "collectgarbage", "print", "warn"};
    for (const char* name : removed) {
        lua_pushnil(vm);
        lua_setglobal(vm, name);
    }
    Wrap(vm, LUA_GNAME, "setmetatable", SetMetatable);
    Wrap(vm, LUA_TABLIBNAME, "concat", TableConcat);
    Wrap(vm, LUA_TABLIBNAME, "insert", TableShift, true);
    Wrap(vm, LUA_TABLIBNAME, "remove", TableShift);
    Wrap(vm, LUA_TABLIBNAME, "move", TableMove);
    Wrap(vm, LUA_TABLIBNAME, "sort", TableSort);
    Wrap(vm, LUA_STRLIBNAME, "rep", StringRep);
}

bool LuaSandbox::Call(lua_CFunction action, int results, std::string& error, lua_Hook hook, int mask)
{
    auto* const vm = state.get();
    instructions = 0;
    work = 0;
    deadline = std::chrono::steady_clock::now() + kTimeLimit;
    lua_sethook(vm, hook ? hook : DefaultHook, LUA_MASKCOUNT | mask, kInstructionStep);
    lua_pushcfunction(vm, action);
    const int status = lua_pcall(vm, 0, results, 0);
    lua_sethook(vm, nullptr, 0, 0);
    if (status == LUA_OK) return true;
    // Only a string is read. Converting another value allocates, and out here a failed allocation ends the program.
    std::size_t length = 0;
    const char* text = lua_type(vm, -1) == LUA_TSTRING ? lua_tolstring(vm, -1, &length) : nullptr;
    error = text ? std::string(text, std::min<std::size_t>(length, 240)) : "script raised an error";
    std::replace_if(error.begin(), error.end(), [](unsigned char ch) { return ch < ' ' || ch == 127; }, ' ');
    lua_settop(vm, 0);
    return false;
}

} // namespace sly3mod
