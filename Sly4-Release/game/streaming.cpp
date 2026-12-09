#include "streaming.h"

#include "ftd.h"
#include "hackpack/hp_hknative_build.h"
#include "name_hash.h"

#include <cstring>
#include <set>
#include <stdexcept>

namespace cane::sly4 {
namespace {

void put32(hp::Bytes& out, uint32_t v) {
    for (unsigned s = 0; s < 32; s += 8) out.push_back(uint8_t(v >> s));
}

// a chunk at the end of raw: tag, size (payload + 4), payload
hp::CookedChunk appendLeaf(hp::Bytes& raw, const char* tag, std::span<const uint8_t> payload) {
    raw.insert(raw.end(), (16 - (raw.size() + 8) % 16) % 16, 0);
    hp::CookedChunk c;
    std::memcpy(c.tag, tag, 4);
    c.offset = uint32_t(raw.size());
    c.size = uint32_t(payload.size() + 4);
    raw.insert(raw.end(), tag, tag + 4);
    put32(raw, c.size);
    raw.insert(raw.end(), payload.begin(), payload.end());
    return c;
}

std::string baseName(const std::string& path) {
    std::string n = path.substr(path.find_last_of("/\\") + 1);
    if (n.size() > 9 && n.compare(n.size() - 9, 9, ".anim.hkx") == 0) n.resize(n.size() - 9);
    return n;
}

}  // namespace

StreamedAnims addStreamedAnimations(hp::Cooked& cooked, std::span<const uint8_t> ftd) {
    StreamedAnims out;
    if (cooked.roots.empty()) return out;
    hp::CookedChunk* profile = nullptr;
    for (auto& prof : cooked.roots[0].children)
        if (prof.name() == "PROF")
            for (const auto& it : prof.children)
                if (it.name() == "PRFN" && hp::Cooked::headerPath(cooked.raw, it) == "Havok Anim") profile = &prof;
    if (!profile) return out;
    // the game finds an animation by the hash of its AnimSet AnimName; an FTD's directory hash is that key,
    // which can differ from its file's name (Murray_Combat_PunchCharge_SpinAttack_Start.anim.hkx is the AnimSet's
    // Murray_Attack_SpinAttack_Start, Rioichi_AttackCombo_DualCaneSlash_Start is Rioichi_Attack_DualCaneSlash_Start,
    // ~180 of the characters' clips): the keys present are compared, and the key goes into the header (+132)
    std::set<uint32_t> present;
    for (const auto& it : profile->children)
        if (it.name() == "HKAF" && it.children.size() == 2) {
            const auto& h = it.children[0];
            if (h.payloadSize() >= 136) {
                uint32_t key;
                std::memcpy(&key, &cooked.raw[h.payloadOffset() + 132], 4);
                present.insert(key);
            } else if (h.payloadSize() > 1)
                present.insert(ape::HashName(std::string(reinterpret_cast<const char*>(&cooked.raw[h.payloadOffset() + 1]),
                                                         strnlen(reinterpret_cast<const char*>(&cooked.raw[h.payloadOffset() + 1]),
                                                                 std::min<size_t>(64, h.payloadSize() - 1)))));
        }
    for (const FtdEntry& e : readFtdDirectory(ftd)) {
        if (!e.name.ends_with(".anim.hkx")) continue;
        const std::string name = baseName(e.name);
        if (name.size() > 63 || present.count(e.hash)) {
            ++out.present;
            continue;
        }
        std::optional<hp::Bytes> native;
        try {
            native = hp::hkn::buildNative(hp::Bytes(ftd.begin() + long(e.offset), ftd.begin() + long(e.offset + e.size)));
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception&) {
        }
        if (!native) {
            ++out.failed;
            continue;
        }
        // HKAH: a zero byte, the name (64), the source path (64) + padding as the level's own, then the key (u32 at
        // +132, the FTD's hash: world::AnimLib)
        hp::Bytes header(136, 0);
        std::memcpy(header.data() + 1, name.data(), name.size());
        const std::string path = e.name.substr(0, 63);
        std::memcpy(header.data() + 65, path.data(), path.size());
        std::memcpy(header.data() + 132, &e.hash, 4);
        if (uint64_t(cooked.raw.size()) + native->size() + 512 > 0xffffffffu)
            throw std::runtime_error("Streamed animations exceed the cooked level size limit.");
        hp::CookedChunk file;
        std::memcpy(file.tag, "HKAF", 4);
        file.container = true;
        cooked.raw.insert(cooked.raw.end(), (16 - cooked.raw.size() % 16) % 16, 0);
        file.offset = uint32_t(cooked.raw.size());
        cooked.raw.insert(cooked.raw.end(), {'H', 'K', 'A', 'F', 0, 0, 0, 0});
        file.children.push_back(appendLeaf(cooked.raw, "HKAH", header));
        file.children.push_back(appendLeaf(cooked.raw, "HKAD", *native));
        file.size = uint32_t(cooked.raw.size() - file.offset - 4);
        std::memcpy(&cooked.raw[file.offset + 4], &file.size, 4);
        profile->children.push_back(std::move(file));
        present.insert(e.hash);
        ++out.added;
    }
    // (the installed scene table names the level's chunks by their depth-first index: added chunks shift them, so the
    // level is read by the chunk walk instead)
    if (out.added) cooked.sceneTable.clear();
    return out;
}

}  // namespace cane::sly4
