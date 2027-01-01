#pragma once
// A function's per-thread static: CANE_TLS(name, init, type) is `static thread_local type name init;`, init being
// `{}` or `(constructor arguments)`. The type comes last, so it may hold commas (std::array<glm::vec3, 256>).
//
// The Wii U has no thread-local storage (Cafe OS's RPX format has no TLS relocations, and devkitPPC's GCC emits
// native TLS), so there each thread keeps its variables in a table that its OSThread's specific slot 0 points to
// (platform/wiiu/tls_wiiu.cpp), looked up by a per-variable key. The variables live as long as the program: the
// threads that use them (the pass helpers, the game and render threads) do too.
#if defined(__WIIU__)
#include <unordered_map>

namespace cane::tls
{
using TABLE = std::unordered_map<const void*, void*>;
TABLE& Current();   // (platform/wiiu/tls_wiiu.cpp) the calling thread's table

template <typename T, typename F>
T& Get(const void* key, F make)
{
    TABLE& table = Current();
    const auto it = table.find(key);
    if (it != table.end()) return *static_cast<T*>(it->second);
    T* p = make();
    table.emplace(key, p);
    return *p;
}
}  // namespace cane::tls

#define CANE_TLS(name, init, ...)                                                                                   \
    static const char name##_canetlskey = 0;                                                                        \
    __VA_ARGS__& name = ::cane::tls::Get<__VA_ARGS__>(&name##_canetlskey, [] { return new __VA_ARGS__ init; })
#else
#define CANE_TLS(name, init, ...) static thread_local __VA_ARGS__ name init
#endif
