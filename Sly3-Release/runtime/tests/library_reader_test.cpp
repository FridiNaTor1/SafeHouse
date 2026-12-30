// Standalone probe for library_reader_test.py. No game assets or WAMR execution.
#include "../library_reader.h"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) return 2;
    namespace lib = slyforge::library;
    const auto root = std::filesystem::path(argv[1]);
    const auto packages = lib::discover(root, argv[2], {}, argc == 4 ? argv[3] : "");
    auto results = lib::Json::array();
    for (const auto& pkg : packages) {
#ifdef _WIN32
        // Every approved streamed asset must stay write-locked for the package lifetime.
        for (const auto& file : pkg.files) {
            const auto path = root / "Packages" / pkg.id / "files" / file;
            auto handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle != INVALID_HANDLE_VALUE) {
                CloseHandle(handle);
                std::cerr << "Unlocked asset " << file << '\n';
                return 3;
            }
            if (GetLastError() != ERROR_SHARING_VIOLATION) return 4;
        }
#endif
        results.push_back({{"id",pkg.id},{"kind",pkg.kind},{"key",pkg.key},{"files",pkg.files},
            {"worldRead",pkg.worldRead},{"module",cane::sha256Hex(pkg.module.data(),pkg.module.size())}});
    }
    std::cout << results.dump() << '\n';
    return 0;
}
