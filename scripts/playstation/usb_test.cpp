// Synthetic ISO9660 fixtures, no disc data. Run only on the host.
#include "ps4/usb_discs.h"
#include <cassert>
#include <chrono>
#include <iostream>

namespace fs = std::filesystem;
constexpr size_t sector = cane::kIsoSector;

static void image(const fs::path& file, const std::string& serial, bool complete = true)
{
    fs::create_directories(file.parent_path());
    std::vector<char> data(21 * sector);
    auto put = [](char* p, uint32_t v) {
        for (int i = 0; i < 4; ++i) p[i] = char(v >> (8 * i));
    };
    auto pvd = data.data() + 16 * sector;
    std::memcpy(pvd, "\1CD001\1", 7);
    put(pvd + 80, complete ? 32768 : 32769);
    put(pvd + 158, 18);
    put(pvd + 166, sector);
    auto rec = data.data() + 18 * sector;
    auto add = [&](const std::string& name, unsigned block, unsigned size) {
        rec[0] = 48;
        put(rec + 2, block);
        put(rec + 10, size);
        rec[32] = char(name.size());
        std::memcpy(rec + 33, name.data(), name.size());
        rec += 48;
    };
    const auto cnf = "BOOT2 = cdrom0:\\" + serial + ";1\r\n";
    add("SYSTEM.CNF;1", 19, unsigned(cnf.size()));
    add(serial + ";1", 20, 1);
    std::memcpy(data.data() + 19 * sector, cnf.data(), cnf.size());
    std::ofstream out(file, std::ios::binary);
    out.write(data.data(), data.size());
    out.seekp(64 * 1024 * 1024 - 1);
    out.put(0);
    out.close();
    assert(out);
}

int main()
{
    const auto root = fs::temp_directory_path() /
        ("safehouse-usb-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(root)) return 1;
    struct Cleanup { fs::path root; ~Cleanup() { std::error_code ec; fs::remove_all(root, ec); } } cleanup{root};
    std::atomic<bool> stop{false};
    auto scan = [&] { return cane::ps4::scanUsb(stop, root); };
    assert(scan().empty());
    const auto pal = root / "usb0/SafeHouse/PS2/My Disc.ISO";
    const auto usa = root / "usb1/Sly3.iso";
    image(pal, "SCES_534.09");
    image(usa, "SCUS_974.64");
    image(root / "usb0/demo.iso", "SCED_538.02");
    image(root / "usb0/bad.iso", "SCES_534.09", false);
    image(root / "usb0/one/two/three/ignored.iso", "SCES_534.09");
    image(root / "usb0/.hidden/a.iso", "SCES_534.09");
    image(root / "usb0/renamed.txt", "SCES_534.09");
    std::error_code ec;
    fs::create_symlink(usa, root / "usb0/link.iso", ec);
    const auto discs = scan();
    assert(discs.size() == 2 && discs[0].path == pal && discs[1].path == usa);
    assert(discs[0].identity.bootFile == "SCES_534.09" && discs[1].identity.bootFile == "SCUS_974.64");
    stop = true;
    assert(scan().empty());
    stop = false;
    fs::rename(root / "usb0", root / "removed");
    assert(scan().size() == 1);
    const auto stamp = fs::last_write_time(usa);
    image(usa, "SCES_534.09");
    fs::last_write_time(usa, stamp);
    assert(scan().at(0).identity.bootFile == "SCES_534.09");
    fs::remove(usa);
    assert(scan().empty());
    std::cout << "USB discovery tests passed\n";
}
