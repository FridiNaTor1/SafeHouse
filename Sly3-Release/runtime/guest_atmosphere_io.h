#pragma once
#include "library.h"
#include "../guest_package.h"
#include "../mod_atmosphere_io.h"
#include <algorithm>

namespace slyforge::library {
inline constexpr size_t atmosphereLimit = 16 * 1024;

inline void parseAtmospheres(Package& package, const nlohmann::json& entries,
                             const nlohmann::json& regions) {
    auto check = preflight::Reader::require;
    check(entries.is_object() && !entries.empty() && entries.size() <= 2 &&
          regions.is_array() && !regions.empty() && regions.size() <= 2 &&
          std::all_of(regions.begin(), regions.end(), [](const auto& r) { return r == "Europe" || r == "USA"; }),
          "invalid atmosphere editions");
    for (const auto& [edition, records] : entries.items()) {
        check(std::find(regions.begin(), regions.end(), edition) != regions.end() &&
              records.is_array() && !records.empty(), "missing or unsupported atmosphere edition");
        int previous = -1;
        for (const auto& record : records) {
            // Sly 3 uses the same fixed 0..CWORLD-1 table in both editions.
            check(record.is_number_integer() && record.get<uint64_t>() < 40 && record.get<int>() > previous,
                  "invalid or repeated atmosphere world");
            previous = record.get<int>();
            package.atmospheres.push_back({edition, previous, {}});
        }
    }
}

inline std::shared_ptr<const Atmosphere> readAtmosphere(const std::vector<uint8_t>& bytes, int record) {
    auto check = preflight::Reader::require;
    check(!bytes.empty() && bytes.size() <= atmosphereLimit && bytes.front() != 0xef &&
          std::find(bytes.begin(), bytes.end(), 0) == bytes.end() &&
          std::find(bytes.begin(), bytes.end(), '\\') == bytes.end(), "invalid atmosphere data");
    const auto data = GuestJson(bytes);
    auto value = std::make_shared<Atmosphere>();
    // The Studio v1 schema is closed. Reuse the game's field ranges and defaults.
    size_t fields = 2 + size_t(data.contains("waterAreas"));
    atmosphere_file::fields(*value, [&](const char* key, const auto&, double, double) {
        fields += data.contains(key);
    });
    check(fields == data.size() && data.at("version").is_number_integer() && data.at("world").is_number_integer() &&
          atmosphere_file::decode(data, record, *value), "invalid atmosphere profile or world");
    return value;
}
} // namespace slyforge::library
