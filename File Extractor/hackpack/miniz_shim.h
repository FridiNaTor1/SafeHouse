#pragma once
// zlib and LZMA decoding for the Hackpack installer, from the decoders cane-extractor already links (cane_chd:
// libchdr's miniz, renamed cane_chdr_*, and its LZMA SDK). No second copy of miniz in the extractor.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
int cane_chdr_mz_uncompress(unsigned char* pDest, unsigned long* pDest_len, const unsigned char* pSource, unsigned long source_len);
}
#include "LzmaDec.h"

namespace hp {

// a zlib stream (with its 2-byte header) into exactly outLen bytes
inline bool inflateZlib(const uint8_t* in, size_t inLen, uint8_t* out, size_t outLen) {
    unsigned long n = (unsigned long)outLen;
    return cane_chdr_mz_uncompress(out, &n, in, (unsigned long)inLen) == 0 && n == outLen;
}

// an "LZMA alone" stream (5 property bytes, a 64-bit size, the data) into exactly outLen bytes
inline bool inflateLzmaAlone(const uint8_t* in, size_t inLen, uint8_t* out, size_t outLen) {
    if (inLen < 13) return false;
    struct Alloc {
        static void* a(ISzAllocPtr, size_t n) { return std::malloc(n); }
        static void f(ISzAllocPtr, void* p) { std::free(p); }
    };
    static const ISzAlloc alloc{Alloc::a, Alloc::f};
    SizeT dst = outLen, src = inLen - 13;
    ELzmaStatus status;
    const SRes r = LzmaDecode(out, &dst, in + 13, &src, in, 5, LZMA_FINISH_ANY, &status, &alloc);
    return r == SZ_OK && dst == outLen;
}

}  // namespace hp
