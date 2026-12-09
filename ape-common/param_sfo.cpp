#include "param_sfo.h"

#include <cstring>

namespace hp {

std::map<std::string, std::string> parseSfo(const Bytes& b) {
    std::map<std::string, std::string> out;
    if (b.size() < 20 || std::memcmp(b.data(), "\0PSF", 4) != 0) return out;
    const uint32_t keyTable = le32(&b[8]), dataTable = le32(&b[12]), count = le32(&b[16]);
    if (keyTable < 20 || dataTable < keyTable || dataTable > b.size() || count > (keyTable - 20) / 16) return out;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* e = &b[20 + i * 16];
        const uint16_t keyOff = le16(e), fmt = le16(e + 2);
        const uint32_t len = le32(e + 4), dataOff = le32(e + 12);
        if (keyOff >= dataTable - keyTable || dataOff > b.size() - dataTable || len > b.size() - dataTable - dataOff) continue;
        const char* key = reinterpret_cast<const char*>(b.data() + keyTable + keyOff);
        const size_t available = dataTable - keyTable - keyOff;
        const size_t keyLength = strnlen(key, available);
        if (!keyLength || keyLength == available) continue;
        const std::string k(key, keyLength);
        const uint8_t* d = b.data() + dataTable + dataOff;
        if (fmt == 0x0404 && len >= 4) out[k] = std::to_string(le32(d));
        else out[k] = std::string(reinterpret_cast<const char*>(d), strnlen(reinterpret_cast<const char*>(d), len));
    }
    return out;
}

}  // namespace hp
