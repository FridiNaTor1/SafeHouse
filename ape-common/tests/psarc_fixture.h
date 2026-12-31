#pragma once

#include "../bytes.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace ape::test {

namespace detail {

inline void appendBe(hp::Bytes& bytes, uint64_t value, int width) {
    for (int shift = (width - 1) * 8; shift >= 0; shift -= 8) bytes.push_back(uint8_t(value >> shift));
}

// Use stored deflate blocks to exercise zlib decoding without a compressor.
inline hp::Bytes zlibStored(std::span<const uint8_t> data) {
    hp::Bytes encoded{0x78, 0x01};
    std::size_t offset = 0;
    do {
        const std::size_t length = std::min<std::size_t>(65535, data.size() - offset);
        encoded.push_back(offset + length == data.size() ? 1 : 0);
        encoded.insert(encoded.end(), {uint8_t(length), uint8_t(length >> 8), uint8_t(~length), uint8_t(~length >> 8)});
        const auto block = data.subspan(offset, length);
        encoded.insert(encoded.end(), block.begin(), block.end());
        offset += length;
    } while (offset < data.size());
    uint32_t a = 1, b = 0;
    for (uint8_t byte : data) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    appendBe(encoded, b << 16 | a, 4);
    return encoded;
}

}  // namespace detail

// Build a PSARC v1.4 with absolute paths, 64 KiB blocks and both raw and zlib blocks.
inline hp::Bytes buildPsarc(const std::vector<std::pair<std::string, hp::Bytes>>& files) {
    constexpr uint32_t blockSize = 65536;
    std::string manifest;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (i != 0) manifest.push_back('\n');
        manifest += files[i].first;
    }
    const hp::Bytes manifestBytes(manifest.begin(), manifest.end());
    std::vector<std::span<const uint8_t>> members{manifestBytes};
    for (const auto& file : files) members.push_back(file.second);

    std::vector<uint16_t> blockLengths;
    std::vector<uint32_t> firstBlocks;
    std::vector<std::size_t> offsets;
    hp::Bytes payload;
    for (std::size_t i = 0; i < members.size(); ++i) {
        firstBlocks.push_back(uint32_t(blockLengths.size()));
        offsets.push_back(payload.size());
        auto remaining = members[i];
        do {
            const auto raw = remaining.first(std::min<std::size_t>(remaining.size(), blockSize));
            remaining = remaining.subspan(raw.size());
            hp::Bytes encoded;
            auto stored = raw;
            if (i % 2 != 0 || raw.size() != blockSize) {
                encoded = detail::zlibStored(raw);
                if (encoded.size() < blockSize) stored = encoded;
            }
            blockLengths.push_back(stored.size() == blockSize ? 0 : uint16_t(stored.size()));
            payload.insert(payload.end(), stored.begin(), stored.end());
        } while (!remaining.empty());
    }

    constexpr uint32_t entrySize = 30;
    const std::size_t tocSize = 32 + members.size() * entrySize + blockLengths.size() * 2;
    hp::Bytes archive{'P', 'S', 'A', 'R'};
    using detail::appendBe;
    appendBe(archive, 0x00010004, 4);
    archive.insert(archive.end(), {'z', 'l', 'i', 'b'});
    appendBe(archive, tocSize, 4);
    appendBe(archive, entrySize, 4);
    appendBe(archive, members.size(), 4);
    appendBe(archive, blockSize, 4);
    appendBe(archive, 3, 4);
    for (std::size_t i = 0; i < members.size(); ++i) {
        archive.insert(archive.end(), 16, 0); // Unused path hash.
        appendBe(archive, firstBlocks[i], 4);
        appendBe(archive, members[i].size(), 5);
        appendBe(archive, tocSize + offsets[i], 5);
    }
    for (uint16_t blockLength : blockLengths) appendBe(archive, blockLength, 2);
    archive.insert(archive.end(), payload.begin(), payload.end());
    return archive;
}

}  // namespace ape::test
