// Standalone ownership checks. Link with the game's worldparts.cpp.
#include "../actor_binding_records.h"
#include <iostream>

namespace lib=slyforge::library;
namespace binding=slyforge::commands::actorBinding;

int main() {
    int checks=0;
    auto verify=[&](bool ok) {
        if (!ok) throw std::runtime_error("actor binding check "+std::to_string(checks+1));
        ++checks;
    };
    const auto index=lib::Json::parse(R"({
        "format":"sly2-world-parts","version":1,"fnv64":"0123456789abcdef",
        "groups":[{"level":true},{"level":true}],
        "parts":[{"kind":"objects","group":0,"objects":[{"oid":5}]},
                 {"kind":"objects","group":1,"objects":[{"oid":6}]}]
    })");
    std::vector<lib::Package> enabled(2);
    auto& owner=enabled[0];
    owner.levelParts.reserve(2);
    auto& patch=owner.levelParts.emplace_back();
    patch.record=4;
    patch.index="Worlds/demo/demo.world.json";
    patch.fnv64=index.at("fnv64");
    // A direct object and two placed proxies. The second proxy attempts
    // to reuse a stock ID from a different group.
    patch.bytes.resize(2+13+2*79);
    patch.bytes[0]=3;
    patch.bytes[3]=48;
    patch.bytes[5]=5;
    for (const int start : {15,94}) {
        auto* p=patch.bytes.data()+start;
        p[1]=8;
        p[3]=start==15 ? 12 : 6;
        p[7]=p[8]=p[18]=p[19]=p[68]=255;
        p[9]=66;
        p[13]=21;
        p[73]=2;
    }
    const auto collect=[&]() { return binding::collectRules(owner,enabled,patch,index); };
    verify(!collect().at(12).added);
    owner.levelParts.push_back({patch.record,-1,patch.index,patch.fnv64,"Worlds/demo/World/Groups.bin",{}});
    const auto granted=collect();
    verify(granted.size()==3);
    verify(granted.at(12).added && granted.at(12).sourceGroup==21);
    verify(!granted.at(5).added && !granted.at(6).added);
    verify(!granted.contains(21));
    auto other=patch;
    other.group=1;
    enabled[1].levelParts.push_back(other);
    verify(collect().empty());
    enabled[1].levelParts.front().record=5;
    verify(collect().at(12).added);
    enabled[1].levelParts.clear();
    auto invalid=index;
    invalid["fnv64"]="aaaaaaaaaaaaaaaa";
    verify(binding::collectRules(owner,enabled,patch,invalid).empty());
    invalid=index;
    invalid["groups"][0]["level"]=false;
    verify(!binding::collectRules(owner,enabled,patch,invalid).at(12).added);
    for (const int offset : {7,17,18,68,72,73,77}) {
        patch.bytes[15+offset]^=1;
        verify(!collect().contains(12));
        patch.bytes[15+offset]^=1;
    }
    patch.bytes[94+3]=12;
    verify(!collect().contains(12));
    patch.bytes.pop_back();
    verify(collect().empty());
    std::cout<<"PASS "<<checks<<" actor binding checks\n";
}
