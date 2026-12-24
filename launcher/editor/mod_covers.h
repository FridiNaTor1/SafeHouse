#pragma once

#include "../collection/scene.h"
#include "../../platform/mod_package.h"

#include <GLFW/glfw3.h>
#include <stb/stb_image.h>

namespace cane::ui {

inline std::filesystem::path modCoverPath(const mods::Manifest& package) {
    const auto cover = package.extra.find("cover");
    if (cover == package.extra.end() || *cover != "cover.png") return {};
    const auto path = package.dir / "cover.png";
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) ? path : std::filesystem::path{};
}

class ModCoverCache {
public:
    ~ModCoverCache() {
        // The launcher's GL context releases the textures if it has already been destroyed.
        if (!m_covers.empty() && !glfwGetCurrentContext())
            for (auto& [_, entry] : m_covers) entry.texture.id = 0;
    }

    void clear() { m_covers.clear(); }

    const collection::Tex* get(const std::filesystem::path& path) {
        if (path.empty()) return nullptr;
        const int frame = ImGui::GetFrameCount();
        if (const auto found = m_covers.find(path); found != m_covers.end()) {
            found->second.frame = frame;
            return found->second.texture ? &found->second.texture : nullptr;
        }
        if (m_covers.size() >= 24) {
            const auto older = std::min_element(m_covers.begin(), m_covers.end(),
                [](const auto& a, const auto& b) { return a.second.frame < b.second.frame; });
            if (older->second.frame == frame) return nullptr; // The draw lists still reference this frame's pictures.
            m_covers.erase(older);
        }

        auto [item, _] = m_covers.try_emplace(path);
        item->second.frame = frame;
        item->second.texture = collection::Tex(readImage(path));
        return item->second.texture ? &item->second.texture : nullptr;
    }

private:
    struct Entry {
        collection::Tex texture;
        int frame = 0;
    };

    static collection::Image readImage(const std::filesystem::path& path) {
        constexpr unsigned char pngSignature[] = {137, 80, 78, 71, 13, 10, 26, 10};
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec))) return {};
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || size < sizeof(pngSignature) || size > 16 * 1024 * 1024) return {};
        std::ifstream in(path, std::ios::binary);
        std::vector<unsigned char> data(static_cast<std::size_t>(size));
        if (!in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size))
            || !std::equal(std::begin(pngSignature), std::end(pngSignature), data.begin())) return {};

        int w = 0, h = 0;
        if (!stbi_info_from_memory(data.data(), int(data.size()), &w, &h, nullptr) || w < 1 || h < 1
            || w > 4096 || h > 4096 || std::int64_t(w) * h > 12 * 1024 * 1024) return {};
        std::unique_ptr<unsigned char, decltype(&stbi_image_free)> pixels(
            stbi_load_from_memory(data.data(), int(data.size()), &w, &h, nullptr, 4), stbi_image_free);
        if (!pixels) return {};

        // The card and detail popup share a small GPU copy. Preserve the aspect ratio of the source.
        const int largest = std::max({384, w, h});
        collection::Image thumbnail;
        thumbnail.width = std::max(1, w * 384 / largest);
        thumbnail.height = std::max(1, h * 384 / largest);
        thumbnail.rgba.resize(std::size_t(thumbnail.width) * thumbnail.height * 4);
        for (int y = 0; y < thumbnail.height; ++y) {
            const auto sourceRow = std::size_t(y * h / thumbnail.height) * w;
            const auto targetRow = std::size_t(y) * thumbnail.width;
            for (int x = 0; x < thumbnail.width; ++x)
                std::copy_n(pixels.get() + (sourceRow + x * w / thumbnail.width) * 4, 4,
                    thumbnail.rgba.data() + (targetRow + x) * 4);
        }
        return thumbnail;
    }

    std::map<std::filesystem::path, Entry> m_covers;
};
}  // namespace cane::ui
