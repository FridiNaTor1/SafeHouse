#pragma once

#include "bytes.h"

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace hp {

struct Source {
    virtual ~Source() = default;
    virtual uint64_t size() const = 0;
    virtual void read(uint64_t offset, void* out, size_t len) const = 0;
    Bytes readAll() const {
        Bytes b(static_cast<size_t>(size()));
        if (!b.empty()) read(0, b.data(), b.size());
        return b;
    }
    Bytes readRange(uint64_t offset, size_t len) const {
        Bytes b(len);
        if (len) read(offset, b.data(), len);
        return b;
    }
};
using SourcePtr = std::shared_ptr<const Source>;

class FileSource : public Source {
public:
    explicit FileSource(const std::filesystem::path& p) : m_path(p), m_f(p, std::ios::binary) {
        if (!m_f) throw std::runtime_error("Cannot open " + p.string());
        m_size = std::filesystem::file_size(p);
    }
    uint64_t size() const override { return m_size; }
    void read(uint64_t offset, void* out, size_t len) const override {
        if (offset + len > m_size) throw std::runtime_error("Read past the end of " + m_path.string());
        std::lock_guard lock(m_mutex);
        m_f.seekg(std::streamoff(offset));
        m_f.read(static_cast<char*>(out), std::streamsize(len));
        if (!m_f) throw std::runtime_error("Read error in " + m_path.string());
    }

private:
    std::filesystem::path m_path;
    mutable std::ifstream m_f;
    mutable std::mutex m_mutex;
    uint64_t m_size = 0;
};

class MemorySource : public Source {
public:
    explicit MemorySource(Bytes b) : m_b(std::move(b)) {}
    uint64_t size() const override { return m_b.size(); }
    void read(uint64_t offset, void* out, size_t len) const override {
        if (offset + len > m_b.size()) throw std::runtime_error("Read past the end of a memory source");
        std::memcpy(out, m_b.data() + offset, len);
    }
    const Bytes& bytes() const { return m_b; }

private:
    Bytes m_b;
};

}  // namespace hp
