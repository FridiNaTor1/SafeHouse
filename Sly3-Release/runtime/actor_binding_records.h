#pragma once
#include "actor_binding.h"
#include "level_parts.h"
#include "../game/sly3.h"
#include <cstring>
#include <unordered_set>

namespace slyforge::commands::actorBinding {
// The editor appends an unfiltered placed proxy, with an identity parent,
// no custom script bindings and no child records. Its group key is the
// first word of the body (LoadProxyFromBrx), not its new instance OID.
inline int placedGroup(const library::LevelPart& part, const WORLDOBJREC& obj) {
    if (obj.cid!=sly3::CID_PROXY || obj.k || obj.cb!=79 || obj.ib>part.bytes.size() ||
        obj.cb>part.bytes.size()-obj.ib) return 0;
    const auto* p=part.bytes.data()+obj.ib;
    constexpr uint8_t header[]={0xff,0xff,66,0,0,0};
    constexpr uint8_t trailer[]={255,0,0,0,0,2,0,0,0,0,0};
    if (std::memcmp(p+7,header,sizeof header) || p[17]!=0 || p[18]!=255 || p[19]!=255 ||
        std::memcmp(p+68,trailer,sizeof trailer)) return 0;
    int32_t group{};
    std::memcpy(&group,p+13,sizeof group);
    return group>0 ? group : 0;
}

// A level patch replaces a whole Objects.bin. Presence in that file alone
// cannot confer write access to any pre-existing object in the installation.
inline Rules collectRules(const library::Package& owner, const std::vector<library::Package>& packages,
                          const library::LevelPart& part, const library::Json& index) {
    if (index.at("format")!=SLY2_WORLD_PARTS_FORMAT || index.at("version")!=SLY2_WORLD_PARTS_VERSION ||
        index.at("fnv64")!=part.fnv64 || !index.at("parts").is_array()) return {};
    std::unordered_set<int> stock, seen;
    std::unordered_map<int,size_t> originalCount;
    for (const auto& entry : index.at("parts")) {
        if (entry.at("kind")!="objects") continue;
        const int group=entry.at("group").get<int>();
        const auto& objects=entry.at("objects");
        if (!objects.is_array() || !originalCount.emplace(group,objects.size()).second) return {};
        for (const auto& obj : objects) stock.insert(obj.at("oid").get<int>());
    }
    // A table/objects pair is approved only after placement::checkPair
    // proves that all originals are unchanged and only new rows were added.
    const bool paired=std::any_of(owner.levelParts.begin(),owner.levelParts.end(),[&](const auto& p) {
        return p.record==part.record && p.index==part.index && p.group==-1;
    });
    Rules grants;
    for (const auto& pkg : packages) for (const auto& patch : pkg.levelParts) {
        if (patch.record!=part.record || patch.group==-1) continue;
        if (patch.index!=part.index || patch.fnv64!=part.fnv64 || !originalCount.contains(patch.group)) return {};
        const bool own=&pkg==&owner;
        const bool level=own && index.at("groups").at(patch.group).value("level",false);
        std::vector<WORLDOBJREC> records;
        std::string error;
        if (!FParseObjects(patch.bytes.data(),patch.bytes.size(),patch.group,records,error)) return {};
        for (size_t i=0;i<records.size();++i) {
            const auto& obj=records[i];
            if (obj.oid<=0) continue;
            // Collisions in the same or another approved patch are ambiguous,
            // even if one of the duplicates is not currently active.
            if (!seen.insert(obj.oid).second) {
                grants.erase(obj.oid);
                continue;
            }
            if (!own) continue;
            const int source=placedGroup(patch,obj);
            if (obj.cid==sly3::CID_PROXY && !source) continue;
            const bool added=paired && level && source && i>=originalCount.at(patch.group) && !stock.contains(obj.oid);
            grants.emplace(obj.oid,Rule{patch.group,obj.cid,source,added});
        }
    }
    return grants;
}
}
