#pragma once
// PSARC (PlayStation archive) reading: header, TOC, block table, zlib/LZMA blocks, the name manifest.
#include "data_source.h"

#include <optional>
#include <string>

namespace hp {

class Psarc {
public:
    enum class Validation { Manifest, PayloadBounds };

    struct Entry {
        std::string name;  // as stored (absolute archives: a leading '/')
        uint8_t md5[16]{};
        uint32_t block = 0;
        uint64_t size = 0, offset = 0;
    };
    explicit Psarc(SourcePtr src, Validation validation = Validation::Manifest);
    const std::vector<Entry>& entries() const { return m_entries; }
    uint32_t blockSize() const { return m_blockSize; }
    uint32_t version() const { return m_version; }
    const std::string& compression() const { return m_compression; }
    uint32_t flags() const { return m_flags; }
    Bytes read(size_t index) const;
    uint64_t storedSize(size_t index) const;
    // the entry for a path (case-insensitive, with or without the leading '/', either slash)
    std::optional<size_t> find(std::string path) const;

private:
    void validatePayloadBounds(uint32_t tocLen) const;

    SourcePtr m_src;
    uint32_t m_version = 0, m_blockSize = 0, m_flags = 0;
    std::string m_compression;
    std::vector<Entry> m_entries;
    std::vector<uint32_t> m_zsizes;
};

}  // namespace hp
