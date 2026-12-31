#pragma once

#include "bytes.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace cane::sly4 {

struct FtdEntry {
    uint32_t hash;
    size_t offset;  // Absolute offset within the FTD container.
    uint32_t size;
    std::string name;
};

inline std::vector<FtdEntry> readFtdDirectory(std::span<const uint8_t> bytes) {
    constexpr size_t headerSize = 24;
    constexpr size_t entrySize = 8;
    constexpr size_t wordSize = 4;
    if (bytes.size() < headerSize)
        throw std::runtime_error("FTD: truncated header");
    if (hp::le32(bytes.data()) != 1)
        throw std::runtime_error("FTD: unsupported version");

    const size_t payload = hp::le32(bytes.data() + 4);
    const size_t entries = hp::le32(bytes.data() + 8);
    const size_t sizes = hp::le32(bytes.data() + 12);
    size_t name = hp::le32(bytes.data() + 16);
    const uint64_t count = hp::le32(bytes.data() + 20);
    if (payload < headerSize || payload > entries || entries > sizes || sizes > name ||
        name > bytes.size())
        throw std::runtime_error("FTD: invalid table offsets");
    if (sizes - entries != count * entrySize || name - sizes != count * wordSize)
        throw std::runtime_error("FTD: table sizes do not match entry count");
    if (count > (bytes.size() - name) / wordSize)
        throw std::runtime_error("FTD: truncated name table");

    const size_t payloadSize = entries - payload;
    std::vector<FtdEntry> directory;
    directory.reserve(static_cast<size_t>(count));
    for (size_t i = 0; i < count; ++i) {
        const auto* record = bytes.data() + entries + i * entrySize;
        const size_t offset = hp::le32(record + wordSize);
        const uint32_t size = hp::le32(bytes.data() + sizes + i * wordSize);
        if (offset > payloadSize || size > payloadSize - offset)
            throw std::runtime_error("FTD: entry outside payload block");

        if (bytes.size() - name < wordSize)
            throw std::runtime_error("FTD: truncated name table");
        const size_t length = hp::le32(bytes.data() + name);
        name += wordSize;
        if (length > bytes.size() - name)
            throw std::runtime_error("FTD: name extends past container");
        directory.push_back({hp::le32(record), payload + offset, size,
                             std::string(reinterpret_cast<const char*>(bytes.data() + name), length)});
        name += length;
    }
    return directory;
}

}  // namespace cane::sly4
