#include "apefs.h"

#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>

#include "ape.h"

namespace ape {

namespace {
bool readWhole(const fs::path& p, Bytes& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const auto n = f.tellg();
    f.seekg(0);
    out.resize(size_t(n));
    return bool(f.read(reinterpret_cast<char*>(out.data()), n));
}
} // namespace

// ---------------------------------------------------------------- ApeFile
size_t ApeFile::Read(void* dst, size_t n) {
    return m_cursor.Read(m_data, dst, n);
}
bool ApeFile::Seek(int64_t offset, int whence) {
    return m_cursor.Seek(m_data.size(), offset, whence);
}

// ---------------------------------------------------------------- ApeFs
std::string ApeFs::Normalize(std::string_view path) {
    return NormalizeArchivePath(path);
}

bool ApeFs::Mount(const fs::path& root, std::string* why, bool hackpackVersion) {
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (!m_pack.Mount(root / "data", why)) return false;
    // the manifest's license ("full" / "trial") and asset version: plain text searches, the manifest is our own JSON
    Bytes manifest;
    m_license = "trial";
    if (readWhole(root / "installation.json", manifest)) {
        const std::string text(manifest.begin(), manifest.end());
        if (text.find("\"license\": \"full\"") != std::string::npos || text.find("\"license\":\"full\"") != std::string::npos) m_license = "full";
        // asset version 4: the Havok data the runtime reads is in our native tables (codec 7); older installs need
        // the generic Havok reader, which only the developer tools keep. 5: the levels' scene tables (codec 8) and the
        // render data read in its stored forms (an older install's are the same, but without the tables)
        if (const size_t k = text.find("\"asset_version\""); hackpackVersion && k != std::string::npos) {
            const size_t c = text.find(':', k);
            if (c != std::string::npos && std::atoi(text.c_str() + c + 1) < kMinAssetVersion)
                return m_pack.Unmount(), fail("the installation is from an older version (asset version " + std::to_string(std::atoi(text.c_str() + c + 1)) +
                                             "): reinstall the game");
        }
    }
    m_root = root;
    return true;
}

bool ApeFs::Exists(std::string_view path) const { return m_pack.Find(path) != nullptr; }

std::unique_ptr<ApeFile> ApeFs::Open(std::string_view path, const char* mode) const {
    if (mode && (std::strchr(mode, 'w') || std::strchr(mode, 'a'))) return nullptr;   // the archive is read-only
    auto file = std::make_unique<ApeFile>();
    file->m_path = std::string(path);
    if (path.size() > 4 && (path.substr(0, 4) == "MEM:" || path.substr(0, 4) == "mem:")) {
        // the executable's embedded files, copied by the installer
        if (!readWhole(m_root / "data" / "mem" / fs::path(std::string(path.substr(4))), file->m_data)) return nullptr;
        return file;
    }
    const InstallPack::File* f = m_pack.Find(path);
    if (!f || f->kind != 0) return nullptr;
    file->m_codec = BlobCodec(m_pack.BlobAt(f->first).codec);
    try {
        file->m_data = m_pack.ReadBlob(f->first);
    } catch (const std::exception&) {
        file->m_data.clear();   // (a damaged pack reads as an empty file, as before)
    }
    return file;
}

std::unique_ptr<CookedTree> ApeFs::OpenCooked(std::string_view path) const {
    return m_pack.OpenCooked(path);
}

ApeFs& Fs() {
    static ApeFs fs;
    return fs;
}

std::unique_ptr<ApeFile> ApeFile_Open(std::string_view path, const char* mode) {
    TraceCall("ApeFile_Open", "%.*s %s", int(path.size()), path.data(), mode ? mode : "");
    return Fs().Open(path, mode);
}

std::unique_ptr<ApeFile> ApeFile_LoadWhole(std::string_view path) {
    TraceCall("ApeZip_Open", "%.*s", int(path.size()), path.data());   // (no zip holds these: the shaders' only)
    return ApeFile_Open(path, "rb");
}

} // namespace ape
