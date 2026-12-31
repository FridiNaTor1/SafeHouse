// A character's pockets and their loot (the Inventory component). See loot.h.
#include "loot.h"

#include "name_hash.h"
#include "rng.h"

#include <functional>

namespace cane::sly4 {

namespace {
constexpr uint32_t kName = ape::HashName("Name"), kCloneFrom = ape::HashName("cloneFrom"),
                   kGroupDef = ape::HashName("inventoryGroupDefName"), kEntityDef = 0x700f12adu /* EntityDefName */,
                   kMin = 0xd458e73eu, kMax = 0xd458e650u, kChance = 0xc8b6fc4fu, kLoot = 0x0023bea8u /* Loot */,
                   kWeight = 0x98643678u /* weight */, kInventory = ape::HashName("Inventory"),
                   kComponents = ape::HashName("components"), kComponent = ape::HashName("component");
constexpr uint32_t kEntryVisual = 0x8a47bb3cu, kEntryPos = 0xe5bd03c7u, kEntryRot = 0x693d7f03u,
                   kHidePocket = 0xc8f7aad1u, kPocketPart = 0x016126a2u, kPocketPos = 0x2ac4fb37u,
                   kPocketRot = 0x53d63d93u, kPocketVisual = 0x5f5a6881u, kSpecialPocketVisual = 0xcda698d9u,
                   kForceSpecial = 0xfa32eebfu, kKeepSpecial = 0x8a511493u;
constexpr uint32_t kDirectionalSpawn = 0x17260cb7u, kDropCount = 0x09cfa52du, kPickpocketAnim = 0x13163268u;

uint64_t key(uint32_t tag, uint32_t name) { return uint64_t(tag) << 32 | name; }
}  // namespace

void LootLibrary::Build(const std::vector<const ape::XmblDocument*>& docs) {
    m_nodes.clear();
    std::function<void(ape::XmbNode)> walk = [&](ape::XmbNode n) {
        for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
            const uint32_t tag = c.NameHash();
            if (tag == kInventory || tag == kPocketGroup || tag == kLootGroup || tag == kDirectionalSpawn ||
                tag == kDropCount)
                if (const char* name = c.GetString(kName)) m_nodes.emplace(key(tag, ape::HashName(name)), c);
            walk(c);
        }
    };
    for (const ape::XmblDocument* d : docs)
        for (uint32_t i = 0; d && i < d->RootCount(); ++i) {
            const ape::XmbNode r = d->Root(i);
            const uint32_t tag = r.NameHash();
            if (tag == kInventory || tag == kPocketGroup || tag == kLootGroup)
                if (const char* name = r.GetString(kName)) m_nodes.emplace(key(tag, ape::HashName(name)), r);
            walk(r);
        }
}

ape::XmbNode LootLibrary::Find(uint32_t tag, uint32_t name) const {
    const auto it = m_nodes.find(key(tag, name));
    return it == m_nodes.end() ? ape::XmbNode() : it->second;
}

namespace {
// a loot group's entries (FUN_002650d8): the cloneFrom parent's first, then its own
void lootEntries(const LootLibrary& lib, ape::XmbNode group, std::vector<Inventory::Entry>& out, int depth = 0) {
    if (!group || depth > 8) return;
    if (const char* parent = group.GetString(kCloneFrom))
        lootEntries(lib, lib.Find(LootLibrary::kLootGroup, ape::HashName(parent)), out, depth + 1);
    for (auto c = group.FirstChild(); c; c = c.NextSibling()) {
        const uint32_t tag = c.NameHash();
        if (tag != LootLibrary::kEntry && tag != LootLibrary::kBonus) continue;
        Inventory::Entry e;
        e.bonus = tag == LootLibrary::kBonus;
        c.GetVec3(kEntryPos, e.visual.position.data(), e.visual.position.data());
        c.GetVec3(kEntryRot, e.visual.rotation.data(), e.visual.rotation.data());
        c.GetBool(kHidePocket, &e.hidePocket, false);
        if (e.bonus) {
            c.GetFloat(kChance, &e.chance, 0.5f);
            for (auto l = c.FirstChild(); l && e.loot.size() < 10; l = l.NextSibling())
                if (l.NameHash() == kLoot) {
                    Inventory::Entry::BonusLoot item;
                    if (const char* def = l.GetString(kEntityDef)) item.def = def;
                    if (const char* visual = l.GetString(kEntryVisual)) item.visual = visual;
                    l.GetFloat(kWeight, &item.weight, 0.5f);
                    e.loot.push_back(std::move(item));
                }
        } else {
            if (const char* def = c.GetString(kEntityDef)) e.def = def;
            if (const char* visual = c.GetString(kEntryVisual)) e.visual.def = visual;
            if (const char* name = c.GetString("entityInPocketNameOverride")) e.visual.name = name;
        }
        // (the counts: a negative minimum keeps 1; a maximum below the minimum keeps the minimum)
        int v = 1;
        c.GetInt(kMin, &v, 1);
        if (v >= 0) e.min = v;
        e.max = e.min;
        c.GetInt(kMax, &v, e.min);
        if (v >= e.min) e.max = v;
        out.push_back(std::move(e));
    }
}

// FUN_00265d60 / FUN_002650d8 apply cloneFrom before the local fields.
template<class Read>
void readInherited(const LootLibrary& lib, uint32_t tag, ape::XmbNode node, const Read& read, int depth = 0) {
    if (!node || depth > 8) return;
    if (const char* parent = node.GetString(kCloneFrom))
        readInherited(lib, tag, lib.Find(tag, ape::HashName(parent)), read, depth + 1);
    read(node);
}

// FUN_00264f58: a bonus entry's roll -- kept when the last draw is within the chance, then a weighted pick (-1: none)
int rollBonus(const Inventory::Entry& e, ape::Rng& rng) {
    if (rng.Unit() > e.chance) return -1;
    float sum = 0;
    for (const auto& l : e.loot) sum += l.weight;
    if (sum <= 0) return -1;
    float pick = sum * rng.Unit();
    for (size_t i = 0; i < e.loot.size(); ++i) {
        if (pick <= e.loot[i].weight) return int(i);
        pick -= e.loot[i].weight;
    }
    return -1;
}
}  // namespace

bool Inventory::Build(const LootLibrary& lib, const std::string& component, ape::Rng& rng) {
    m_component = component;
    m_pockets.clear();
    m_pocket = 0;
    const ape::XmbNode comp = lib.Find(kInventory, ape::HashName(component));
    if (!comp) return false;
    for (auto g = comp.FirstChild(LootLibrary::kPocketGroup); g; g = g.NextSibling(LootLibrary::kPocketGroup)) {
        Pocket p;
        // (a <h_01698f69 Name> naming a library group: its definition, else the inline one)
        ape::XmbNode def = g;
        if (const char* n = g.GetString(kName))
            if (auto lg = lib.Find(LootLibrary::kPocketGroup, ape::HashName(n))) def = lg;
        const char* group = nullptr;
        readInherited(lib, LootLibrary::kPocketGroup, def, [&](ape::XmbNode n) {
            if (const char* value = n.GetString(kGroupDef)) group = value;
            if (const char* value = n.GetString(kPickpocketAnim)) p.pickpocketAnim = value;
            if (const char* value = n.GetString(kPocketPart)) p.pouch.part = value;
            if (const char* value = n.GetString(kPocketVisual)) p.pouch.def = value;
            if (const char* value = n.GetString(kSpecialPocketVisual)) p.specialPouch = value;
            n.GetVec3(kPocketPos, p.pouch.position.data(), p.pouch.position.data());
            // The parser resets an omitted local rotation to zero, even when cloned.
            constexpr float zero[3]{};
            n.GetVec3(kPocketRot, p.pouch.rotation.data(), zero);
            n.GetBool(kForceSpecial, &p.special, p.special);
        });
        std::vector<Entry> entries;
        if (group) {
            const ape::XmbNode lg = lib.Find(LootLibrary::kLootGroup, ape::HashName(group));
            lootEntries(lib, lg, entries);
            readInherited(lib, LootLibrary::kLootGroup, lg, [&](ape::XmbNode n) {
                n.GetBool(kKeepSpecial, &p.keepSpecialWhenEmpty, p.keepSpecialWhenEmpty);
                // (FUN_002650d8: the death throw's bone and counts)
                if (const char* value = n.GetString(0x163f3e52u)) p.dropPart = value;
                n.GetInt(0xf00d11c2u, &p.dropMin, p.dropMin);
                n.GetInt(0xf00d10d4u, &p.dropMax, p.dropMax);
                n.GetInt(0x115f0965u, &p.takedownMin, p.takedownMin);
                n.GetInt(0x115f0877u, &p.takedownMax, p.takedownMax);
            });
        }
        // FUN_00267058: a bonus entry stays only when its roll picked one of its loot (that one is its definition)
        for (Entry& e : entries) {
            if (e.bonus) {
                const int i = rollBonus(e, rng);
                if (i < 0) continue;
                const Entry::BonusLoot& item = e.loot[size_t(i)];
                e.def = item.def;
                e.visual.def = item.visual;
                p.special = true;
            }
            e.visual.part = p.pouch.part;
            p.entries.push_back(std::move(e));
        }
        m_pockets.push_back(std::move(p));
    }
    return true;
}

std::string Inventory::ComponentOf(const ape::XmbNode& def, const LootLibrary& lib) {
    for (auto cs = def.FirstChild(kComponents); cs; cs = cs.NextSibling(kComponents))
        for (auto c = cs.FirstChild(kComponent); c; c = c.NextSibling(kComponent))
            if (const char* n = c.GetString(kName); n && lib.Find(kInventory, ape::HashName(n))) return n;
    return {};
}

const std::string* Inventory::PickpocketAnim() const {
    // FUN_00268120 reads the clip from the current pocket definition.
    for (size_t i = m_pocket; i < m_pockets.size(); ++i)
        if (m_pockets[i].cursor < m_pockets[i].entries.size()) return &m_pockets[i].pickpocketAnim;
    return nullptr;
}

bool Inventory::Spent() const { return PickpocketAnim() == nullptr; }

bool Inventory::DeathDrop(bool takedown, int* minimum, int* maximum, std::string* part) {
    bool found = false;
    for (size_t i = m_pocket; i < m_pockets.size(); ++i) {
        Pocket& p = m_pockets[i];
        for (size_t k = i == m_pocket ? p.cursor : 0; k < p.entries.size() && !found; ++k) {
            if (p.entries[k].bonus) continue;
            found = true;
            *minimum = takedown ? p.takedownMin : p.dropMin;
            *maximum = takedown ? p.takedownMax : p.dropMax;
        }
        p.cursor = p.entries.size();
        *part = p.dropPart;   // (the bone: the last pocket's group's, read on each pass)
    }
    m_pocket = m_pockets.size();
    return found;
}

// FUN_00267058 chooses the shell. FUN_00268300 advances its displayed contents
// and restores the normal shell when a special pocket runs out.
std::vector<Inventory::Visual> Inventory::Visuals() const {
    std::vector<Visual> visuals;
    visuals.reserve(m_pockets.size() * 2);
    for (size_t i = 0; i < m_pockets.size(); ++i) {
        const Pocket& pocket = m_pockets[i];
        const Entry* entry = pocket.cursor < pocket.entries.size() ? &pocket.entries[pocket.cursor] : nullptr;
        Visual shell = pocket.pouch;
        if (pocket.special && !pocket.specialPouch.empty() && (entry || pocket.keepSpecialWhenEmpty))
            shell.def = pocket.specialPouch;
        if (entry && entry->hidePocket && !entry->visual.def.empty()) shell.def.clear();
        visuals.push_back(std::move(shell));
        visuals.push_back(entry ? entry->visual : Visual{});
    }
    return visuals;
}

// FUN_00268300 (param_3 set: the stationary take). A bonus entry is not taken this way: the original returns without
// advancing (its other path, with the pickpocket ability's +0x2c5 mode, is not ported; see PROGRESS "" P1).
bool Inventory::Take(ape::Rng& rng, std::string* def, int* count, size_t* pocket) {
    while (m_pocket < m_pockets.size() && m_pockets[m_pocket].cursor >= m_pockets[m_pocket].entries.size()) ++m_pocket;
    if (m_pocket >= m_pockets.size()) return false;
    Pocket& p = m_pockets[m_pocket];
    const Entry& e = p.entries[p.cursor];
    if (e.bonus) return false;
    *def = e.def;
    *pocket = m_pocket;
    // (FUN_000f6a68: min + a draw mod (max - min + 1))
    *count = e.min + int(rng.Mod(uint32_t(e.max - e.min + 1)));
    if (++p.cursor >= p.entries.size()) ++m_pocket;
    return true;
}

}  // namespace cane::sly4
