// wasm32 MVP has no bulk memory instructions. Clang can lower even ordinary
// aggregate initialization and assignment to these calls under -ffreestanding.
// Link lazily after the mod objects. Strong user definitions take precedence.
#if !defined(__wasm32__)
#error Guest memory routines require wasm32
#endif
#ifdef __cplusplus
extern "C" {
#endif

#define LOCAL_FALLBACK __attribute__((weak, visibility("hidden")))

// Volatile byte access prevents the optimizer from replacing loops with a
// recursive builtin call. The module's existing instruction budget applies.
LOCAL_FALLBACK void* memset(void* dst, int value, __SIZE_TYPE__ n) {
    volatile unsigned char* out = (volatile unsigned char*)dst;
    for (__SIZE_TYPE__ i = 0; i < n; ++i) out[i] = (unsigned char)value;
    return dst;
}

LOCAL_FALLBACK void* memcpy(void* dst, const void* src, __SIZE_TYPE__ n) {
    volatile unsigned char* out = (volatile unsigned char*)dst;
    const unsigned char* in = (const unsigned char*)src;
    for (__SIZE_TYPE__ i = 0; i < n; ++i) out[i] = in[i];
    return dst;
}

LOCAL_FALLBACK void* memmove(void* dst, const void* src, __SIZE_TYPE__ n) {
    volatile unsigned char* out = (volatile unsigned char*)dst;
    const unsigned char* in = (const unsigned char*)src;
    if ((__UINTPTR_TYPE__)dst > (__UINTPTR_TYPE__)src) {
        while (n > 0) { --n; out[n] = in[n]; }
    } else {
        for (__SIZE_TYPE__ i = 0; i < n; ++i) out[i] = in[i];
    }
    return dst;
}

#ifdef __cplusplus
}
#endif
