#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace ape {

class MemoryFileCursor {
public:
    std::size_t Read(std::span<const uint8_t> bytes, void* destination, std::size_t count);
    bool Seek(std::size_t size, int64_t offset, int whence);
    std::size_t Tell() const { return m_position; }

private:
    std::size_t m_position = 0;
};

// Map an archive member path to a relative, ASCII case-insensitive lookup key.
std::string NormalizeArchivePath(std::string_view path);

} // namespace ape
