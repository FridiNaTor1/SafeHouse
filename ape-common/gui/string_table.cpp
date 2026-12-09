#include "string_table.h"

#include "../string_table.h"

namespace gui {

bool StringTable::Load(std::span<const uint8_t> bytes) {
    auto table = hp::StringTable::parse(bytes);
    if (!table) return false;
    std::map<uint32_t, std::string> strings;
    for (auto& [key, text] : table->entries)
        strings.insert_or_assign(key, std::move(text));
    strings_.swap(strings);
    return true;
}

const char* StringTable::Find(uint32_t key) const {
    const auto it = strings_.find(key);
    return it == strings_.end() ? nullptr : it->second.c_str();
}

} // namespace gui
