// Script packages come from other players: each of these must be stopped, quickly, and with an error text; what a normal
// script uses must work.
#include "../modlua_sandbox.h"

#include <chrono>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

extern "C" {
#include <lauxlib.h>
}

namespace {

struct Request {
    std::string_view source;
    int callback = LUA_NOREF;
};

int Load(lua_State* vm)
{
    auto& request = *static_cast<Request*>(sly3mod::LuaSandbox::Of(vm).user);
    sly3mod::LuaSandbox::OpenLibraries(vm);
    if (luaL_loadbufferx(vm, request.source.data(), request.source.size(), "@test", "t") != LUA_OK) return lua_error(vm);
    lua_call(vm, 0, 1);
    return 1;
}

int failures = 0;

// The script's result, or nothing with `error` set.
std::optional<std::string> Run(std::string_view source, std::string& error)
{
    using namespace std::chrono;
    const auto start = steady_clock::now();
    std::optional<std::string> result;
    {
        Request request{source};
        sly3mod::LuaSandbox lua;
        lua.user = &request;
        if (!lua.Open()) { error = "no state"; return {}; }
        if (lua.Call(Load, 1, error)) {
            const char* text = lua_type(lua.vm(), -1) == LUA_TSTRING ? lua_tostring(lua.vm(), -1) : "";
            result = text;
        }
    } // closing the state is part of the time
    const auto spent = duration_cast<milliseconds>(steady_clock::now() - start).count();
    if (spent > 3000) {
        ++failures;
        std::fprintf(stderr, "FAIL took %lld ms: %.*s\n", static_cast<long long>(spent), int(source.size()), source.data());
    }
    return result;
}

void Works(std::string_view source, std::string_view expected)
{
    std::string error;
    const auto result = Run(source, error);
    if (result == expected) return;
    ++failures;
    std::fprintf(stderr, "FAIL expected '%.*s', got '%s' (%s): %.*s\n", int(expected.size()), expected.data(),
        result ? result->c_str() : "", error.c_str(), int(source.size()), source.data());
}

void Stopped(std::string_view source, std::string_view reason)
{
    std::string error;
    if (!Run(source, error) && error.find(reason) != error.npos) return;
    ++failures;
    std::fprintf(stderr, "FAIL expected error '%.*s', got '%s': %.*s\n", int(reason.size()), reason.data(),
        error.c_str(), int(source.size()), source.data());
}

} // namespace

int main()
{
    // Nothing that reaches files, other code, or the error handling.
    for (const char* name : {"io", "os", "package", "require", "debug", "coroutine", "load", "loadstring", "loadfile", "dofile",
                             "pcall", "xpcall", "collectgarbage", "print", "warn"})
        Works(std::string("return type(") + name + ")", "nil");
    Stopped("\x1bLua", "attempt to load a binary chunk");

    // Memory and instructions.
    Stopped("while true do end", "instruction budget");
    Stopped("local t = {} for i = 1, 1e9 do t[i] = i end", "budget");
    Stopped("return ('x'):rep(1 << 40)", "");
    Stopped("local s = 'x' while true do s = s .. s end", "not enough memory");
    Stopped("local function f() return f() + 1 end return f()", "");

    // Finalizers run after the limits ended.
    Stopped("setmetatable({}, {__gc = function() while true do end end})", "__gc");
    Stopped("setmetatable({}, {__gc = true})", "__gc");
    Works("local m = {} setmetatable({}, m) m.__gc = function() while true do end end return 'later'", "later");
    Stopped("local x <close> = setmetatable({}, {__close = function() while true do end end}) while true do end", "budget");

    // One library call with a very long loop.
    Stopped("return (('a'):rep(60)):find(('a?'):rep(60) .. ('a'):rep(60) .. 'b')", "budget");
    Stopped("return (('a'):rep(400000)):find(('.-'):rep(20) .. 'b')", "budget");
    Stopped("return (('a'):rep(400000)):match('(a*)%1b')", "budget");
    Stopped("return (('x'):rep(900000)):find('%bxy')", "budget");
    Stopped("return (('a'):rep(400000)):gsub('[' .. ('b'):rep(400000) .. ']', '')", "budget");
    Stopped("return (('a'):rep(400000)):gsub('%f[' .. ('b'):rep(400000) .. ']', '')", "budget");
    Stopped("for _ in (('a'):rep(400000)):gmatch('a-b') do end", "budget");
    Stopped("return (('a'):rep(900000)):find(('a'):rep(400000) .. 'b', 1, true)", "budget");
    Stopped("table.move({}, 1, 1 << 53, 2)", "range too large");
    Stopped("table.move({}, math.mininteger, math.maxinteger, 2)", "");
    Stopped("table.concat(setmetatable({}, {__len = function() return 1 << 53 end, __index = getmetatable, __metatable = ''}))",
        "range too large");
    Stopped("table.concat({}, '', 1, 1 << 53)", "range too large");
    Stopped("local n = 0 table.concat(setmetatable({}, {__len = function() n = n + 1 return n > 1 and 1 << 53 or 1 end, "
        "__index = getmetatable, __metatable = ''})) error('one')", "one");
    Stopped("table.insert(setmetatable({}, {__len = function() return 1 << 53 end}), 1, 1)", "__len");
    Stopped("table.remove(setmetatable({}, {__len = function() return 1 << 53 end}), 1)", "__len");
    Stopped("table.sort(setmetatable({}, {__len = function() return 1 << 30 end}))", "__len");
    Stopped("local a, b, t = ('a'):rep(300000) .. 'x', ('a'):rep(300000) .. 'y', {} "
        "for i = 1, 5000 do t[i] = i % 2 == 0 and a or b end table.sort(t)", "budget");
    Works("return (''):rep(1 << 60) .. '.'", ".");

    // An error that is no string is not converted: that would allocate outside the protected call.
    Stopped("error(1.5)", "script raised an error");
    Stopped("error({})", "script raised an error");
    Stopped("error()", "script raised an error");
    Stopped("error('line\\nbreak\\27[31m', 0)", "line break [31m");

    // The usual calls.
    Works("local t = {} for i = 1, 3000 do table.insert(t, i) end return tostring(#t)", "3000");
    Works("local t = {3, 1, 2} table.sort(t) return table.concat(t, ',')", "1,2,3");
    Works("local t = {3, 1, 2} table.sort(t, function(a, b) return a > b end) return table.concat(t, ',', 1, 2)", "3,2");
    Works("local t = {1, 2, 3} table.insert(t, 1, 0) table.remove(t) table.remove(t, 1) return table.concat(t, ' ')", "1 2");
    Works("return table.concat(table.move({1, 2, 3}, 1, 3, 2), '')", "1123");
    Works("return ('ab'):rep(3, '-')", "ab-ab-ab");
    Works("return (('Sly Cooper'):gsub('%a+', string.upper))", "SLY COOPER");
    Works("local a, b = ('key = value'):match('(%w+)%s*=%s*(%w+)') return a .. b", "keyvalue");
    Works("return tostring((('x'):rep(50000) .. 'end'):find('end', 1, true))", "50001");
    Works("return getmetatable(setmetatable({}, {__metatable = 'locked'}))", "locked");
    Works("local n = 0 for w in ('one two three'):gmatch('%a+') do n = n + #w end return tostring(n)", "11");
    if (!failures) std::puts("sly3 lua sandbox: ok");
    return failures != 0;
}
