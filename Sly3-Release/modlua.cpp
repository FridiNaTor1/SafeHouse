#include "modlua.h"
#ifdef SLY_RUNTIME
#include "modloader.h"
#endif
#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/ui_game.h"
#include "runtime/input_prompt.h"
#include "pcinput.h"
#include "../platform/system_settings.h"
#include "porttext.h"
#include "promptglyph.h"
#include "region.h"
#endif

#include "hud.h"
#include "screenrt.h"
#include "../platform/mod_package.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

namespace sly3mod {
namespace {

constexpr std::size_t kMemoryLimit = 2 * 1024 * 1024;
constexpr std::size_t kMaxScripts = 64;
constexpr int kInstructionStep = 1000;
constexpr int kInstructionLimit = 100000;
constexpr std::size_t kMessageLimit = 80;
constexpr int kMaxDebugLocals = 24;
constexpr int kMaxDebugFrames = 12;
constexpr std::size_t kMaxDebugNameBytes = 64;
constexpr std::size_t kMaxDebugValueBytes = 160;
constexpr auto kDebugPauseTimeout = std::chrono::seconds(50);
constexpr auto kDebugPollInterval = std::chrono::milliseconds(25);

struct DebugSession {
    std::string id;
    std::filesystem::path directory;
    int breakLine;
    std::uint64_t sequence = 0;
    bool detached = false;
};

struct World {
    int record;
    const char* code;
    const char* region;
};

struct Script {
    explicit Script(std::string id) : id(std::move(id)) {}
    std::string id;
    std::size_t allocated = 0;
    int instructions = 0;
    int callback = LUA_NOREF;
    const std::string* loadingSource = nullptr;
    const World* world = nullptr;
    DebugSession* debugger = nullptr;
    bool breakOnNextLine = false;
    int skipBreakpointOnce = 0;
    std::unique_ptr<lua_State, decltype(&lua_close)> vm{nullptr, lua_close};
};

std::vector<std::unique_ptr<Script>> scripts;
std::vector<std::string> messages;

void* Allocate(void* context, void* pointer, std::size_t oldSize, std::size_t newSize)
{
    auto& script = *static_cast<Script*>(context);
    if (!pointer) oldSize = 0;
    const auto remaining = script.allocated - oldSize;
    if (!newSize) {
        std::free(pointer);
        script.allocated = remaining;
        return nullptr;
    }
    if (newSize > kMemoryLimit - remaining) return nullptr;
    void* resized = std::realloc(pointer, newSize);
    if (resized) script.allocated = remaining + newSize;
    return resized;
}

Script& Owner(lua_State* vm)
{
    void* context = nullptr;
    lua_getallocf(vm, &context);
    return *static_cast<Script*>(context);
}

void LimitInstructions(lua_State* vm, lua_Debug*)
{
    auto& script = Owner(vm);
    script.instructions += kInstructionStep;
    if (script.instructions >= kInstructionLimit) luaL_error(vm, "instruction budget exceeded");
}

std::optional<DebugSession> ReadDebugSession()
{
    const char* id = std::getenv("SLY3_MOD_LUA_DEBUG_ID");
    const char* line = std::getenv("SLY3_MOD_LUA_DEBUG_LINE");
    if (!id || !*id || !line || !*line) return std::nullopt;
    const std::string_view number(line);
    int breakLine = 0;
    const auto parsed = std::from_chars(number.data(), number.data() + number.size(), breakLine);
    if (parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size() || breakLine < 0 ||
        number.front() == '-') return std::nullopt;
    try {
#ifdef _WIN32
        const wchar_t* folder = _wgetenv(L"SLY3_MOD_LUA_DEBUG_DIR");
#else
        const char* folder = std::getenv("SLY3_MOD_LUA_DEBUG_DIR");
#endif
        if (!folder || !*folder) return std::nullopt;
        std::filesystem::path directory(folder);
        if (!directory.is_absolute()) return std::nullopt;
#ifdef _WIN32
        // The SDK creates a private directory on a local drive.
        const auto drive = directory.root_name().native();
        if (drive.size() != 2 || drive.back() != L':') return std::nullopt;
#endif
        std::error_code error;
        if (!std::filesystem::is_directory(std::filesystem::symlink_status(directory, error))) return std::nullopt;
        return DebugSession{id, std::move(directory), breakLine};
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

DebugSession* SelectDebugger(const Script& script)
{
    static auto session = ReadDebugSession();
    return session && !session->detached && session->id == script.id ? &*session : nullptr;
}

std::string DebugValue(lua_State* vm)
{
    switch (lua_type(vm, -1)) {
    case LUA_TNIL: return "nil";
    case LUA_TBOOLEAN: return lua_toboolean(vm, -1) ? "true" : "false";
    case LUA_TNUMBER: {
        if (lua_isinteger(vm, -1)) return std::to_string(lua_tointeger(vm, -1));
        char number[64]{};
        std::snprintf(number, sizeof(number), "%.17g", static_cast<double>(lua_tonumber(vm, -1)));
        return number;
    }
    case LUA_TSTRING: {
        std::size_t length = 0;
        const char* text = lua_tolstring(vm, -1, &length);
        return std::string(text, std::min(length, kMaxDebugValueBytes));
    }
    default: return lua_typename(vm, lua_type(vm, -1));
    }
}

std::string DebugName(const char* name)
{
    return std::string(std::string_view(name).substr(0, kMaxDebugNameBytes));
}

void EmitDebugPause(lua_State* vm, lua_Debug* breakpoint, const Script& script, std::uint64_t sequence)
{
    auto locals = nlohmann::json::array();
    for (int index = 1; index <= kMaxDebugLocals; ++index) {
        const char* name = lua_getlocal(vm, breakpoint, index);
        if (!name) break;
        const bool named = name[0] != '(';
        const std::string value = named ? DebugValue(vm) : "";
        lua_pop(vm, 1);
        if (named) locals.push_back({{"name", DebugName(name)}, {"value", value}});
    }

    auto stack = nlohmann::json::array();
    for (int level = 0; level < kMaxDebugFrames; ++level) {
        lua_Debug frame{};
        if (!lua_getstack(vm, level, &frame) || !lua_getinfo(vm, "nSlf", &frame)) break;
        lua_rawgeti(vm, LUA_REGISTRYINDEX, script.callback);
        const bool entry = lua_rawequal(vm, -1, -2);
        lua_pop(vm, 2);
        if (!frame.what || frame.what[0] == 'C') continue;
        const char* name = entry ? "on_world_ready" : frame.name ? frame.name : "(anonymous)";
        stack.push_back({{"name", DebugName(name)}, {"line", frame.currentline}});
    }

    const auto message = nlohmann::json{
        {"event", "paused"}, {"sequence", sequence}, {"line", breakpoint->currentline},
        {"locals", std::move(locals)}, {"stack", std::move(stack)}
    }.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    std::printf("mods: LuaDebug %s\n", message.c_str());
    std::fflush(stdout);
}

enum class Resume { Continue, Step, Detach };

Resume WaitForResume(const DebugSession& session, std::uint64_t sequence)
{
    const auto file = session.directory / ("resume-" + std::to_string(sequence) + ".txt");
    const auto deadline = std::chrono::steady_clock::now() + kDebugPauseTimeout;
    while (std::chrono::steady_clock::now() < deadline) {
        std::error_code error;
        if (std::filesystem::is_regular_file(std::filesystem::symlink_status(file, error))) {
            std::ifstream input(file, std::ios::binary);
            char token[16];
            if (input && !input.read(token, sizeof(token)).bad() && input.eof()) {
                std::string_view command(token, static_cast<std::size_t>(input.gcount()));
                while (!command.empty() && (command.back() == '\r' || command.back() == '\n'))
                    command.remove_suffix(1);
                if (command == "continue") return Resume::Continue;
                if (command == "step") return Resume::Step;
            }
        }
        std::this_thread::sleep_until(std::min(deadline, std::chrono::steady_clock::now() + kDebugPollInterval));
    }
    return Resume::Detach;
}

void DebugLine(lua_State* vm, lua_Debug* breakpoint, Script& script)
{
    auto* session = script.debugger;
    if (!session || session->detached || breakpoint->currentline <= 0) return;
    const int line = breakpoint->currentline;
    const int skipped = script.skipBreakpointOnce;
    script.skipBreakpointOnce = 0;
    if (!script.breakOnNextLine && (line != session->breakLine || line == skipped)) return;
    script.breakOnNextLine = false;

    const auto sequence = ++session->sequence;
    bool sent = false;
    Resume resume = Resume::Detach;
    try {
        EmitDebugPause(vm, breakpoint, script, sequence);
        sent = true;
        resume = WaitForResume(*session, sequence);
    } catch (const std::exception&) {
        // Debugger I/O failure must not change the result of the script.
    }
    if (sent) {
        std::printf("mods: LuaDebug {\"event\":\"resumed\",\"sequence\":%llu}\n",
            static_cast<unsigned long long>(sequence));
        std::fflush(stdout);
    }
    if (resume == Resume::Detach) session->detached = true;
    else if (resume == Resume::Step) script.breakOnNextLine = true;
    else script.skipBreakpointOnce = line;
}

void InstructionOrDebugHook(lua_State* vm, lua_Debug* debug)
{
    // The budget error longjmps into lua_pcall. Do not have nontrivial C++ locals in its path.
    if (debug->event == LUA_HOOKCOUNT) {
        LimitInstructions(vm, debug);
        return;
    }
    if (debug->event == LUA_HOOKLINE) DebugLine(vm, debug, Owner(vm));
}

bool ProtectedCall(Script& script, lua_CFunction action, int results)
{
    auto* vm = script.vm.get();
    script.instructions = 0;
    script.debugger = script.world ? SelectDebugger(script) : nullptr;
    script.breakOnNextLine = script.debugger && script.debugger->breakLine == 0;
    script.skipBreakpointOnce = 0;
    const int mask = script.debugger ? LUA_MASKCOUNT | LUA_MASKLINE : LUA_MASKCOUNT;
    lua_sethook(vm, InstructionOrDebugHook, mask, kInstructionStep);
    lua_pushcfunction(vm, action);
    const int status = lua_pcall(vm, 0, results, 0);
    lua_sethook(vm, nullptr, 0, 0);
    script.debugger = nullptr;
    if (status == LUA_OK) return true;
    const char* error = lua_tostring(vm, -1);
    std::fprintf(stderr, "mods: Lua %s disabled: %.240s\n", script.id.c_str(), error ? error : "script raised an error");
    lua_settop(vm, 0);
    return false;
}

int ReadModule(lua_State* vm)
{
    auto& script = Owner(vm);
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
    const auto& source = *script.loadingSource;
    if (luaL_loadbufferx(vm, source.data(), source.size(), "@scripts/main.lua", "t") != LUA_OK)
        return lua_error(vm);
    lua_call(vm, 0, 1);
    if (!lua_istable(vm, -1)) return luaL_error(vm, "the entry must return a table");
    lua_pushliteral(vm, "on_world_ready");
    lua_rawget(vm, -2);
    if (!lua_isfunction(vm, -1)) return luaL_error(vm, "the entry needs on_world_ready(context)");
    script.callback = luaL_ref(vm, LUA_REGISTRYINDEX);
    return 0;
}

int CallWorldReady(lua_State* vm)
{
    const auto& script = Owner(vm);
    lua_rawgeti(vm, LUA_REGISTRYINDEX, script.callback);
    lua_createtable(vm, 0, 3);
    lua_pushinteger(vm, script.world->record);
    lua_setfield(vm, -2, "record");
    lua_pushstring(vm, script.world->code);
    lua_setfield(vm, -2, "world");
    lua_pushstring(vm, script.world->region);
    lua_setfield(vm, -2, "region");
    lua_call(vm, 1, 1);
    return 1;
}

bool ReadSource(const std::string& file, std::string& source)
{
    std::ifstream input(cane::mods::pathOf(file), std::ios::binary);
    if (!input) return false;
    source.resize(cane::mods::kMaxLuaSourceBytes + 1);
    input.read(source.data(), std::streamsize(source.size()));
    source.resize(static_cast<std::size_t>(input.gcount()));
    return !input.bad() && !source.empty() && source.size() <= cane::mods::kMaxLuaSourceBytes;
}

bool IsHudText(const char* text, std::size_t bytes)
{
    return text && bytes <= kMessageLimit && std::all_of(text, text + bytes, [](unsigned char ch) {
        return ch >= ' ' && ch <= '~';
    });
}

} // namespace

void LoadScripts(const std::vector<std::pair<std::string, std::string>>& sources)
{
    scripts.clear();
    messages.clear();
    if (sources.size() > kMaxScripts)
        std::fprintf(stderr, "mods: only the first %zu Lua packages can run in this session\n", kMaxScripts);
    for (std::size_t index = 0; index < std::min(sources.size(), kMaxScripts); ++index) {
        const auto& [id, file] = sources[index];
        std::string source;
        if (!ReadSource(file, source)) {
            std::fprintf(stderr, "mods: Lua %s disabled: cannot read the entry source\n", id.c_str());
            continue;
        }
        auto script = std::make_unique<Script>(id);
        script->vm.reset(lua_newstate(Allocate, script.get()));
        if (!script->vm) {
            std::fprintf(stderr, "mods: Lua %s disabled: cannot allocate a Lua state\n", id.c_str());
            continue;
        }
        script->loadingSource = &source;
        if (!ProtectedCall(*script, ReadModule, 0)) continue;
        script->loadingSource = nullptr;
        scripts.push_back(std::move(script));
    }
}

void WorldReady(int record, const std::string& code, const char* region)
{
    messages.clear();
    if (record <= 0 || code.empty() || code == "dvd_menu" || code == "sampler_menu") return;
    const World context{record, code.c_str(), region};
    for (auto& package : scripts) {
        if (!package->vm) continue;
        auto* vm = package->vm.get();
        package->world = &context;
        const bool ran = ProtectedCall(*package, CallWorldReady, 1);
        package->world = nullptr;
        if (!ran) {
            package->vm.reset();
            continue;
        }
        if (!lua_isnil(vm, -1)) {
            std::size_t size = 0;
            const char* text = lua_type(vm, -1) == LUA_TSTRING ? lua_tolstring(vm, -1, &size) : nullptr;
            if (!IsHudText(text, size)) {
                std::fprintf(stderr, "mods: Lua %s disabled: on_world_ready must return nil or up to %zu printable characters\n",
                    package->id.c_str(), kMessageLimit);
                package->vm.reset();
                continue;
            }
            if (size) {
                messages.emplace_back(text, size);
                std::printf("mods: Lua %s world.ready %s: %s\n", package->id.c_str(), code.c_str(), messages.back().c_str());
                std::fflush(stdout);
            }
        }
        lua_pop(vm, 1);
    }
}

#ifdef SLY_RUNTIME_BEHAVIOR
namespace {
bool GuestPromptLine(const FONTBRX&, std::string_view, float, float, float, float, glm::vec4, float, bool);
}
#endif

static void DrawMessageRows()
{
#ifdef SLY_RUNTIME
    const auto guest = slyforge::ModLoader::message();
#else
    constexpr std::string_view guest;
#endif
    if (messages.empty() && guest.empty()) return;
    const auto* font = PfontHud();
    if (!font) return;
    constexpr float x = 33.0f, y = 52.0f, right = 614.0f, line = 20.0f, size = 16.0f, depth = 16750000.0f;
    const auto luaRows = std::min<std::size_t>(messages.size(), 3);
    const auto count = luaRows + !guest.empty();
    if (luaRows)
        g_hud.FillScreenRect(x - 7, y - 4, right, y + float(luaRows) * line + 2.0f,
            glm::vec4(18, 19, 32, 180), depth / 16777216.0f);
    for (std::size_t i = 0; i < count; ++i) {
        const std::string_view text = i < luaRows ? std::string_view(messages[messages.size() - luaRows + i]) : guest;
        const bool guestRow = i == luaRows;
        // Leave the stock portrait and all legacy Lua rows unobscured.
        const float row = guestRow ? std::max(104.f, y + float(luaRows) * line + 10.f) : y + float(i) * line;
#ifdef SLY_RUNTIME_BEHAVIOR
        if (GuestPromptLine(*font, text, guestRow ? 320.f : x, row, right - x - 8.f, size,
                            glm::vec4(231, 217, 255, 128), depth + 100.f, guestRow)) continue;
#endif
        std::string literal;
        literal.reserve(text.size());
        float advance = 0;
        for (const unsigned char ch : text) {
            if (ch == '&') literal.push_back('&');
            literal.push_back(static_cast<char>(ch));
            advance += font->DxFromCh(ch);
        }
        const float width = advance * (size / 51.2f);
        const float sx = std::min(1.0f, (right - x - 8.0f) / std::max(width, 1.0f));
        const float left = guestRow ? 320.f - width * sx * 0.5f : x;
        if (guestRow)
            g_hud.FillScreenRect(left - 9, row - 5, left + width * sx + 9, row + line,
                glm::vec4(18, 19, 32, 180), depth / 16777216.0f);
        g_hud.DrawTextBox(*font, nullptr, literal, left - 320.0f, (row - 224.0f) * 1.1f, size,
            sx, 1.0f, 0.0f, 0.0f, 0, 0, glm::vec4(231, 217, 255, 0), glm::vec4(1.0f), glm::vec4(0.0f), depth + 100.0f, false);
    }
}

#ifdef SLY_RUNTIME_BEHAVIOR
namespace {

// Solid primitives use 640x448 screen units, while the text box origin is
// relative to the centre of a 640x480 canvas. A full alpha in GS units is 128.
void GuestText(const FONTBRX& font, const std::string& text, float x, float y, float size,
               float sx, float sy, glm::vec4 color, float depth)
{
    const float alpha = color.a / 128.f;
    color.a = 0;
    g_hud.DrawTextBox(font, nullptr, text, x - 320.f, (y - 224.f) * (480.f / 448.f),
        size, sx, sy, 0, 0, 0, 0, color, glm::vec4(0, 0, 0, alpha),
        glm::vec4(0), depth, false);
}

// Lay out the prompt and surrounding text together, using the current
// bindings every frame. This does not read button state into the guest.
bool GuestPromptLine(const FONTBRX& font, std::string_view text, float x, float y, float width,
                     float size, glm::vec4 color, float depth, bool notice)
{
    using namespace slyforge::prompts;
    if (text.find("%{input:") == text.npos) return false;
    struct Part {
        std::string text;
        PROMPTGLYPH picture;
        char glyph = 0;
        bool keycap = false;
        float width = 0;
    };
    std::vector<Part> parts;
    const auto* icons = PfontHudIcons();
    const auto family = PromptFamily();
    const bool keyboard = family == cane::input::Family::Keyboard;
    const auto measure = [&](std::string_view run, float height) {
        float total = 0;
        for (const unsigned char ch : run) total += font.DxFromCh(ch);
        return total * height / 51.2f;
    };
    if (!parse(text, [&](std::string_view run, std::size_t action) {
        auto& part = parts.emplace_back();
        if (action == literal) {
            part.width = measure(run, size);
            for (const char ch : run) {
                if (ch == '&') part.text += '&';
                part.text += ch;
            }
            return;
        }
        const char ch = glyphs[action];
        if (action >= 4 && action <= 7) {
            // The stock '+' prompt denotes the entire pad. A digital input
            // message identifies exactly one of its four directions.
            constexpr int directions[] = { PCA_Up, PCA_Right, PCA_Down, PCA_Left };
            const auto idx = directions[action - 4];
            const int binding = keyboard ? g_pcinput.keyboard[idx] : g_pcinput.fAlwaysOriginalPs
                ? cane::settings::kDefaultGamepadBindings[idx] : g_pcinput.gamepad[idx];
            // The original font only contains a generic d-pad. The host's
            // PlayStation atlas also contains individual directions.
            part.picture = PromptGlyphForBinding(binding, family == cane::input::Family::PlayStation
                ? cane::input::Family::PS4 : family);
            part.glyph = part.picture.kind == PROMPTGLYPH::Glyph ? part.picture.ch : ch;
            if (keyboard) part.text = PchzKeyName(binding);
            else if (g_pcinput.fAlwaysOriginalPs) part.text = buttons[action];
            else part.text = cane::input::buttonLabel(cane::input::fromGlfwBinding(binding), family);
        } else {
            part.picture = PromptGlyphFor(ch);
            part.glyph = ch;
            part.text = PromptLabelFor(ch);
        }
        // Long keyboard legends in a square atlas cell are difficult to
        // read. Use the same key name in a wider, text-sized keycap.
        if (keyboard && (part.text == "Space" || part.text == "Backspace" ||
                         part.text == "Escape" || part.text == "Enter" ||
                         part.text == "Left Shift" || part.text == "Right Shift")) {
            part.picture = {};
            if (part.text.starts_with("Left ")) part.text.replace(0, 5, "L ");
            if (part.text.starts_with("Right ")) part.text.replace(0, 6, "R ");
        }
        if (part.picture.kind == PROMPTGLYPH::Icon) {
            part.width = size * 1.48f;
        } else if (icons && (part.picture.kind == PROMPTGLYPH::Glyph || g_pcinput.fAlwaysOriginalPs) &&
                   icons->PglyphFromCh(uint8_t(part.glyph))) {
            // The icon font substitutes the resolved glyph at draw time.
            part.width = std::max(size * 1.5f, size * icons->DxFromCh(part.glyph) / 51.2f + 4.f);
        } else {
            part.keycap = true;
            if (part.text.empty() || part.text == "Unbound") part.text = StrPort(PTX_KeyUnbound);
            part.text = StrToGameText(part.text);
            part.width = std::clamp(measure(part.text, size * .72f) + 10.f, size * 1.55f, size * 7.f);
        }
    })) return false;

    float natural = 0;
    for (const auto& part : parts) natural += part.width;
    const float sx = std::min(1.f, width / std::max(1.f, natural));
    if (notice) {
        x -= .5f * natural * sx;
        g_hud.FillScreenRect(x - 9, y - 5, x + natural * sx + 9, y + 20,
            glm::vec4(18, 19, 32, 180), (depth - 100.f) / 16777216.f);
    }
    const float cy = y + .5f * size;
    for (const auto& part : parts) {
        const float span = part.width * sx, cx = x + .5f * span;
        const auto& pg = part.picture;
        if (pg.kind == PROMPTGLYPH::Icon) {
            const float half = .60f * size;
            const float dx = half * (480.f / 448.f) * sx;
            g_hud.DrawTexQuad(pg.tex, cx - dx, cy - half, cx + dx, cy + half,
                pg.u0, pg.v0, pg.u1, pg.v1, glm::vec4(128, 128, 128, color.a), depth / 16777216.f);
        } else if (part.keycap) {
            const float cap = .72f * size, inset = std::min(1.f, .1f * span);
            const float top = y - .06f * size, bottom = y + 1.06f * size;
            g_hud.FillScreenRect(x + inset, top, x + span - inset, bottom, color, depth / 16777216.f);
            const float advance = measure(part.text, cap);
            const float scale = std::min(sx, (span - inset * 6) / std::max(1.f, advance));
            GuestText(font, part.text, cx - .5f * scale * advance, cy - .5f * cap, cap, scale, 1,
                      glm::vec4(20, 23, 41, color.a), depth + 8);
        } else if (part.glyph) {
            g_hud.DrawTextBox(font, icons, std::string("&2") + part.glyph + "&.", cx - 320.f,
                (y - 224.f) * (480.f / 448.f), size, sx, 1, 0, 0, 1, 0, glm::vec4(0),
                glm::vec4(1, 1, 1, color.a / 128.f), glm::vec4(0), depth, false);
        } else {
            GuestText(font, part.text, x, y, size, sx, 1, color, depth);
        }
        x += span;
    }
    return true;
}

void GuestLabel(const FONTBRX& font, const std::string& text, float x, float y, float width,
                float size, glm::vec4 color, float depth)
{
    if (GuestPromptLine(font, text, x, y, width, size, color, depth, false)) return;
    float advance = 0;
    for (size_t i = 0, bytes = 1; i < text.size(); i += bytes)
        advance += font.DxFromCh(ChDecode(text, i, &bytes));
    const float sx = std::min(1.f, width / std::max(1.f, advance * size / 51.2f));
    GuestText(font, text, x, y, size, sx, 1, color, depth);
}

void GuestButton(const FONTBRX& font, const slyforge::ui::Item& item, glm::vec4 color, float depth)
{
    namespace ui = slyforge::ui;
    const char glyph = item.value == ui::Confirm ? 'X' : item.value == ui::Back ? 'O' :
        item.value == ui::Previous ? 'L' : item.value == ui::Next ? 'R' : '{';
    const float cx = float(item.x) + 18.f, y = float(item.y);
    const auto* icons = PfontHudIcons();
    if (icons && PromptFamily() != cane::input::Family::Keyboard &&
        (g_pcinput.fAlwaysOriginalPs || PromptGlyphFor(glyph).kind != PROMPTGLYPH::Original)) {
        g_hud.DrawTextBox(font, icons, std::string("&2") + glyph + "&.", cx - 320.f,
            (y - 224.f) * (480.f / 448.f), 18, 1, 1, 0, 0, 1, 0, glm::vec4(0),
            glm::vec4(1, 1, 1, color.a / 128.f), glm::vec4(0), depth, false);
        return;
    }
    // Fit even multi-character names such as Space inside the same 36x20
    // footprint, without changing the configured keyboard or controller map.
    std::string key = PromptLabelFor(glyph);
    if (key.empty() || key == "Unbound") key = StrPort(PTX_KeyUnbound);
    else {
        if (key.rfind("Left ", 0) == 0) key.replace(0, 5, "L ");
        else if (key.rfind("Right ", 0) == 0) key.replace(0, 6, "R ");
        key = StrToGameText(key);
    }
    // Centre the actual ink. Individual letters have asymmetric side
    // bearings, and descenders in names such as Space extend below the line.
    constexpr float size = 12.f;
    constexpr glm::vec2 scale(size / 51.2f, (size / 51.2f) * (448.f / 480.f));
    glm::vec2 lo{}, hi{};
    bool ink = false;
    float advance = 0;
    for (size_t i = 0, bytes = 1; i < key.size(); i += bytes) {
        const auto ch = ChDecode(key, i, &bytes);
        if (const auto* letter = font.PglyphFromCh(ch)) {
            for (const auto& poly : letter->apoly) for (const auto& v : poly.axy) {
                const glm::vec2 p(advance + v[0] / 16.f, v[1] / 16.f);
                if (!ink) { lo = hi = p; ink = true; }
                lo = glm::min(lo, p);
                hi = glm::max(hi, p);
            }
        }
        advance += font.DxFromCh(ch);
    }
    const auto extent = (hi - lo) * scale;
    const float half = std::clamp(extent.x * .5f + 3.f, 13.f, 18.f);
    g_hud.FillScreenRect(cx - half, y + 1, cx + half, y + 19, color, depth / 16777216.f);
    g_hud.FillScreenRect(cx - half + 1, y + 2, cx + half - 1, y + 18,
        glm::vec4(24, 21, 49, color.a), (depth + 4) / 16777216.f);
    const float sx = std::min(1.f, (half * 2 - 6) / std::max(1.f, extent.x));
    const float sy = std::min(1.f, 11.f / std::max(1.f, extent.y));
    const auto center = (lo + hi) * .5f * scale;
    GuestText(font, key, cx - center.x * sx, y + 10 - (center.y + size * (448.f / 480.f)) * sy,
              size, sx, sy, color, depth + 8);
}

void DrawGuestCanvas(const slyforge::ui::Canvas& canvas)
{
    if (!canvas.count || !slyforge::game_ui::available(g_psw)) return;
    const auto* font = PfontHud();
    // The host supplies a validated, owned snapshot. No guest calls during
    // rendering. GL_GREATER needs strictly increasing depths for each layer.
    for (unsigned i = 0; i < canvas.count; ++i) {
        const auto& item = canvas.items[i];
        const auto c = item.rgba;
        const glm::vec4 color(c >> 24, (c >> 16) & 255, (c >> 8) & 255, (c & 255) * (128.f / 255.f));
        const float depth = (canvas.modal ? 16761000.f : 16750000.f) + 320.f * float(i);
        const float x = float(item.x), y = float(item.y), w = float(item.width), h = float(item.height);
        switch (item.op) {
        case slyforge::ui::Rect:
            g_hud.FillScreenRect(x, y, x + w, y + h, color, depth / 16777216.f);
            break;
        case slyforge::ui::Bar:
            if (item.value > 0) g_hud.FillScreenRect(x, y, x + w * item.value / 100.f, y + h,
                                                   color, depth / 16777216.f);
            break;
        case slyforge::ui::Label:
            if (font) GuestLabel(*font, item.text, x, y, w, h, color, depth);
            break;
        case slyforge::ui::Button:
            if (font) GuestButton(*font, item, color, depth);
            break;
        }
    }
}
} // namespace
#endif

void DrawHudMessages()
{
    DrawMessageRows();
#ifdef SLY_RUNTIME_BEHAVIOR
    slyforge::ModLoader::drawUi(DrawGuestCanvas);
#endif
}

} // namespace sly3mod
