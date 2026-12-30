// Standalone metadata checks. Link with the game's FParseObjects and define
// SLYFORGE_TEST_LEVEL_SOURCE to also probe an isolated library and installation.
#include "../library_reader.h"
#include <iostream>

namespace lib = slyforge::library;
using lib::Json;

int main(int argc, char** argv) {
    size_t checks = 0;
    auto verify = [&](bool ok) {
        if (!ok) throw std::runtime_error("level test failure at check " + std::to_string(checks+1));
        ++checks;
    };
    auto denied = [&](auto action) {
        try { action(); }
        catch (const char*) { verify(true); return; }
        catch (const Json::exception&) { verify(true); return; }
        verify(false);
    };
    const Json part = {{"record",11},{"format",3},{"index","Worlds/o_cave_a/o_cave_a.world.json"},
        {"fnv64","e74176a434fc03bd"},{"path","Worlds/o_cave_a/World/166 o_cave_a/Objects.bin"}};
    auto parse = [](const Json& list) {
        lib::Package p;
        lib::parseLevelParts(p,list);
        return p.levelParts;
    };
    auto parsed = parse(Json::array({part}));
    verify(parsed.size()==1 && parsed[0].record==11 && parsed[0].group==166);
    verify(parsed[0].edition.empty() && parsed[0].packagePath()=="files/"+parsed[0].path);
    auto usa = part;
    usa["fnv64"]="aaaaaaaaaaaaaaaa";
    auto table = part;
    table["path"]="Worlds/o_cave_a/World/Groups.bin";
    Json dual = {{"USA",Json::array({usa})},{"Europe",Json::array({part,table})}};
    lib::Package pair;
    lib::parseLevelParts(pair,dual);
    verify(pair.levelParts.size()==3);
    const auto& eu=pair.levelParts[0];
    const auto& us=pair.levelParts[2];
    verify(eu.path==us.path && eu.fnv64!=us.fnv64);
    verify(eu.packagePath()=="files/Regional/Europe/"+eu.path && us.packagePath()=="files/Regional/USA/"+us.path);
    constexpr size_t MiB = 1024 * 1024;
    verify(lib::levelReadLimit(eu)==64*MiB && lib::levelReadLimit(us)==64*MiB);
    verify(lib::levelReadLimit(pair.levelParts[1])==256*1024);
    verify(lib::levelTotalLimit==256*MiB && lib::levelFileLimit==8*MiB);
    auto badPair=dual;
    badPair["Europe"]=Json::array({table}); // USA cannot supply a missing partner.
    denied([&]{parse(badPair);});
    badPair=dual;
    badPair["Korea"]=Json::array({usa});
    denied([&]{parse(badPair);});
    badPair=dual;
    badPair["USA"]=Json::array();
    denied([&]{parse(badPair);});
    badPair.erase("USA");
    denied([&]{parse(badPair);});
    auto many = Json::array();
    for (int i=100; i<116; ++i) {
        many.push_back(part);
        many.back()["path"]="Worlds/o_cave_a/World/"+std::to_string(i)+" a_b-1/Objects.bin";
    }
    verify(parse(many).size()==16);
    badPair=dual;
    badPair["Europe"]=many;
    denied([&]{parse(badPair);});
    badPair["Europe"].erase(15);
    verify(parse(badPair).size()==16);
    many.push_back(part);
    denied([&]{parse(many);});
    denied([&]{parse(Json::array());});
    denied([&]{parse(Json::array({part,part}));});
    denied([&]{parse(Json::array({part,many[0]}));});
    for (const auto& change : Json::array({
            {{"record",0}},{{"record",1000}},{{"record",11.0}},{{"record","11"}},{{"format",1}},
            {{"format",3.0}},{{"fnv64","E74176A434FC03BD"}},{{"fnv64","abcd"}},{{"extra",false}},
            {{"index","Worlds/o_cave_a/wrong.world.json"}},{{"path","Worlds/o_cave_a/World/166 ../Objects.bin"}},
            {{"path","Worlds/o_cave_a/World/166 a/sub/Objects.bin"}},{{"path","Worlds/o_cave_a/World/166 a/objects.bin"}},
            {{"path","Worlds/o_cave_a/World/16 a/Objects.bin"}},{{"path","Worlds/o_cave_a/World/166 a/Scripts.splice"}},
            {{"path","Worlds/o_cave_a/World/166 "+std::string(220,'a')+"/Objects.bin"}}})) {
        auto bad=part;
        bad.update(change);
        denied([&]{parse(Json::array({bad}));});
    }
    auto duplicate=part;
    duplicate["path"]="Worlds/o_cave_a/World/166 O_cave_a/Objects.bin";
    denied([&]{parse(Json::array({duplicate,part}));});
    auto other=many[0];
    other["record"]=12;
    denied([&]{parse(Json::array({other,part}));});
    other["record"]=11;
    other["fnv64"]="aaaaaaaaaaaaaaaa";
    denied([&]{parse(Json::array({other,part}));});
    for (const auto* path : {"worlds/o_cave_a/world/166 o_cave_a/objects.bin",
                             "Worlds/o_cave_a/o_cave_a.world.json", "Worlds/o_cave_a/O_CAVE_A.BRX",
                             "Worlds/o_cave_a.brx", "Worlds/o_cave_a/World/Groups.bin"})
        verify(lib::levelConflict(parsed[0],{lib::foldedPath(path)}));
    verify(!lib::levelConflict(parsed[0],{"worlds/other/world/166 o_cave_a/objects.bin"}));
    lib::checkLevelBytes({0,0});
    denied([]{lib::checkLevelBytes({0});});
    denied([]{lib::checkLevelBytes({0,128});});
    denied([]{lib::checkLevelBytes({1,0});});
    {
        std::vector<uint8_t> boundary(lib::objectFileLimit+1);
        denied([&]{lib::checkLevelBytes(boundary);});
        boundary.pop_back();
        lib::checkLevelBytes(boundary);
    }
    std::cerr << "PASS: " << checks << " metadata, object size and collision checks\n";

#ifdef SLYFORGE_TEST_LEVEL_SOURCE
    if (argc != 4) return 2;
    const auto library = lib::fs::absolute(argv[1]);
    const auto installation = lib::fs::absolute(argv[2]);
    const auto manifest = Json::parse(std::ifstream(installation / "extraction_manifest.json"));
    const lib::LevelSource source{installation,&manifest,[](const lib::LevelPart& part) {
        std::vector<WORLDOBJREC> records;
        std::string error;
        return FParseObjects(part.bytes.data(),part.bytes.size(),part.group,records,error);
    }};
    auto result=Json::array();
    for (const auto& pkg : lib::discover(library,argv[3],source)) {
        if (pkg.levelParts.empty()) continue;
        std::vector<uint8_t> module;
        std::string error, kind, key;
        const auto dir = library / "Packages" / pkg.id;
        verify(!slyforge::ReadTestPackage(dir,module,error));
        verify(!slyforge::ReadBehaviorPackage(dir,module,error,kind,key));
        auto parts=Json::object();
        for (const auto& p : pkg.levelParts)
            parts[p.path] = cane::sha256Hex(p.bytes.data(),p.bytes.size());
        result.push_back({{"id",pkg.id},{"digest",pkg.digest},{"contract",pkg.contractDigest},{"parts",parts}});
    }
    std::cout << result.dump() << '\n';
#else
    (void)argc;
    (void)argv;
#endif
}
