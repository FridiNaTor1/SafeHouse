#pragma once

#include "../ape-common/psarc.h"

#include <algorithm>
#include <array>

namespace cane::sly4 {

inline hp::Psarc openArchive(hp::SourcePtr source) {
    std::array<uint8_t, 62> header{};
    if (source->size() < header.size()) throw std::runtime_error("Truncated SLY4.PSARC.");
    source->read(0, header.data(), header.size());
    if (std::memcmp(header.data(), "PSAR", 4) != 0)
        throw std::runtime_error("SLY4.PSARC is unreadable. Select a decrypted ISO or a folder with a direct PSARC.");
    if (hp::be32(header.data() + 4) != 0x10004 || hp::be32(header.data() + 24) != 65536)
        throw std::runtime_error("Unsupported SLY4.PSARC version or block size.");
    const uint32_t tocSize = hp::be32(header.data() + 12);
    const uint64_t manifestSize = uint64_t(header[52]) << 32 | hp::be32(header.data() + 53);
    if (tocSize > (64u << 20) || manifestSize > (16u << 20))
        throw std::runtime_error("SLY4.PSARC has an invalid table or manifest size.");

    hp::Psarc archive(std::move(source), hp::Psarc::Validation::PayloadBounds);
    const auto& entries = archive.entries();
    if (entries.size() < 2 || std::any_of(entries.begin() + 1, entries.end(), [](const auto& entry) {
            return entry.name.empty();
        }))
        throw std::runtime_error("SLY4.PSARC has an incomplete manifest.");
    return archive;
}

} // namespace cane::sly4
