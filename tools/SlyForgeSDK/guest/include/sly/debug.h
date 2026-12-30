#pragma once
#include "sdk.h"
#include "detail/debug_sample.h"

// Cooperative C++ update tasks. Only the marked line and scalar watches
// cross the guest boundary. The runtime can request a yield at these points.
namespace sly::debug {
template<unsigned N, unsigned M>
inline void copyName(char (&out)[N], const char (&name)[M]) {
    static_assert(M > 1 && M <= N, "Debug symbol exceeds its wire limit");
    for (unsigned i = 0; i < M; ++i) out[i] = name[i];
}
template<unsigned N, class T> inline Watch watch(const char (&name)[N], T value) {
    Watch item{};
    copyName(item.name, name);
    if constexpr (__is_same(T,int)) item.type = I32;
    else if constexpr (__is_same(T,unsigned)) item.type = U32;
    else if constexpr (__is_same(T,float)) item.type = F32;
    else {
        static_assert(__is_same(T,bool), "Watch int, unsigned, float or bool values only");
        item.type = Flag;
    }
    if constexpr (__is_same(T,float)) item.bits = __builtin_bit_cast(unsigned, value);
    else item.bits = unsigned(value);
    return item;
}

namespace detail {
inline unsigned depth, resume[MaxDepth];
inline bool yielding;
template<unsigned N, unsigned M, class... Values>
inline bool point(const char (&source)[N], unsigned line, const char (&function)[M], Values... values) {
    static_assert(sizeof...(values) <= MaxWatches, "At most eight watches per checkpoint");
    Sample sample{{{}, {}, line, depth}, sizeof...(values), {values...}};
    copyName(sample.location.source, source);
    copyName(sample.location.function, function);
    unsigned stop{};
    return sly_mod_command(Probe, &sample, sizeof sample, &stop, sizeof stop) == SLY_OK && stop == 1;
}
}
}

// One checkpoint or nested call per physical source line. A function can
// suspend only between BEGIN and END. Keep live values in persistent storage.
// Reentry resumes after POINT or inside the child task started by CALL.
#define SLY_WATCH(variable) ::sly::debug::watch(#variable, (variable))
#define SLY_DEBUG_BEGIN() \
    if (!::sly::debug::detail::depth) ::sly::debug::detail::yielding = false; \
    switch (::sly::debug::detail::resume[::sly::debug::detail::depth]) { case 0:
#define SLY_DEBUG_POINT(...) \
    do { \
        if (::sly::debug::detail::point(__FILE_NAME__, __LINE__, __func__ __VA_OPT__(,) __VA_ARGS__)) { \
            ::sly::debug::detail::resume[::sly::debug::detail::depth] = __LINE__; \
            ::sly::debug::detail::yielding = true; \
            return; \
        } \
        case __LINE__:; \
    } while (false)
#define SLY_DEBUG_CALL(call) \
    do { \
        case __LINE__: \
        if (::sly::debug::detail::depth + 1 >= ::sly::debug::MaxDepth) __builtin_trap(); \
        ++::sly::debug::detail::depth; \
        call; \
        --::sly::debug::detail::depth; \
        if (::sly::debug::detail::yielding) { \
            ::sly::debug::detail::resume[::sly::debug::detail::depth] = __LINE__; \
            return; \
        } \
    } while (false)
#define SLY_DEBUG_END() \
    } ::sly::debug::detail::resume[::sly::debug::detail::depth] = 0
