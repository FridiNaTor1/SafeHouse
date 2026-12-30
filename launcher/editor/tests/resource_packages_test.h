// Included beside the shared synthetic ZIP test helpers. No disc data.
namespace res = cane::mods::resource;

// Model Python's offset-only ZIP64 entry without checking a multi-GB
// fixture into Git. All compressed and expanded sizes still fit in 32 bits.
std::string withZip64Offset(std::string zip,uint64_t offset) {
    const auto at=zip.find("PK\1\2");
    const auto end=zip.rfind("PK\5\6");
    if (at==zip.npos || end==zip.npos || at+46>end) throw std::runtime_error("ZIP64 test fixture");
    auto byte=[&](size_t i){return (unsigned char)zip.at(i);};
    const auto extra=at+46+byte(at+28)+256*byte(at+29);
    if (byte(at+30) || byte(at+31)) throw std::runtime_error("unexpected extra fields");
    const uint32_t size=uint32_t(end-at)+12;
    for (unsigned i=0;i<4;++i) {
        zip.at(end+12+i)=char(size>>(i*8));
        zip.at(at+42+i)=char(255);
    }
    zip.at(at+30)=12;
    std::string info("\1\0\10\0",4);
    for (unsigned i=0;i<8;++i) info.push_back(char(offset>>(i*8)));
    zip.insert(extra,info);
    return zip;
}

std::vector<Entry> makeResources(const std::string& version, bool effects=true) {
    unsigned char pixels[4*4*4]{};
    pixels[0]=static_cast<unsigned char>(version.at(0));
    size_t len=0;
    auto* data=tdefl_write_image_to_png_file_in_memory(pixels,4,4,4,&len);
    if (!data) throw std::runtime_error("PNG fixture");
    const std::string png(static_cast<char*>(data), len);
    mz_free(data);
    const auto f="ResourcePacks/brick/Textures/1x1_1234567890abcdef.png";
    std::vector<Entry> files{{f,png}};
    if (effects) {
        files.push_back({"ResourcePacks/brick/Materials/rough.png",png});
        files.push_back({"ResourcePacks/brick/Materials.json",
            R"({"format":1,"materials":{"1x1_1234567890abcdef.png":{"atlas":"rough"}}})"});
        files.push_back({"ShaderPacks/evening/post.frag","vec3 sfShade(vec3 rgb, vec2 uv){return rgb;}"});
    }
    std::string sums;
    for (const auto& file:files) sums+=res::digest(file.data)+"  "+file.name+"\n";
    nlohmann::json doc={{"format","safehouse-mod"},{"format_version",1},{"id","brick"},{"game","sly3"},
                        {"regions",{"Europe","USA"}},{"version",version},{"author","Artist"},
                        {"resource_pack",{{"format",1},{"textures",1},{"materials",int(effects)},
                         {"preset",effects?"evening":""},{"index_sha256",res::digest(sums)}}}};
    files.push_back({"SHA256SUMS",sums});
    files.push_back({"mod.json",doc.dump()});
    return files;
}

void materialOnlyPackages(const World& world) {
    const auto folder=world.root/"material-only-tests";
    fs::create_directory(folder);
    World w{folder,folder/"Mods",folder/"materials.sly3mod"};
    const auto live=w.mods/"ResourcePacks/brick";
    const auto atlas=live/"Materials/rough.png";
    const auto prev=res::backup(w.mods,"brick");
    const std::string key="1x1_1234567890abcdef.png";
    const auto rules=R"({"format":1,"applyToReplacements":false,"materials":{"1x1_1234567890abcdef.png":{"atlas":"rough","heightScale":0.05}}})";
    auto sample=[&](const std::string& version,const std::string& data,bool extra=false) {
        auto source=makeResources(version);
        std::vector<Entry> files{source.at(1),source.at(2)};
        files.back().data=data;
        if (extra) files.push_back(source.front());
        std::string index;
        for (const auto& file:files) index+=res::digest(file.data)+"  "+file.name+"\n";
        auto doc=res::Json::parse(source.back().data);
        doc["resource_pack"]={{"format",2},{"textures",0},{"materials",1},{"preset",""},{"index_sha256",res::digest(index)}};
        files.push_back({"SHA256SUMS",index});
        files.push_back({"mod.json",doc.dump()});
        return files;
    };
    auto inspect=[&](const std::string& region="Europe") {
        res::zip::Contents c;
        res::zip::open(c,w.archive);
        return res::reviewInstall(c,w.archive,w.mods,region);
    };
    auto install=[&](const std::vector<Entry>& files) {
        write(w.archive,zipOf(files));
        const auto review=inspect();
        check(review.info.identity==inspect("USA").info.identity,"material review in both regions");
        res::Progress progress;
        res::apply(w.mods,review,progress);
        check(progress.committed,"material pack committed");
    };
    auto change=[&](res::Action action) {
        res::Progress progress;
        res::apply(w.mods,res::reviewChange(w.mods,"brick",action),progress);
    };
    auto refuse=[&](const char* what,const std::vector<Entry>& files) {
        w.refused(what,zipOf(files),[&]{inspect();});
    };
    const auto valid=sample("1.0.0",rules);
    w.refused("no legacy native import",zipOf(valid));
    for (const auto& field:std::vector<std::pair<std::string,res::Json>>{
            {"format",1},{"format",3},{"textures",1},{"materials",0},{"materials",8193},{"preset","evening"}}) {
        auto bad=valid;
        auto doc=res::Json::parse(bad.back().data);
        doc["resource_pack"][field.first]=field.second;
        bad.back().data=doc.dump();
        refuse("invalid material manifest",bad);
    }
    refuse("native with indexed texture",sample("1.0.0",rules,true));
    for (const auto& item:std::vector<res::Json>{
            {{"atlas","missing"}},{{"heightSource","luma"}},{{"atlas","rough"},{"heightSource",""}},
            {{"atlas","rough"},{"palettePair",true}},{{"atlas","rough"},{"tileAxes","xy"}},
            {{"atlas","rough"},{"grain",0}},{{"atlas","rough"},{"heightScale",0.051}},
            {{"atlas","rough"},{"extra",1}}}) {
        auto bad=res::Json::parse(rules);
        bad["materials"][key]=item;
        refuse("invalid native atlas rule",sample("1.0.0",bad.dump()));
    }
    for (const auto* bad:{
            R"({"format":1,"applyToReplacements":true,"materials":{"1x1_1234567890abcdef.png":{"atlas":"rough"}}})",
            R"({"format":1,"materials":{"../bad.png":{"atlas":"rough"}}})",
            R"({"format":1,"materials":{}})",
            R"({"format":1,"materials":{"1x1_1234567890abcdef.png":{"atlas":"missing","atlas":"rough"}}})",
            R"({"format":1,"unknown":0,"materials":{"1x1_1234567890abcdef.png":{"atlas":"rough"}}})"})
        refuse("invalid native rules",sample("1.0.0",bad));
    install(valid);
    check(inspect().same && inspect().info.materialOnly() && fs::exists(atlas) && !fs::exists(live/"Textures") &&
          !fs::exists(w.mods/"ShaderPacks/evening") && slyforge::packs::selectedResources(w.mods)==live,
          "standalone native material discovered without a texture folder or a preset");
    refuse("texture over native",makeResources("2.0.0",false));
    const auto original=read(atlas);
    fs::create_directory(live/"Textures");
    bool blocked=false;
    try { change(res::Action::Remove); } catch (const std::exception&) { blocked=true; }
    check(blocked && fs::is_directory(live/"Textures") && read(atlas)==original,
          "undeclared folder protected during removal");
    fs::remove(live/"Textures");
    install(sample("2.0.0",rules));
    const auto backup=res::installed(prev,"brick");
    check(read(atlas)!=original && backup && backup->materialOnly(),"material upgrade with backup");
    change(res::Action::Restore);
    check(read(atlas)==original && !fs::exists(live/"Textures"),"material rollback");
    change(res::Action::Remove);
    check(!fs::exists(live) && !res::installed(prev,"brick") && slyforge::packs::selectedResources(w.mods).empty(),
          "material removal and deselection");
    install(makeResources("1.0.0",false));
    refuse("native over texture",sample("2.0.0",rules));
    change(res::Action::Remove);
}

void resourcePackages(const World& world) {
    materialOnlyPackages(world);
    const auto folder=world.root/"resource-tests";
    fs::create_directory(folder);
    World w{folder,folder/"Mods",folder/"resources.sly3mod"};
    const auto root=w.mods;
    const auto live=root/"ResourcePacks/brick";
    const auto shader=root/"ShaderPacks/evening";
    const auto script=shader/"post.frag";
    const auto texture=live/"Textures/1x1_1234567890abcdef.png";
    const auto other=root/"Packages/my-mod/mod.json";
    const auto project=folder/"Editor/my-project/project.json";
    write(other,"other-mod");
    write(project,"private");
    write(folder/"save.dat","untouched");

    auto inspect=[&](const std::string& region="Europe") {
        res::zip::Contents c;
        res::zip::open(c,w.archive);
        return res::reviewInstall(c,w.archive,root,region);
    };
    auto rejected=[&](auto&& operation,const char* why) {
        try { operation(); check(false,why); }
        catch (const std::exception&) {}
    };
    auto run=[&](const res::Review& r) {
        res::Progress progress;
        check(progress.canCancel(),"a fresh package check should be cancellable");
        res::apply(root,r,progress);
        check(progress.committed && !progress.canCancel(),"cleanup cannot cancel a committed version");
    };
    auto make=[&](const std::string& version,bool preset=true) {
        write(w.archive,zipOf(makeResources(version,preset)));
        return inspect();
    };
    const auto v1=make("1.0.0");
    const auto archive=zipOf(makeResources("1.0.0"));
    write(w.archive,withZip64Offset(archive,0));
    check(inspect().info.identity==v1.info.identity,"offset-only ZIP64 resource archive");
    w.refused("offset outside archive",withZip64Offset(archive,archive.size()+100),[&]{inspect();});
    w.refused("overflowing ZIP64 offset",withZip64Offset(archive,~uint64_t(0)-2),[&]{inspect();});
    write(w.archive,archive);
    check(v1.info.author=="Artist","pack review retains the creator");
    {
        const std::string name = "256x384_0123456789abcdef.png";
        nlohmann::json doc = {{"optics", {{"format",1},{"frame",name},{"mist",true}}}};
        const auto frame = slyforge::packs::readOptics(doc);
        check(frame.rim[0] == name && frame.rim[1] == name && frame.mist, "shared binocular frame");
        check(slyforge::packs::readOptics(nlohmann::json::object()).rim[0].empty(), "original binocular frame");
        nlohmann::json v2 = {{"optics", {{"format",2},{"art","native"},{"ink",85},{"mist",true}}}};
        const auto nativeOptics = slyforge::packs::readOptics(v2);
        check(nativeOptics.rim[0].empty() && nativeOptics.ink == 85 && nativeOptics.mist, "native binocular artwork");
        for (int bad : {-1,0,101}) {
            v2["optics"]["ink"] = bad;
            bool failed = false;
            try { (void)slyforge::packs::readOptics(v2); } catch (...) { failed = true; }
            check(failed, "invalid native binocular ink");
        }
        v2["optics"]["ink"] = 80;
        v2["optics"]["frame"] = name;
        bool mixed = false;
        try { (void)slyforge::packs::readOptics(v2); } catch (...) { mixed = true; }
        check(mixed, "no double binocular frame");
        for (const char* bad : {"../frame.png", "256x384_0123456789abcde/.png", "256x384_0123456789abcdeG.png"}) {
            doc["optics"]["engineer"] = bad;
            bool failed = false;
            try { (void)slyforge::packs::readOptics(doc); }
            catch (const std::exception&) { failed=true; }
            check(failed,"unsafe binocular filename");
        }
    }
    auto invalidAuthor=nlohmann::json::parse(makeResources("1.0.0").back().data);
    invalidAuthor["author"]="Artist\nExtra line";
    rejected([&]{res::describe(invalidAuthor.dump());},"multi-line author");
    check(v1.info.identity==inspect("USA").info.identity && !fs::exists(live),"regional review has no install side effects");
    rejected([&]{inspect("Japan");},"resource region");
    check(!res::enoughSpace(4096,4097) && !res::enoughSpace(4096,4096) && res::enoughSpace(1ull<<32,3ull<<30),
          "resource free space uses 64-bit arithmetic");
    w.refused("no legacy resource import",zipOf(makeResources("1.0.0")));
    for (const auto& path:{"files/overlay.txt","binaries/main.wasm","ShaderPacks/evening/common.glsl",
                          "ResourcePacks/brick/Textures/../save.dat","resourcepacks/brick/materials.json"}) {
        auto invalid=makeResources("1.0.0");
        invalid.push_back({path,"no"});
        w.refused("resource allowlist",zipOf(invalid),[&]{inspect();});
    }
    auto broken=makeResources("1.0.0");
    const auto& pngBytes=broken.front().data;
    res::PngStream split;
    bool valid=true;
    for (unsigned char c:pngBytes) valid=valid && split.feed(&c,1);
    check(valid && split.complete() && split.width==4 && split.height==4,"bytewise PNG validation");
    res::PngStream bad;
    auto corrupt=pngBytes;
    corrupt.back()^=1;
    check(!bad.feed(reinterpret_cast<const unsigned char*>(corrupt.data()),corrupt.size()),"corrupt PNG trailer");
    res::PngStream shortFile;
    check(shortFile.feed(reinterpret_cast<const unsigned char*>(pngBytes.data()),pngBytes.size()-1) &&
          !shortFile.complete(),"truncated PNG");
    // IDAT reads can stop mid-match while the PNG decoder is flushing its
    // dictionary. Vary callback boundaries independently of the chunk layout.
    std::vector<unsigned char> rows(512*512*3);
    for (size_t i=0;i<rows.size();++i) rows[i]=static_cast<unsigned char>((i/93) ^ (i/2049));
    size_t len=0;
    auto* rgb=static_cast<unsigned char*>(tdefl_write_image_to_png_file_in_memory(rows.data(),512,512,3,&len));
    if (!rgb) throw std::runtime_error("PNG row fixture");
    for (size_t step: {1u,37u,509u,4093u,16383u,32768u}) {
        res::PngStream stream;
        bool ok=true;
        for (size_t i=0;i<len && ok;i+=step) ok=stream.feed(rgb+i,std::min(step,len-i));
        check(ok && stream.complete() && stream.width==512 && !stream.alpha,"PNG decoder split inside deflate run");
    }
    mz_free(rgb);
    broken[1].data[0]^=1;
    write(w.archive,zipOf(broken));
    rejected([&]{run(v1);},"resource file hash failed");
    check(!fs::exists(live) && !fs::exists(shader),"failed install left files visible");
    make("1.0.1");
    rejected([&]{run(v1);},"archive replaced after review");
    make("1.0.0");
    res::Progress cancel;
    cancel.cancel=true;
    rejected([&]{res::apply(root,v1,cancel);},"resource cancelled");
    check(!fs::exists(live) && !fs::exists(shader),"cancelled install left files visible");

    const auto lost=res::zip::stagingDirectory(res::store(root));
    const auto partial=lost/"new";
    write(partial/texture.lexically_relative(root),pngBytes);
    write(partial/script.lexically_relative(root),"private change");
    write(partial/"personal.slyn","my project");
    check(!res::retryPossible(root,v1.info),"unmarked incoming files do not qualify for retry");
    write(lost/".receiving",std::string(64,'x'));
    check(!res::retryPossible(root,v1.info),"a different package cannot qualify for retry");
    write(lost/".receiving",v1.info.identity);
    check(res::retryPossible(root,v1.info) && fs::exists(partial/texture.lexically_relative(root)),
          "review with a matching interruption defers the space check without touching incoming files");
    run(v1);
    check(!res::retryPossible(root,v1.info),"retry no longer defers space check after cleanup");
    check(!fs::exists(partial/texture.lexically_relative(root)) &&
          read(partial/script.lexically_relative(root))=="private change" &&
          read(partial/"personal.slyn")=="my project","retry cleans only matching, interrupted file content");
    check(fs::exists(texture) && fs::exists(script) && !fs::exists(root/"Packages/brick"),"pack destinations");
    check(inspect().same && inspect("USA").same,"same version detected");
    slyforge::packs::Library effects;
    effects.root=root;
    check(slyforge::packs::selectedResources(root)==live && effects.selection().id.empty(),"standalone texture choice");
    effects.save({"evening",false,1,136,42});
    const auto legacy=effects.selection();
    check(legacy.id=="evening" && legacy.mix==100 && legacy.saturation==100 && !legacy.sharpness && !legacy.bloom,
          "previous profiles keep their original colours");
    auto adjusted=legacy;
    adjusted.mix=33;
    adjusted.saturation=160;
    adjusted.sharpness=14;
    adjusted.bloom=4;
    effects.save(adjusted);
    check(effects.selection()==adjusted,"shader tuning round trip");
    for(auto invalid:{&slyforge::packs::Choice::mix,&slyforge::packs::Choice::saturation,
                      &slyforge::packs::Choice::sharpness,&slyforge::packs::Choice::bloom}) {
        auto wrong=adjusted;
        wrong.*invalid=205;
        rejected([&]{effects.save(wrong);},"out of range shader adjustment");
    }
    check(effects.selection()==adjusted,"invalid adjustments must preserve the previous selection");
    effects.save(legacy);
    const auto original=read(texture);
    const auto update=make("1.1.0");
    check(update.samePreset,"identical preset may retain an active choice during review");
    const auto previousCode=read(script);
    write(script,previousCode+"\n");
    check(!inspect().samePreset,"a preset identifier alone does not imply an unchanged shader");
    write(script,previousCode);
    write(live/"extra.txt","user");
    rejected([&]{run(update);},"edited folder must survive update");
    check(read(live/"extra.txt")=="user" && read(texture)==original,"unmanaged files preserved");
    fs::remove(live/"extra.txt");
    const auto saved=read(effects.preferences());
    write(effects.preferences(),"{");
    rejected([&]{run(update);},"invalid shader preference must not publish the new shader");
    check(res::installed(root,"brick")->version=="1.0.0" && read(effects.preferences())=="{","failed update changed data");
    write(effects.preferences(),saved);
    run(update);
    const auto withoutShader=effects.selection();
    check(withoutShader.id.empty() && withoutShader.parallax==136 && withoutShader.pbr==42 && withoutShader.paths==1,
          "unapproved updated shader inactive, other settings retained");
    const auto prev=res::backup(root,"brick");
    check(res::installed(root,"brick")->version=="1.1.0" && res::installed(prev,"brick")->version=="1.0.0",
          "updated with rollback copy");
    res::Progress restoreProgress;
    const auto restore=res::reviewChange(root,"brick",res::Action::Restore);
    check(restore.samePreset,"unchanged shader during restore");
    res::apply(root,restore,restoreProgress,true,true);
    check(effects.selection().id=="evening","restored preset explicitly selected");
    check(res::installed(root,"brick")->version=="1.0.0" && res::installed(prev,"brick")->version=="1.1.0",
          "rollback restored pack and shader");

    // Simulate process loss between the two directory renames. The second
    // step has been journaled but not completed. Recovery must be idempotent.
    const auto stage=res::zip::stagingDirectory(res::store(root));
    fs::create_directories(stage/"old/ResourcePacks");
    fs::create_directories(stage/"old/ShaderPacks");
    const auto id=v1.info.identity;
    res::Transaction interrupted(root,{{"id","brick"},{"preset","evening"},{"stage",stage.filename().string()},
                       {"action",int(res::Action::Remove)},{"current",id},{"new",id},{"previous",""}});
    const auto leftover=res::store(root)/"pending.json.new";
    write(leftover,"partial");
    interrupted.record(1);
    res::Transaction::move(interrupted.moves[0],false);
    interrupted.record(2);
    const auto second=res::store(root)/"pending.json.new.1";
    write(second,"uncommitted");
    res::recover(root);
    res::recover(root);
    check(read(texture)==original && fs::exists(script),"recovered a partial swap");
    check(read(leftover)=="partial" && read(second)=="uncommitted",
          "recovery must preserve unknown files and tolerate interrupted journal writes");

    auto remove=res::reviewChange(root,"brick",res::Action::Remove);
    auto edited=read(script);
    write(script,edited+"//edited");
    res::Progress again;
    rejected([&]{res::verifyCurrent(root,v1.info,again);},"same version must not mask a changed preset");
    rejected([&]{run(remove);},"user shader change must survive removal");
    check(read(script)==edited+"//edited" && read(texture)==original && effects.selection().id=="evening" &&
          slyforge::packs::selectedResources(root)==live,"failed removal changed files or selections");
    write(script,edited);
    run(remove);
    check(!fs::exists(live) && !fs::exists(shader) && !res::installed(prev,"brick") &&
          slyforge::packs::selectedResources(root).empty() && effects.selection().id.empty(),"managed removal and deselection");

    // Stop at the real commit boundary, before the worker gets to cleanup.
    // The launcher must not undo the committed move or scan retired files.
    auto stopAfterCommit=[&](const res::Review& r) {
        const auto scratch=res::zip::stagingDirectory(res::store(root));
        for (auto key:{"old","discard"}) {
            fs::create_directories(scratch/key/"ResourcePacks");
            fs::create_directories(scratch/key/"ShaderPacks");
        }
        res::Progress progress;
        const bool updating=r.action==res::Action::Install;
        if (updating) {
            res::zip::Contents c;
            res::zip::open(c,r.source);
            write(scratch/".receiving",r.info.identity);
            res::extract(c,res::inspect(c),scratch/"new",progress);
        }
        res::Json plan={{"id",r.info.id},{"preset",r.info.preset},{"stage",scratch.filename().string()},
                        {"action",int(r.action)},{"current",r.current->identity},{"new",r.info.identity},
                        {"previous",r.previous->identity}};
        res::stageChoice(plan,root,scratch,true,r.info.id,updating);
        res::Transaction tx(root,plan);
        tx.commit([&]{
            res::verifyInstalled(scratch/"discard",*r.previous,progress);
            if (!updating) res::verifyInstalled(scratch/"old",*r.current,progress);
        });
        progress.phase=res::Progress::Phase::Installing;
        progress.cancel=true;
        rejected([&]{res::cleanCommitted(tx,progress);},"interrupted cleanup");
        check(progress.phase==res::Progress::Phase::Checking && progress.fileCount>0,
              "cleanup must expose progress after commit");
        res::recover(root);
        check(fs::exists(scratch/".committed") && !fs::exists(tx.journal) &&
              fs::exists(scratch/"discard"/texture.lexically_relative(root)),"committed cleanup was not deferred");
        return scratch;
    };
    run(make("2.0.0"));
    run(make("2.1.0"));
    const auto latest=make("2.2.0");
    const auto upgrade=stopAfterCommit(latest);
    const auto retired=upgrade/"discard"/texture.lexically_relative(root);
    const auto sums=upgrade/"discard"/"ResourcePacks/brick/SHA256SUMS";
    const auto correct=read(sums);
    const auto marker=upgrade/".committed";
    const auto committed=read(marker);
    auto wrong=res::Json::parse(committed);
    wrong["stage"]=stage.filename().string();
    write(marker,wrong.dump());
    res::verifyCurrent(root,latest.info,again);
    check(fs::exists(retired),"cleanup trusted a different stage");
    write(marker,committed);
    write(sums,correct+"changed");
    res::verifyCurrent(root,latest.info,again);
    check(fs::exists(retired) && read(sums)==correct+"changed","cleanup trusted a changed index");
    write(sums,correct);
    fs::remove(retired); // an earlier cleanup already removed one file
#ifdef _WIN32
    // Keep the last indexed file readable, but deny delete sharing. Retrying
    // must tolerate all preceding entries having already been reclaimed.
    const auto lockedPath=upgrade/"discard"/script.lexically_relative(root);
    const auto held=CreateFileW(lockedPath.c_str(),GENERIC_READ,FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (held==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot hold the retired shader.");
    res::verifyCurrent(root,latest.info,again);
    CloseHandle(held);
    check(read(marker)==committed && read(sums)==correct && fs::exists(lockedPath) &&
          !fs::exists(upgrade/"discard/ResourcePacks/brick/Materials/rough.png"),
          "a locked retired file lost its cleanup receipt");
#endif
    res::verifyCurrent(root,latest.info,again);
    check(!fs::exists(upgrade) && res::installed(root,"brick")->version=="2.2.0" &&
          res::installed(prev,"brick")->version=="2.1.0","cleanup of retired backup affected a kept version");

    const auto removed=stopAfterCommit(res::reviewChange(root,"brick",res::Action::Remove));
    const auto old=removed/"old";
    const auto editedScript=old/script.lexically_relative(root);
    const auto foreign=old/"ResourcePacks/brick/personal.slyn";
    const auto linked=removed/"discard"/texture.lexically_relative(root);
    const auto symbolic=old/"ResourcePacks/brick/Materials/rough.png";
    const auto external=folder/"external.png";
    write(editedScript,"player edit");
    write(foreign,"private");
    std::error_code linkError,symlinkError;
    fs::create_hard_link(linked,folder/"linked.png",linkError);
    fs::rename(symbolic,external);
    fs::create_symlink(external,symbolic,symlinkError);
    const auto restart=make("3.0.0");
    check(res::retryPossible(root,restart.info) && !fs::exists(live),"committed removal space not reclaimable");
    run(restart);
    check(read(editedScript)=="player edit" && read(foreign)=="private" &&
          fs::exists(external) && (symlinkError || fs::is_symlink(symbolic)) &&
          (linkError || fs::exists(linked)) && !fs::exists(old/texture.lexically_relative(root)) &&
          !fs::exists(removed/"discard"/script.lexically_relative(root)) &&
          !fs::exists(removed/".committed") && res::installed(root,"brick")->version=="3.0.0",
          "cleanup must remove only matching files from both retired versions");
    run(res::reviewChange(root,"brick",res::Action::Remove));
    write(script,"local shader");
    rejected([&]{make("1.0.0");},"conflicting shader");
    run(make("1.0.0",false));
    run(res::reviewChange(root,"brick",res::Action::Remove));
    check(read(script)=="local shader" && read(project)=="private" && read(other)=="other-mod" &&
          read(folder/"save.dat")=="untouched","standalone texture pack changed other files");
    std::puts("Resource packages: separate HD, shader, PAL/USA, integrity, cancel, update, recovery, removal");
}
