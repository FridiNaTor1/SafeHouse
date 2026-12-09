#include "archive_io.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace ape {

std::size_t MemoryFileCursor::Read(std::span<const uint8_t> bytes, void* destination, std::size_t count) {
    if (m_position >= bytes.size()) return 0;
    count = std::min(count, bytes.size() - m_position);
    if (count) std::memcpy(destination, bytes.data() + m_position, count);
    m_position += count;
    return count;
}

bool MemoryFileCursor::Seek(std::size_t size, int64_t offset, int whence) {
    std::size_t base;
    switch (whence) {
        case SEEK_SET: base = 0; break;
        case SEEK_CUR: base = m_position; break;
        case SEEK_END: base = size; break;
        default: return false;
    }
    if (base > size) return false;
    if (offset < 0) {
        const uint64_t distance = uint64_t(-(offset + 1)) + 1;
        if (distance > base) return false;
        m_position = base - std::size_t(distance);
    } else {
        const uint64_t distance = uint64_t(offset);
        if (distance > size - base) return false;
        m_position = base + std::size_t(distance);
    }
    return true;
}

std::string NormalizeArchivePath(std::string_view path) {
    std::vector<std::string> parts;
    std::string component;
    auto flush = [&] {
        if (component == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!component.empty() && component != ".") {
            parts.push_back(component);
        }
        component.clear();
    };
    for (char c : path) {
        if (c == '\\' || c == '/') flush();
        else component += char(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    flush();
    std::string key;
    for (const auto& part : parts) {
        if (!key.empty()) key += '/';
        key += part;
    }
    return key;
}

} // namespace ape
