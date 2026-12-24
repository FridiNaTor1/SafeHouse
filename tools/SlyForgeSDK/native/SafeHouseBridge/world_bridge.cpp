#include "world.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <string>
#include <utility>

namespace {
using cane::editor::Installation;
using cane::editor::WorldIndex;
using nlohmann::json;

char* makeResult(const json& result) {
    const auto text = result.dump(-1, ' ', false, json::error_handler_t::replace);
    auto* output = new char[text.size() + 1];
    std::memcpy(output, text.c_str(), text.size() + 1);
    return output;
}

template<typename Action>
char* reply(const Action& action) noexcept {
    try {
        try { return makeResult(action()); }
        catch (const std::exception& error) { return makeResult({{"error", error.what()}}); }
    } catch (...) {
        return nullptr;
    }
}

json inspect(const wchar_t* directory, int record) {
    if (!directory || !*directory || record < 0)
        return {{"error", "A SafeHouse installation and world number are required."}};
    Installation installation;
    std::string error;
    if (!installation.open(directory, error))
        return {{"error", error}};
    const auto* entry = installation.world(record);
    if (!entry)
        return {{"error", "This world is absent from the selected installation."}};

    const auto indexFile = cane::editor::pathOf(entry->index);
    if (indexFile.has_root_path() || std::find(indexFile.begin(), indexFile.end(), "..") != indexFile.end())
        return {{"error", "The world index is outside the installation."}};
    WorldIndex index;
    if (!index.load(installation, *entry, error))
        return {{"error", error}};

    json groups = json::array();
    for (const auto& group : index.groups) {
        json objects = json::array();
        for (std::size_t i = 0; i < group.objects.size(); ++i) {
            const auto& object = group.objects[i];
            objects.push_back({
                {"oid", object.oid}, {"classId", object.cid},
                {"className", i < group.classNames.size() ? group.classNames[i] : std::string{}},
                {"offset", object.ib}, {"size", object.cb}
            });
        }
        groups.push_back({
            {"index", group.index}, {"name", group.name}, {"level", group.level},
            {"objectsPart", group.objectsPart}, {"scriptsPart", group.scriptsPart},
            {"objects", std::move(objects)}
        });
    }

    return {
        {"schema", 1}, {"game", installation.game}, {"region", installation.region},
        {"record", entry->record}, {"code", entry->code}, {"name", entry->name},
        {"episode", entry->episode}, {"indexFile", entry->index}, {"textPart", index.textPart},
        {"groups", std::move(groups)}
    };
}
}

extern "C" __declspec(dllexport) char* sly_sdk_inspect_world(const wchar_t* directory, int record) noexcept {
    return reply([&] { return inspect(directory, record); });
}

extern "C" __declspec(dllexport) void sly_sdk_free_result(char* result) noexcept {
    delete[] result;
}
