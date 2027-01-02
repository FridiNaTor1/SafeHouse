#pragma once

#include <atomic>
#include <memory>
#include <utility>

namespace slyforge::dev {
// Some libc++ targets still only implement the shared_ptr free functions.
template<class Entry>
class PublishedEntry {
public:
#if defined(__cpp_lib_atomic_shared_ptr) && __cpp_lib_atomic_shared_ptr >= 201711L
    Entry load() const { return value.load(); }
    void store(Entry entry) { value.store(std::move(entry)); }
private:
    std::atomic<Entry> value{};
#else
    Entry load() const { return std::atomic_load(&value); }
    void store(Entry entry) { std::atomic_store(&value, std::move(entry)); }
private:
    Entry value{};
#endif
};
}
