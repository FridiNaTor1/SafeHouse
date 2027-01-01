#pragma once
// Sly 1's disc as the installer and the launcher see it: the original, or a changed one (a fan translation: another
// executable, other levels) whose files still stand where the game's own tables say. Changed discs are installed too;
// what reads the disc's files fails with an error when one of them does not decode.
//
// The European, Japanese and Korean levels carry the menus' strings (the PLOC table), so a changed disc's are kept with
// its levels. The USA game has them in its executable, which is not installed: sly1ChangedStrings reads those that
// differ, under the numbers of that table, and the installer writes them to Text/English.json in the installation
// (Sly1/Sly1-Release/safehouse/textmod.cpp reads it, under the player's own text mods).
#include "install.h"
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cane {

enum class Sly1DiscState {
    Unsupported,  // not one of the four discs, cut short, or its files are not where its tables say
    Original,
    Changed,
};

// Every level file the executable names lies inside the image. (All four discs' executables are one segment: the
// address 0x100000 at the file's 0x1000. A level's record starts with a file descriptor for each language.)
inline bool sly1LevelsInside(const Sly1Disc& disc, const std::vector<uint8_t>& program, uint64_t imageSize) {
    struct Table { const char* bootFile; uint32_t address, record, slots; };
    static constexpr Table tables[] = {{"SCUS_971.98", 0x247af0, 44, 1}, {"SCES_509.17", 0x2490f0, 172, 5},
                                       {"SCPS_150.36", 0x249330, 76, 2}, {"SCKA_200.04", 0x249c70, 44, 1}};
    for (const Table& t : tables) {
        if (std::string_view(t.bootFile) != disc.bootFile) continue;
        const size_t first = t.address - 0x100000 + 0x1000;
        if (program.size() < first + 46 * size_t(t.record)) return false;
        for (size_t level = 0; level < 46; ++level)
            for (size_t slot = 0; slot < t.slots; ++slot) {
                const uint8_t* d = program.data() + first + level * t.record + slot * 32;
                const uint64_t sector = le32(d) ^ le32(d + 20), size = le32(d + 4) ^ le32(d + 28);
                if (sector < 16 || size < 16 || size > 64u << 20 || sector * kIsoSector + size > imageSize) return false;
            }
        return true;
    }
    return false;
}

// `program`: receives the executable when the disc is supported.
inline Sly1DiscState checkSly1Disc(const Sly1Disc& disc, const IsoVolume& volume, const DiscReader& read, uint64_t imageSize,
                                   std::vector<uint8_t>* program = nullptr) {
    const IsoFile* exe = volume.find(disc.bootFile);
    if (!exe || imageSize < uint64_t(volume.blocks) * kIsoSector || exe->size < disc.executableSize || exe->size > 16u << 20)
        return Sly1DiscState::Unsupported;
    std::vector<uint8_t> data(exe->size);
    if (!read(uint64_t(exe->sector) * kIsoSector, data.data(), data.size())) return Sly1DiscState::Unsupported;
    const bool original = exe->size == disc.executableSize && volume.blocks == disc.volumeBlocks &&
                          picosha2::hash256_hex_string(data) == disc.sha256;
    if (!original && !sly1LevelsInside(disc, data, imageSize)) return Sly1DiscState::Unsupported;
    if (program) *program = std::move(data);
    return original ? Sly1DiscState::Original : Sly1DiscState::Changed;
}

// The USA disc's level files by their place in its table: the names the game's folders have, whatever a changed
// executable calls the levels.
inline constexpr std::array<const char*, 46> sly1LevelNames = {
    "Splash", "Paris", "The Hideout", "A Stealthy Approach", "Prowling the Grounds", "High Class Heist",
    "Into the Machine", "A Cunning Disguise", "The Fire Down Below", "Treasure in the Depths",
    "The Gunboat Graveyard", "The Eye of the Storm", "A Rocky Start", "Muggshot's Turf", "Boneyard Casino",
    "Murray's Big Gamble", "At the Dog Track", "Two to Tango", "Straight to the Top", "Back Alley Heist",
    "Last Call", "The Dread Swamp Path", "The Swamp's Dark Center", "The Lair of the Beast", "A Grave Undertaking",
    "Piranha Lake", "Descent into Danger", "A Ghastly Voyage", "Down Home Cooking", "A Deadly Dance",
    "A Perilous Ascent", "Inside the Stronghold", "Flaming Temple of Flame", "The Unseen Foe",
    "The King of the Hill", "Rapid Fire Assault", "Duel by the Dragon", "A Desperate Race", "Flame Fu!",
    "A Hazardous Path", "Burning Rubber", "A Daring Rescue", "Bentley Comes Through", "A Temporary Truce",
    "Sinking Peril", "A Strange Reunion",
};

// A string of the USA executable: its number in the PLOC table, where the executable points to it (0: only its code
// does), where it stands in the original, and the original's FNV-1a (the strings themselves are the game's).
struct Sly1String {
    uint16_t id;
    uint32_t pointer, place, hash;
};
inline constexpr Sly1String sly1UsaStrings[] = {
    {1, 0x17547c, 0x14df38, 0x9559ef66u}, {3, 0x175480, 0x14df60, 0xdcce9f5au}, {4, 0x175484, 0x14df80, 0x83fed46eu}, {11, 0x0, 0x14def0, 0x3f9f9a7du},
    {22, 0x0, 0x14b7a8, 0x8bae2014u}, {23, 0x0, 0x14b7b8, 0xdfc15c06u}, {24, 0x0, 0x14b7b0, 0x11559cc1u}, {25, 0x148b14, 0x14b2d0, 0xefe8e986u},
    {26, 0x148b40, 0x14b2d8, 0x854fb31fu}, {27, 0x148b6c, 0x14b2e8, 0x387c0538u}, {28, 0x148b98, 0x14b2f8, 0x081c3ce2u}, {29, 0x148bc4, 0x14b310, 0xd93e2446u},
    {30, 0x148bf0, 0x14b328, 0x4d797698u}, {31, 0x148c1c, 0x14b340, 0x61b815bdu}, {32, 0x148c48, 0x14b358, 0x3debaf7fu}, {33, 0x148c74, 0x14b370, 0x58228979u},
    {34, 0x148ca0, 0x14b388, 0x473a787au}, {35, 0x148ccc, 0x14b3a0, 0x7bf73e29u}, {36, 0x148cf8, 0x14b3b8, 0x02968594u}, {37, 0x148d24, 0x14b3d0, 0xd0e0b660u},
    {38, 0x148d50, 0x14b3e0, 0x525c8adau}, {39, 0x148d7c, 0x14b3f0, 0x90077dc2u}, {40, 0x148da8, 0x14b400, 0x7aa5e98bu}, {41, 0x148dd4, 0x14b418, 0xd0010956u},
    {42, 0x148e00, 0x14b430, 0x851ed02bu}, {43, 0x148e2c, 0x14b440, 0x91744cc4u}, {44, 0x148e58, 0x14b458, 0x8fe5a99eu}, {45, 0x148e84, 0x14b470, 0x38776cebu},
    {46, 0x148eb0, 0x14b480, 0xd9285ec7u}, {47, 0x148edc, 0x14b498, 0x3564074bu}, {48, 0x148f08, 0x14b4b0, 0x2e6b4171u}, {49, 0x148f34, 0x14b4c8, 0x1ffcc913u},
    {50, 0x148f60, 0x14b4e0, 0x1584cea7u}, {51, 0x148f8c, 0x14b4f0, 0xbbc1aca4u}, {52, 0x148fb8, 0x14b508, 0x5724ef77u}, {53, 0x148fe4, 0x14b520, 0xec8f9fd8u},
    {54, 0x149010, 0x14b538, 0xa98ca35eu}, {55, 0x14903c, 0x14b548, 0x7155ead3u}, {56, 0x149068, 0x14b560, 0xfca99b54u}, {57, 0x149094, 0x14b578, 0x94f069deu},
    {58, 0x1490c0, 0x14b590, 0xb112bb3au}, {59, 0x1490ec, 0x14b5a0, 0xbaa5710au}, {60, 0x149118, 0x14b5b8, 0x0dd5ebecu}, {61, 0x149144, 0x14b5d0, 0x555a0ebau},
    {62, 0x149170, 0x14b5e8, 0xd12a09deu}, {63, 0x14919c, 0x14b600, 0x9ec22b6cu}, {64, 0x1491c8, 0x14b610, 0x66c88e30u}, {65, 0x1491f4, 0x14b628, 0xf2aa4ac2u},
    {66, 0x149220, 0x14b638, 0x861e0a82u}, {67, 0x14924c, 0x14b648, 0xacc812bcu}, {68, 0x149278, 0x14b660, 0xf116b056u}, {69, 0x1492a4, 0x14b678, 0xf80295b4u},
    {70, 0x1492d0, 0x14b688, 0xa2411778u}, {79, 0x0, 0x14ace8, 0x7f2c2a34u}, {80, 0x0, 0x14acf0, 0x62399752u}, {83, 0x16ad50, 0x14c660, 0xde281febu},
    {84, 0x16ad68, 0x14c668, 0xbb6b94f3u}, {85, 0x16ad80, 0x14c680, 0x8b59b9fau}, {86, 0x16ad98, 0x14c690, 0x3b49fb8cu}, {89, 0x16ade0, 0x14c888, 0xb109ae71u},
    {90, 0x16adf8, 0x14c908, 0x8cb10d2eu}, {92, 0x16ae28, 0x14caa8, 0xcf2cd06au}, {93, 0x16ae40, 0x14cb38, 0x30890315u}, {94, 0x16ae58, 0x14cc48, 0x538b912au},
    {95, 0x16ae70, 0x14cc58, 0xfadead8au}, {96, 0x16ae88, 0x14cca8, 0x4e011024u}, {97, 0x16aea0, 0x14ccb8, 0x47e10964u}, {98, 0x16aeb8, 0x14cce0, 0xcfba9794u},
    {99, 0x16aed0, 0x14cd70, 0x9aad9c31u}, {100, 0x16aee8, 0x14cd80, 0xd9471869u}, {101, 0x16af00, 0x14cd90, 0x1015c1c9u}, {106, 0x16af78, 0x14cfb0, 0x353e0d45u},
    {107, 0x16af90, 0x14cfb8, 0x574d904fu}, {108, 0x16afa8, 0x14cfe8, 0x1a7de61fu}, {109, 0x16afc0, 0x14cfe8, 0x1a7de61fu}, {110, 0x16afd8, 0x14cff8, 0x3ec874e5u},
    {111, 0x16aff0, 0x14d078, 0x78744421u}, {112, 0x16b008, 0x14d0c0, 0x16d866e7u}, {113, 0x16b020, 0x14d110, 0x6b367c00u}, {114, 0x16b038, 0x14d150, 0xf6f22637u},
    {117, 0x16b068, 0x14d1c0, 0xb3a43630u}, {118, 0x16b06c, 0x14d1c8, 0x61e6be1au}, {119, 0x16b070, 0x14d1d0, 0xab43d664u}, {120, 0x16b074, 0x14d1e0, 0x7579f39eu},
    {121, 0x16b078, 0x14d1f0, 0x499285feu}, {122, 0x16b07c, 0x14d200, 0x5e854699u}, {123, 0x16b080, 0x14d210, 0xdd171e55u}, {124, 0x16b084, 0x14d220, 0xf1f5d10du},
    {125, 0x16b088, 0x14d230, 0xb81802b8u}, {126, 0x16b0a0, 0x14d240, 0x47a57d6eu}, {127, 0x16b0ac, 0x14d258, 0xc2954bc2u}, {128, 0x16b0b0, 0x14d260, 0x687d7cd1u},
    {129, 0x16b0b4, 0x14d270, 0xeb6199f8u}, {130, 0x16b0b8, 0x14d280, 0xbe3bc97au}, {131, 0x16b0bc, 0x14d290, 0x76ed5e3fu}, {132, 0x16b0c0, 0x14d2a0, 0xebef31b2u},
    {133, 0x16b0c4, 0x14d2b0, 0xa04aca93u}, {136, 0x16b0e0, 0x14d2c8, 0xa737e710u}, {137, 0x16b0e4, 0x14d2d8, 0x5b902aacu}, {138, 0x16b0e8, 0x14d2e8, 0x3584b91du},
    {139, 0x16b0ec, 0x14d2f8, 0x8adc2959u}, {140, 0x16b0f0, 0x14d308, 0xdba19957u}, {141, 0x16b0f4, 0x14d318, 0x0050b99bu}, {142, 0x16b0f8, 0x14d328, 0x4f31e229u},
    {143, 0x16b0fc, 0x14d340, 0x298b7966u}, {144, 0x16b100, 0x14d350, 0x83d6c44bu}, {145, 0x16b104, 0x14d378, 0xad8673eau}, {146, 0x16b108, 0x14d398, 0x537c920fu},
    {147, 0x16b10c, 0x14d3b8, 0x444ab386u}, {148, 0x16b110, 0x14d3d8, 0xb08b0918u}, {149, 0x16b114, 0x14d3f8, 0xf2c4b111u}, {162, 0x175f58, 0x14eb20, 0x29d85a9fu},
    {163, 0x175f5c, 0x14eb30, 0xa0f99286u}, {164, 0x175f60, 0x14eb40, 0xe78f7ef0u}, {165, 0x175f64, 0x14eb50, 0x927bbddeu}, {166, 0x175f68, 0x14eb60, 0xb372e4c7u},
    {167, 0x175f6c, 0x14eb70, 0xbcd32c3fu}, {168, 0x175f70, 0x14eb80, 0x37367ac9u}, {169, 0x0, 0x14f198, 0x870bf13du}, {170, 0x0, 0x14f140, 0x1d26c869u},
    {173, 0x16a9c0, 0x14c438, 0xca31ff8cu}, {174, 0x16a9c4, 0x14c450, 0x539811aau}, {175, 0x16a9c8, 0x14c468, 0x16f2ab2au}, {176, 0x16a9cc, 0x14c488, 0x2d851af6u},
    {177, 0x16a9d0, 0x14c4a0, 0x0eebbbf4u}, {178, 0x16a9d4, 0x14c4b0, 0x65c3b79du}, {179, 0x16a9d8, 0x14c4c8, 0x958c8cf7u}, {180, 0x16a9dc, 0x14c4e0, 0x7157a488u},
    {181, 0x16a9e0, 0x14c4f0, 0xa4b2c2d9u}, {182, 0x16a9e4, 0x14c500, 0x89877534u}, {183, 0x16a9e8, 0x14c510, 0x45814b12u}, {184, 0x16a9ec, 0x14c520, 0x2da9b1fbu},
    {185, 0x16a9f0, 0x14c538, 0x1ed01289u}, {186, 0x16a9f4, 0x14c550, 0x9574fba1u}, {187, 0x16a9f8, 0x14c560, 0x5dc672dau}, {188, 0x16a9fc, 0x14c578, 0x0f9ade75u},
};

// The strings a changed USA executable has in place of the original's (UTF-8: the game's letters are single bytes).
inline std::vector<std::pair<int, std::string>> sly1ChangedStrings(const std::vector<uint8_t>& program) {
    std::vector<std::pair<int, std::string>> out;
    for (const Sly1String& s : sly1UsaStrings) {
        size_t at = s.place;
        if (s.pointer && s.pointer + 4 <= program.size()) {
            const uint32_t address = le32(program.data() + s.pointer);
            at = address >= 0x100000 ? size_t(address) - 0x100000 + 0x1000 : program.size();
        }
        uint32_t hash = 2166136261u;
        std::string text;
        size_t end = at;
        for (; end < program.size() && program[end] && end - at < 1024; ++end) {
            const uint8_t c = program[end];
            hash = (hash ^ c) * 16777619u;
            if (c < 0x80) text += char(c);
            else {
                text += char(0xc0 | (c >> 6));
                text += char(0x80 | (c & 0x3f));
            }
        }
        if (end >= program.size() || program[end] || text.empty() || hash == s.hash) continue;
        out.emplace_back(s.id, std::move(text));
    }
    return out;
}

} // namespace cane
