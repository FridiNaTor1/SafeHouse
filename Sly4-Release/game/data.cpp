// The user's installed copy. See data.h.
#include "data.h"

#include "xmb.h"

#include <algorithm>

namespace cane::sly4 {

hp::Bytes readMember(const Assets& assets, const std::string& path, uint64_t limit) {
    auto bytes = assets.tryRead(path, limit);
    if (!bytes) throw std::runtime_error("Missing archive member " + path);
    return std::move(*bytes);
}

ape::XmblDocument readXmb(hp::Bytes bytes, const std::string& path) {
    if (bytes.size() > maxXmbSize) throw std::runtime_error("XMB exceeds its size limit: " + path);
    const auto parsed = hp::XmbDoc::parse(bytes);
    ape::XmblDocument document;
    if (!document.LoadFromBytes(parsed.littleEndian ? std::move(bytes) : hp::XmbDoc::toLittleEndian(bytes)) ||
        document.RootCount() != parsed.roots.size())
        throw std::runtime_error("Could not open the runtime XMB document " + path);
    return document;
}

ape::XmblDocument readXmb(const Assets& assets, const std::string& path) {
    ape::BlobCodec codec{};
    auto stored = assets.tryReadStored(path, maxXmbSize, &codec);
    if (!stored) throw std::runtime_error("Missing archive member " + path);
    if (codec != ape::BlobCodec::Xmb) return readXmb(readMember(assets, path, maxXmbSize), path);
    // (installed as XMBL: the runtime's form, no conversion)
    ape::XmblDocument document;
    if (!document.LoadFromBytes(std::move(*stored))) throw std::runtime_error("Could not open the runtime XMB document " + path);
    return document;
}

fs::path installedFile(const fs::path& root, const nlohmann::json& manifest, const std::string& path) {
    const auto& files = manifest.at("files");
    const auto entry = std::find_if(files.begin(), files.end(), [&](const auto& file) { return file.at("path") == path; });
    if (entry == files.end()) throw std::runtime_error("The installation manifest has no " + path + ". Reinstall from the full disc.");
    const auto file = paths::ioPath(safeAssetPath(root, path));
    if (!fs::is_regular_file(file)) throw std::runtime_error("The installed file " + path + " is missing.");
    if (!entry->at("size").is_number_unsigned() || entry->at("size") != fs::file_size(file))
        throw std::runtime_error("The size of " + path + " does not match the installation manifest.");
    return file;
}

}  // namespace cane::sly4
