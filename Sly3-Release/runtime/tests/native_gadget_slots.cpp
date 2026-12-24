// From the repository root, build this standalone test together with modsave.cpp.
// cl /std:c++20 /EHsc /I Libraries/include Sly3-Release/runtime/tests/native_gadget_slots.cpp Sly3-Release/modsave.cpp
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../disc.h"
#include "../../modgadget.h"
#include "../../modsave.h"

#include <nlohmann/json.hpp>

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

// No world or custom task is loaded by the fixture.
CDisc g_disc;
uint32_t g_isectorWorldLoading = 0;
std::string CDisc::SzWorldName(uint32_t) const { return {}; }

int main()
{
    namespace fs = std::filesystem;
    using json = nlohmann::json;
    const auto dir = fs::temp_directory_path() /
        ("sly-native-slots-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 1;
    const auto slot = (dir / "game.save").string();
    const auto side = slot + ".mods.json";
    const std::string legacy = "survey:ability";
    const std::string custom = "custom:glider";
    const std::string names[] = {"sly", "bentley", "murray", custom, "custom:glider-2"};
    std::ofstream(slot) << "stock-progress";
    std::ofstream(side) << R"({
        "$sly3-gadget-slots":["survey:ability","","survey:ability"],
        "$sly3-gadget-slots:murray":["bad"],
        "$sly3-gadget-slots:bentley":[true, "", ""],
        "$sly3-gadget-slots:custom:stock":["bad", "", ""],
        "missions":{"venice":{"42":3}}
    })";
    ReadModSave(slot);
    assert(ModGadgetSlot("sly", 0) == legacy);
    assert(ModGadgetSlot("sly", 2).empty());
    assert(ModGadgetSlot("murray", 0).empty());
    assert(ModGadgetSlot("bentley", 0).empty());
    assert(ModGadgetSlot("custom:stock", 0).empty());
    assert(ModGadgetSlot(custom, 0).empty());
    SetModGadgetSlot("sly", -1, "invalid");
    SetModGadgetSlot("sly", 3, "invalid");
    SetModGadgetSlot("sly", 0, std::string(114, 'a'));
    assert(ModGadgetSlot("sly", 0) == legacy);
    SetModGadgetSlot("sly", 2, legacy);
    assert(ModGadgetSlot("sly", 0).empty());
    assert(ModGadgetSlot("sly", 2) == legacy);

    sly3::MODGADGET item;
    assert(item.allowsCharacter("sly") && item.allowsCharacter(custom));
    assert(!item.allowsCharacter("murray") && !item.allowsCharacter("bentley"));
    for (const auto& owner : names)
    {
        item.characterKey = owner;
        for (const auto& player : names) assert(item.allowsCharacter(player) == (player == owner));
        SetModGadgetSlot(owner, 1, owner + "-tool:ability");
        item.enabled = false;
        assert(!item.allowsCharacter(owner) && item.matchesCharacter(owner));
        assert(!ModGadgetSlot(owner, 1).empty());
        item.enabled = true;
        item.registered = false;
        assert(!item.allowsCharacter(owner));
        item.registered = true;
        assert(item.allowsCharacter(owner));
    }

    SetModGadgetSlot(custom, 0, legacy);
    assert(WriteModSave(slot));
    PendModSave(slot);
    ClearModSave();
    assert(ModGadgetSlot(custom, 0).empty());
    ApplyPendingModSave();
    for (const auto& name : names) assert(ModGadgetSlot(name, 1) == name + "-tool:ability");
    assert(ModGadgetSlot(custom, 0) == legacy && ModGadgetSlot("sly", 2) == legacy);
    ForgetModGadget(legacy);
    assert(ModGadgetSlot(custom, 0).empty() && ModGadgetSlot("sly", 2).empty());
    SetModGadgetSlot("murray", 1, {});
    assert(WriteModSave(slot));
    const auto saved = json::parse(std::ifstream(side));
    assert(saved.at("$sly3-gadget-slots").at(1) == "sly-tool:ability");
    assert(!saved.contains("$sly3-gadget-slots:murray"));
    assert(!saved.contains("$sly3-gadget-slots:custom:stock"));
    assert(saved.at("$sly3-gadget-slots:custom:glider").at(1) == "custom:glider-tool:ability");
    assert(saved.at("missions").at("venice").at("42") == 3);
    std::string stock;
    std::ifstream(slot) >> stock;
    assert(stock == "stock-progress");
    RemoveModSave(slot);
    fs::remove(slot);
    fs::remove(dir);
    std::cout << "PASS native gadget character filters, per-character save, migration and removal\n";
}
