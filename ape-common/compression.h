#pragma once

#include <cstddef>
#include <cstdint>

namespace hp {

bool inflateZlib(const uint8_t* in, size_t inLen, uint8_t* out, size_t outLen);
bool inflateLzmaAlone(const uint8_t* in, size_t inLen, uint8_t* out, size_t outLen);

}  // namespace hp
