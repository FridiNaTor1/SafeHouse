#pragma once

#include <limits>
#include <nlohmann/json.hpp>

namespace edimpl
{
namespace
{
using MissionJson = nlohmann::json;

int MissionOid(const MissionJson& value)
{
    if (!value.is_number_integer()) return 0;
    if (value.is_number_unsigned())
    {
        const auto oid = value.get<std::uint64_t>();
        return oid && oid <= std::numeric_limits<int>::max() ? int(oid) : 0;
    }
    const auto oid = value.get<std::int64_t>();
    return oid > 0 && oid <= std::numeric_limits<int>::max() ? int(oid) : 0;
}

bool MissionOidList(const MissionJson& value, std::vector<int>& list)
{
    if (!value.is_array() || value.size() > 255) return false;
    for (const auto& entry : value)
    {
        const int oid = MissionOid(entry);
        if (!oid) return false;
        list.push_back(oid);
    }
    return true;
}
}

void CEditor::PumpSdkMissions(const cane::fs::path& directory)
{
    const auto requestPath = directory / "missions-request.json";
    const auto claimed = directory / "missions-reading.json";
    if (!cane::atomicReplace(requestPath, claimed)) return;

    MissionJson request;
    std::error_code ec;
    if (cane::fs::file_size(claimed, ec) <= 32768 && !ec)
    {
        std::vector<uint8_t> bytes;
        if (ce::readFile(claimed, bytes)) request = MissionJson::parse(bytes, nullptr, false);
    }
    cane::fs::remove(claimed, ec);

    MissionJson reply = {{"version", 1}, {"record", m_eo.record}, {"id", ""}};
    if (!request.is_object() || request.value("version", MissionJson()) != 1
        || !request.value("id", MissionJson()).is_string()
        || !request.value("action", MissionJson()).is_string())
        reply["error"] = "Invalid mission request.";
    else
    {
        reply["id"] = request["id"];
        const std::string action = request["action"];
        const int oid = MissionOid(request.value("oid", MissionJson()));
        auto unique = [&](int id, int cid) -> LO* {
            LO* selected = nullptr;
            for (const auto& entry : m_psw->aploAll)
                if (entry->Cid() == cid && entry->oid == id)
                {
                    if (selected) return nullptr;
                    selected = entry.get();
                }
            return selected;
        };
        auto option = [&](LO* object, int field) {
            int value = 0;
            FOptionInt(object, EDEOPID(field), value);
            return value;
        };
        if (action == "list")
        {
            std::map<int, MissionJson> missions;
            for (const auto& entry : m_psw->aploAll)
            {
                LO* object = entry.get();
                if (object->Cid() != EDCID(0x84)) continue;
                missions.try_emplace(object->oid, MissionJson{
                    {"oid", object->oid}, {"name", StrText(option(object, 1245))},
                    {"first", option(object, 1243)}, {"last", option(object, 1244)}, {"tasks", MissionJson::array()}});
            }
            for (const auto& entry : m_psw->aploAll)
            {
                LO* object = entry.get();
                if (object->Cid() != EDCID(0x85)) continue;
                const auto job = missions.find(option(object, 1264));
                if (job == missions.end()) continue;
                TASKLINKS links;
                const bool canEdit = FTaskLinks(object, links);
                job->second["tasks"].push_back({
                    {"oid", object->oid}, {"marker", option(object, 1279)}, {"player", option(object, 1276)},
                    {"name", StrText(option(object, 1265))}, {"canEditLinks", canEdit},
                    {"before", links.aoidPre}, {"after", links.aoidPost}});
            }

            reply["missions"] = MissionJson::array();
            for (auto& [jobOid, mission] : missions)
            {
                auto& tasks = mission["tasks"];
                std::sort(tasks.begin(), tasks.end(), [](const auto& a, const auto& b) { return a["oid"] < b["oid"]; });
                reply["missions"].push_back(std::move(mission));
            }
        }
        else if (action == "focus")
        {
            LO* task = unique(oid, EDCID(0x85));
            const int marker = task ? option(task, 1279) : 0;
            LO* target = nullptr;
            bool ambiguous = false;
            if (marker)
                for (const auto& entry : m_psw->aploAll)
                    if (!entry->paloParent && FHasMatrix(entry.get())
                        && (entry->oidInstance == marker || (entry->oid == marker && entry->oidInstance < 0)))
                    {
                        if (target) { ambiguous = true; break; }
                        target = entry.get();
                    }
            if (!task) reply["error"] = "This task is no longer uniquely available.";
            else
            {
                const bool framed = target && !ambiguous;
                Select(framed ? target : task);
                if (framed) FrameSelected();
                reply["framed"] = framed;
                reply["selected"] = m_plSel ? m_plSel->oid : 0;
            }
        }
        else if (action == "duplicate")
        {
            std::string error;
            if (!unique(oid, EDCID(0x84))) reply["error"] = "This mission is no longer uniquely available.";
            else if (const int created = CreateJob(oid, error)) reply["created"] = created;
            else reply["error"] = error;
        }
        else if (action == "links")
        {
            LO* task = unique(oid, EDCID(0x85));
            TASKLINKS current;
            std::vector<int> before, after, expectedBefore, expectedAfter;
            const auto linksValid = [&](const std::vector<int>& links, const std::vector<int>& previous) {
                if (links == previous) return true;
                std::set<int> seen;
                for (const int target : links)
                    if (target == oid || !unique(target, EDCID(0x85)) || !seen.insert(target).second) return false;
                return true;
            };
            if (!task || !FTaskLinks(task, current)) reply["error"] = "These task links cannot be edited.";
            else if (!MissionOidList(request.value("before", MissionJson()), before)
                || !MissionOidList(request.value("after", MissionJson()), after)
                || !MissionOidList(request.value("expectedBefore", MissionJson()), expectedBefore)
                || !MissionOidList(request.value("expectedAfter", MissionJson()), expectedAfter))
                reply["error"] = "Use valid task OIDs for the links.";
            else if (current.aoidPre != expectedBefore || current.aoidPost != expectedAfter)
                reply["error"] = "The task links have changed. Refresh the mission before editing.";
            else if (!linksValid(before, current.aoidPre) || !linksValid(after, current.aoidPost))
                reply["error"] = "Each new link needs a different, live task.";
            else if ((before != current.aoidPre || after != current.aoidPost)
                && !FSetTaskLinks(task, before, after, "Links of task " + std::to_string(oid)))
                reply["error"] = "The task links were not saved to the level.";
        }
        else reply["error"] = "Unknown mission action.";
    }

    const auto output = reply.dump(-1, ' ', false, MissionJson::error_handler_t::replace);
    const auto temporary = directory / "missions-response.tmp";
    if (ce::writeFile(temporary, std::vector<uint8_t>(output.begin(), output.end())))
        cane::atomicReplace(temporary, directory / "missions-response.json");
}
} // namespace edimpl
