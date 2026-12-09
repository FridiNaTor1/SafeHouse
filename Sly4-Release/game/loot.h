#pragma once
// A character's pockets and the loot a pickpocket takes out of them (the original's Inventory component, P1).
//
// The data (Scripts\Actors\Inventory.xmb and the actors' own Inventory.xmb):
// - an Inventory component (<Inventory Name="CompInventory_RatTrooper">) lists pocket groups (h_01698f69, parsed by
//   FUN_00265d60: the pocket's look and inventoryGroupDefName, inherited through cloneFrom);
// - a loot group (h_084da662, FUN_002650d8; cloneFrom copies the parent's entries first) lists the entries: a plain one
//   (h_8c04df57: EntityDefName, a count from h_d458e73e to h_d458e650) or a bonus one (h_70ed7ed3: a chance
//   h_c8b6fc4f of one weighted <Loot EntityDefName weight>).
// The component's init (FUN_00267058) makes one pocket per group and rolls each bonus entry once (FUN_00264f58: kept
// when the game's generator is within the chance, then a weighted pick). A pickpocket (FUN_00145f00 -> FUN_00268300)
// takes the current pocket's next entry: it spawns min + (a draw mod (max - min + 1)) of its EntityDefName
// (FUN_000f6a68, the spawn event 0x693b0159) and advances the cursor; a spent pocket moves on to the next one.
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "xmbl.h"

namespace ape { struct Rng; }

namespace cane::sly4 {

// the level's Inventory data by name (the components, pocket groups and loot groups of every entity document)
class LootLibrary {
public:
    void Build(const std::vector<const ape::XmblDocument*>& docs);
    ape::XmbNode Find(uint32_t tag, uint32_t name) const;
    bool Empty() const { return m_nodes.empty(); }
    static constexpr uint32_t kPocketGroup = 0x01698f69u, kLootGroup = 0x084da662u, kEntry = 0x8c04df57u, kBonus = 0x70ed7ed3u;
private:
    std::unordered_map<uint64_t, ape::XmbNode> m_nodes;   // (tag << 32 | name hash)
};

class Inventory {
public:
    struct Visual {
        std::string def, part, name;
        std::array<float, 3> position{}, rotation{};
        bool operator==(const Visual&) const = default;
    };
    struct Entry {
        struct BonusLoot {
            std::string def, visual;
            float weight = 0.5f;
        };
        std::string def;      // EntityDefName (0x700f12ad)
        Visual visual;
        int min = 1, max = 1;
        bool bonus = false;   // vf08 of the entry class (0xb1bfe8: true)
        bool hidePocket = false;
        float chance = 0.5f;  // h_c8b6fc4f (the constructor's 0.5)
        std::vector<BonusLoot> loot;   // <Loot EntityDefName weight> (at most 10)
    };
    // the component (<Inventory Name=...>) of that name; the bonus entries rolled with the game's generator
    bool Build(const LootLibrary& lib, const std::string& component, ape::Rng& rng);
    // a character definition's Inventory component (its <components><component Name>)
    static std::string ComponentOf(const ape::XmbNode& def, const LootLibrary& lib);
    // FUN_00268300 for the stationary take: the current entry's definition and count; false when the pockets are spent
    // (or the current entry is a bonus one: the stationary take leaves it, see loot.cpp)
    bool Take(ape::Rng& rng, std::string* def, int* count, size_t* pocket);
    // FUN_00268cc8 at the owner's death (FUN_00030ad0): the pockets from the current one are emptied; the
    // first plain (not bonus) entry left gives the throw its counts from its loot group (a takedown's -- the guard in
    // SneakAttack -- h_115f0965 / h_115f0877, else h_f00d11c2 / h_f00d10d4) and the group's bone (h_163f3e52); false:
    // none left (no coins)
    bool DeathDrop(bool takedown, int* minimum, int* maximum, std::string* part);
    const std::string* PickpocketAnim() const;
    bool Spent() const;
    // a pocket slot's part (FUN_00267058: the group's h_016126a2, resolved as the owner's skeleton bone, else
    // its part of that name -- the slot record's +0 / +4 that FUN_00268fd8 reads); nullptr: no such pocket
    const std::string* SlotPart(size_t slot) const { return slot < m_pockets.size() ? &m_pockets[slot].pouch.part : nullptr; }
    // Two slots per pocket, for the pouch and the visible entry.
    std::vector<Visual> Visuals() const;
    const std::string& Component() const { return m_component; }
private:
    struct Pocket {
        std::vector<Entry> entries;
        size_t cursor = 0;   // (+0x38)
        Visual pouch;
        std::string specialPouch;
        bool special = false;
        bool keepSpecialWhenEmpty = false;
        std::string pickpocketAnim;
        std::string dropPart;                 // (the loot group's +0x14)
        int dropMin = 0, dropMax = 0;         // (+0x18 / +0x1c)
        int takedownMin = 0, takedownMax = 0; // (+0x20 / +0x24)
    };
    std::string m_component;
    std::vector<Pocket> m_pockets;
    size_t m_pocket = 0;   // the component's +0x30
};

}  // namespace cane::sly4
