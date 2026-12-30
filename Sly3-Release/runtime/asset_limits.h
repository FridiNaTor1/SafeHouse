#pragma once
#include "../../tools/SlyForgeSDK/guest/include/sly/assets.h"
#include <cstddef>
#include <string_view>

namespace slyforge::assetLimits {
// Match the Studio package reader. A built-in attachment or vehicle body
// has a separate slot and retains the same single-file limit.
inline constexpr std::size_t privateCount = 32;
inline constexpr std::size_t fileBytes = 1024 * 1024;
inline constexpr std::size_t privateBytes = 8 * fileBytes;
inline constexpr std::size_t residentImageBytes = 32 * 1024 * 1024;

inline bool privateId(std::string_view key) {
    const bool device = key=="con" || key=="nul" || key=="prn" || key=="aux" ||
        (key.size()==4 && (key.starts_with("lpt") || key.starts_with("com")) &&
         key.back()>='0' && key.back()<='9');
    return !device && !key.empty() && key.size()<=sly::assets::MaxId &&
        key!="body" && key!="attachment" &&
        key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")==key.npos;
}
}
