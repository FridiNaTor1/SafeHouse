#pragma once
#include "resource_package.h"
#include "../../platform/install.h"
#include <optional>

namespace cane::mods::resource {

inline bool occupied(const fs::path& path) {
    return fs::exists(fs::symlink_status(path));
}
inline fs::path absoluteRoot(const fs::path& mods) {
    auto root = fs::absolute(mods).lexically_normal();
    config::safePath(root);
    return root;
}

inline std::string receipt(const fs::path& path, size_t limit) {
    config::safePath(path);
    require(packs::plain(path,false) && fs::hard_link_count(path)==1, "Invalid resource pack receipt.");
    return packs::read(path,limit);
}
inline std::optional<Info> installed(const fs::path& root, const std::string& id) {
    require(validName(id), "Invalid resource pack name.");
    const auto dir = root/"ResourcePacks"/id;
    if (!occupied(dir)) return {};
    config::safePath(dir);
    require(packs::plain(dir,true) && occupied(dir/kManifestName), "This folder already contains a different pack.");
    auto info = describe(receipt(dir/kManifestName,metadataLimit));
    require(info.id==id && packs::plain(dir/indexName,false), "This folder already contains a different pack.");
    if (!info.preset.empty())
        require(receipt(root/info.shader()/".resource-owner",64)==info.identity, "Unexpected shader owner.");
    return info;
}

enum class Action { Install, Restore, Remove };
struct Review {
    Action action = Action::Install;
    fs::path source;
    Info info;
    std::optional<Info> current, previous;
    uint64_t bytes = 0;
    bool same = false;
    bool samePreset = false;
};

inline fs::path store(const fs::path& root) { return root/".slyforge"/"resource-installs"; }
inline fs::path backup(const fs::path& root, const std::string& id) { return store(root)/"previous"/id; }
inline fs::path needFolder(const fs::path& root, const std::string& name) {
    const auto folder = root/name;
    config::ensureDirectory(folder);
    return folder;
}
inline fs::path lockPath(const fs::path& root) {
    auto path = needFolder(root,".slyforge")/"library.lock";
    if (occupied(path)) {
        config::safePath(path);
        require(packs::plain(path,false) && fs::hard_link_count(path)==1, "Unsafe mod library lock.");
    }
    return path;
}
inline bool enoughSpace(uint64_t free, uint64_t bytes) {
    return free >= bytes && free-bytes >= (16ull << 20);
}
inline bool hasSpace(fs::path dir, uint64_t bytes) {
    while (!dir.empty() && !fs::exists(dir) && dir!=dir.parent_path()) dir=dir.parent_path();
    const auto available=fs::space(dir).available;
    return available != uintmax_t(-1) && enoughSpace(available,bytes);
}
constexpr auto noSpace="Not enough free space for this resource pack.";

inline bool stageName(std::string_view name) {
    return name.starts_with(".import-") && name.size()>8 && name.size()<64 &&
           name.find_first_not_of("0123456789-",8)==name.npos;
}
inline bool committedStage(const fs::path& stage) {
    return stageName(portable(stage.filename())) && packs::plain(stage,true) && packs::plain(stage/".committed",false);
}
inline bool matchesIncoming(const fs::path& stage,const Info& info) {
    if (!stageName(portable(stage.filename())) || !packs::plain(stage,true) || occupied(stage/".committed")) return false;
    const auto flag=stage/".receiving";
    if (!packs::plain(flag,false) || !packs::plain(stage/"new",true)) return false;
    try { return receipt(flag,64)==info.identity; }
    catch (const std::exception&) { return false; }
}
inline bool retryPossible(const fs::path& root,const Info& info) {
    if (!packs::plain(store(root),true)) return false;
    config::safePath(store(root));
    for (const auto& entry:fs::directory_iterator(store(root)))
        if (matchesIncoming(entry.path(),info) || committedStage(entry.path())) return true;
    return false;
}

inline Review reviewInstall(zip::Contents& c, const fs::path& file, const fs::path& mods, const std::string& region) {
    require(region=="USA" || region=="Europe" || region.starts_with("Europe v"), "Select Europe or USA for Sly 3 first.");
    const auto pack=inspect(c);
    // Allow room for filesystem block rounding, the journal and preferences.
    Review r{Action::Install,file,pack.info};
    r.bytes=c.total + uint64_t(c.entries.size())*4096;
    auto root=fs::absolute(mods).lexically_normal();
    if (occupied(root)) {
        config::safePath(root);
        r.current=installed(root,r.info.id);
        r.previous=installed(backup(root,r.info.id),r.info.id);
        if (r.current) {
            require(r.current->materialOnly()==r.info.materialOnly() &&
                    (!r.previous || r.previous->materialOnly()==r.info.materialOnly()),
                    "A different resource pack type needs its own id.");
            require(r.current->preset==r.info.preset, "A new pack must keep the previous shader name.");
            r.same=r.info.identity==r.current->identity;
            require(r.same || compareVersions(r.info.version,r.current->version)>0, "Select a newer pack version.");
            // Only offer to keep the current shader selection for an exact
            // match. A known preset name alone does not approve new code.
            if (!r.same && !r.info.preset.empty()) {
                const auto f=r.info.fragment();
                r.samePreset=digest(receipt(root/f,16384))==pack.index.at(f);
            }
        } else {
            require(!r.previous && (r.info.preset.empty() || !occupied(root/r.info.shader())),
                    "This folder already contains a different pack.");
        }
    }
    // Review is read-only. An interrupted extraction of this pack or a
    // committed removal may still occupy space until the worker runs.
    if (!r.same) require(hasSpace(root,r.bytes) || retryPossible(root,r.info),noSpace);
    return r;
}

inline Review reviewChange(const fs::path& mods, const std::string& id, Action action) {
    const auto root=absoluteRoot(mods);
    Review r;
    r.action=action;
    r.current=installed(root,id);
    r.previous=installed(backup(root,id),id);
    require(r.current && (action==Action::Remove || (action==Action::Restore && r.previous)), "No matching resource pack.");
    require(!r.previous || r.previous->materialOnly()==r.current->materialOnly(),
            "The backup belongs to a different resource pack type.");
    r.info=action==Action::Restore ? *r.previous : *r.current;
    if (action==Action::Restore && !r.info.preset.empty() && r.info.preset==r.current->preset) {
        const auto f=r.info.fragment();
        r.samePreset=receipt(root/f,16384)==receipt(backup(root,id)/f,16384);
    }
    return r;
}

constexpr auto changed = "The resource pack was changed. Your files have been kept.";
inline void verifyInstalled(const fs::path& root, const Info& info, Progress& progress) {
    // Refuse to retire modified packs, arbitrary additional files, links and
    // extra directories. The two small receipts are bound to the reviewed id.
    const auto dir=root/info.resources();
    auto entries=readIndex(info,receipt(dir/indexName,indexLimit));
    entries.emplace(info.resources()+"/"+kManifestName,info.identity);
    entries.emplace(info.resources()+"/"+indexName,info.indexHash);
    if (!info.preset.empty()) entries.emplace(info.shader()+"/.resource-owner",digest(info.identity));
    progress.files=0;
    progress.fileCount=unsigned(entries.size());
    progress.bytes=0;
    progress.total=0;
    progress.phase=Progress::Phase::Checking;
    auto visit=[&](const fs::path& base) {
        config::safePath(base);
        require(packs::plain(base,true),changed);
        for (const auto& entry : fs::recursive_directory_iterator(base)) {
            progress.check();
            auto path=entry.path();
            if (packs::plain(path,true)) {
                require((info.textures && path==dir/"Textures") || (info.materials && path==dir/"Materials"),changed);
                continue;
            }
            auto it=entries.find(portable(path.lexically_relative(root)));
            require(it!=entries.end() && packs::plain(path,false) && fs::hard_link_count(path)==1 &&
                    fs::file_size(path)<=layerLimit,changed);
            const auto signature=hashFile(path,[&]{return progress.cancel.load();});
            progress.check();
            require(signature==it->second,changed);
            entries.erase(it);
            ++progress.files;
        }
    };
    visit(dir);
    if (!info.preset.empty()) visit(root/info.shader());
    require(entries.empty(),changed);
}

// Only move complete directories on the same volume. A small write-ahead
// record stores the next rename, never an arbitrary path supplied by a ZIP.
// If the process stops, a subsequent visit to Mods reverses unfinished moves.
struct Transaction {
    struct Move {
        fs::path from, to;
        std::string owner;
        bool shader;
        bool preference = false;
    };
    fs::path root, stage, journal;
    Json plan;
    std::vector<Move> moves;

    Transaction(const fs::path& root, Json data)
        : root(root), journal(store(root)/"pending.json"), plan(std::move(data)) {
        const auto id=plan.at("id").get<std::string>(), preset=plan.at("preset").get<std::string>();
        const auto tmp=plan.at("stage").get<std::string>();
        const auto before=plan.at("current").get<std::string>(), prev=plan.at("previous").get<std::string>();
        const auto after=plan.at("new").get<std::string>();
        const int op=plan.at("action").get<int>();
        require(validName(id) && (preset.empty() || validName(preset)) && stageName(tmp) &&
                (before.empty() || lowercaseHash(before)) && (prev.empty() || lowercaseHash(prev)) &&
                lowercaseHash(after) && op>=0 && op<=int(Action::Remove),"Invalid resource installation journal.");
        stage=store(root)/tmp;
        config::safePath(stage);
        const auto prior=backup(root,id);
        auto pair=[&](const fs::path& a,const fs::path& b,const std::string& owner) {
            require(lowercaseHash(owner),"Invalid resource owner.");
            moves.push_back({a/"ResourcePacks"/id,b/"ResourcePacks"/id,owner,false});
            if (!preset.empty()) moves.push_back({a/"ShaderPacks"/preset,b/"ShaderPacks"/preset,owner,true});
        };
        // Retire changed preferences before a preset with the same id can
        // become visible. Publish the user's choices last, under the same
        // journal as the files. A restart can reverse either half.
        std::vector<Move> settings;
        for (const char* name : {"resource-pack.json","shader-engine.json"}) {
            if (!plan.contains(name)) continue;
            const auto priorHash=plan.at(name).at("before").get<std::string>();
            const auto nextHash=plan.at(name).at("after").get<std::string>();
            require((priorHash.empty() || lowercaseHash(priorHash)) && lowercaseHash(nextHash),
                    "Invalid pack settings receipt.");
            const auto live=root/".slyforge"/name;
            if (!priorHash.empty()) moves.push_back({live,stage/"old"/name,priorHash,false,true});
            settings.push_back({stage/"choices"/name,live,nextHash,false,true});
        }
        if (!prev.empty() && op!=int(Action::Restore)) pair(prior,stage/"discard",prev);
        if (!before.empty()) pair(root,stage/"old",before);
        if (op==int(Action::Install)) pair(stage/"new",root,after);
        if (op==int(Action::Restore)) pair(prior,root,prev);
        if (!before.empty() && op!=int(Action::Remove)) pair(stage/"old",prior,before);
        moves.insert(moves.end(),settings.begin(),settings.end());
    }

    static void move(const Move& m, bool reverse) {
        const auto& from=reverse?m.to:m.from;
        const auto& to=reverse?m.from:m.to;
        config::safePath(from.parent_path());
        config::safePath(to.parent_path());
        const auto& present=reverse && occupied(to) ? to : from;
        config::safePath(present);
        if (m.preference) require(digest(receipt(present,512))==m.owner,changed);
        else require(packs::plain(present,true) && (m.shader ? receipt(present/".resource-owner",64) :
                       digest(receipt(present/kManifestName,metadataLimit)))==m.owner,changed);
        if (present==to) return; // stopped after recording the step, before the rename
        require(!occupied(to),"This folder already contains a different pack.");
        fs::rename(from,to);
    }

    void record(size_t count) {
        plan["pending"]=count;
        config::writeAtomic(journal,plan.dump(),true);
    }
    void undo() {
        auto count=plan.at("pending").get<size_t>();
        require(count<=moves.size(),"Invalid resource installation step.");
        while (count) {
            move(moves[count-1],true);
            record(--count);
        }
        require(fs::remove(journal),"Could not clear the resource installation journal.");
    }
    bool safeToClean = false;
    template<class Verify>
    void commit(Verify verify) {
        try {
            for (size_t i=0;i<moves.size();++i) {
                record(i+1);
                move(moves[i],false);
            }
            verify();
            // Atomically change the recovery decision from undo to cleanup.
            // Keep the reviewed identities until the last retired file is gone.
            require(!occupied(stage/".committed"),changed);
            fs::rename(journal,stage/".committed");
            safeToClean=true;
        } catch (...) {
            if (plan.contains("pending")) {
                undo();
                safeToClean=true;
            }
            throw;
        }
    }
};

inline void recoverLocked(const fs::path& root) {
    const auto journal=store(root)/"pending.json";
    if (!occupied(journal)) return;
    Transaction interrupted(root,config::read(journal));
    interrupted.undo();
    // Only the private incoming payload can be left after all old folders
    // are back. Never delete files discovered from an untrusted journal.
}
inline void recover(const fs::path& mods) {
    if (!occupied(store(mods)/"pending.json")) return;
    const auto root=absoluteRoot(mods);
    FileLock lock(lockPath(root));
    recoverLocked(root);
}

inline bool same(const std::optional<Info>& a,const std::optional<Info>& b) {
    return (!a && !b) || (a && b && a->identity==b->identity);
}

inline void removeEmpty(const fs::path& dir) {
    if (!packs::plain(dir,true)) return;
    config::safePath(dir);
    if (fs::is_empty(dir)) fs::remove(dir);
}
inline void discardMatching(const fs::path& file,const std::string& expected,Progress& progress) {
    progress.check();
    // Let an I/O failure propagate so the worker retains the receipt. An
    // absent, linked or altered entry is deliberately skipped instead.
    if (!fs::is_regular_file(fs::symlink_status(file))) return;
    config::safePath(file);
    if (fs::hard_link_count(file)!=1 || fs::file_size(file)>layerLimit) return;
    if (hashFile(file,[&]{return progress.cancel.load();})==expected) fs::remove(file);
}
inline void discardIndexed(const fs::path& base,const Info& info,const Index& index,Progress& progress) {
    progress.files=0;
    progress.fileCount=unsigned(index.size());
    progress.bytes=0;
    progress.total=0;
    // Re-check the actual bytes at deletion time, including on the first
    // pass after commit. This can take seconds, so keep progress visible.
    progress.phase=Progress::Phase::Checking;
    for (const auto& [relative,hash]:index) {
        discardMatching(base/relative,hash,progress);
        ++progress.files;
    }
    if (!info.preset.empty()) {
        discardMatching(base/info.shader()/".resource-owner",digest(info.identity),progress);
        removeEmpty(base/info.shader());
    }
    const auto payload=base/info.resources();
    if (info.textures) removeEmpty(payload/"Textures");
    removeEmpty(payload/"Materials");
    // Keep both receipts available across interruptions during payload cleanup.
    discardMatching(payload/indexName,info.indexHash,progress);
    discardMatching(payload/kManifestName,info.identity,progress);
    removeEmpty(payload);
}

// A committed journal is only a receipt for its own private stage. Never
// replay its paths or delete a tree. Missing payload entries were already
// cleared before interruption. Changed files and links are left alone.
inline void cleanCommitted(const Transaction& t, Progress& progress) {
    const auto& stage=t.stage;
    const auto& plan=t.plan;
    const auto id=plan.at("id").get<std::string>();
    const auto op=Action(plan.at("action").get<int>());
    const auto marker=stage/".committed";
    require(!t.moves.empty() && plan.at("pending")==t.moves.size() &&
            plan.size()==8u+plan.contains("resource-pack.json")+plan.contains("shader-engine.json") &&
            (op!=Action::Remove || plan.at("current")==plan.at("new")) && config::read(marker)==plan,changed);
    auto retire=[&](const fs::path& base,const std::string& owner) {
        const auto dir=base/"ResourcePacks"/id;
        if (owner.empty() || !occupied(dir)) return;
        if (occupied(dir/kManifestName)) {
            const auto info=describe(receipt(dir/kManifestName,metadataLimit));
            require(info.id==id && info.identity==owner && info.preset==plan.at("preset").get<std::string>(),changed);
            if (occupied(dir/indexName)) {
                const auto index=readIndex(info,receipt(dir/indexName,indexLimit));
                if (!info.preset.empty() && occupied(base/info.fragment()))
                    require(receipt(base/info.shader()/".resource-owner",64)==owner,changed);
                discardIndexed(base,info,index,progress);
            } else discardMatching(dir/kManifestName,owner,progress);
        }
        removeEmpty(dir);
    };
    if (op==Action::Remove) retire(stage/"old",plan.at("current").get<std::string>());
    if (op!=Action::Restore) retire(stage/"discard",plan.at("previous").get<std::string>());
    for (const auto* key:{"resource-pack.json","shader-engine.json"})
        if (plan.contains(key)) discardMatching(stage/"old"/key,plan.at(key).at("before").get<std::string>(),progress);
    if (op==Action::Install) discardMatching(stage/".receiving",digest(plan.at("new").get<std::string>()),progress);
    for (const auto* key:{"new","old","discard"}) {
        removeEmpty(stage/key/"ResourcePacks");
        removeEmpty(stage/key/"ShaderPacks");
        removeEmpty(stage/key);
    }
    removeEmpty(stage/"choices");
    if (config::read(marker)==plan) fs::remove(marker);
    removeEmpty(stage);
}

// Only import workers under the library lock pay for hashing. Launch and
// opening the Mods page only roll back an uncommitted transaction.
inline void reclaimCommitted(const fs::path& root,Progress& progress) {
    if (!packs::plain(store(root),true)) return;
    config::safePath(store(root));
    for (const auto& entry:fs::directory_iterator(store(root))) {
        const auto stage=entry.path();
        if (!committedStage(stage)) continue;
        try {
            auto plan=config::read(stage/".committed");
            require(plan.at("stage")==portable(stage.filename()),changed);
            cleanCommitted(Transaction(root,std::move(plan)),progress);
        } catch (const std::exception&) {
            // A locked or altered receipt cannot block another installation.
            progress.check();
        }
    }
}

inline void verifyCurrent(const fs::path& mods,const Info& info,Progress& progress) {
    const auto root=absoluteRoot(mods);
    FileLock lock(lockPath(root));
    recoverLocked(root);
    require(same(installed(root,info.id),info),changed);
    verifyInstalled(root,info,progress);
    reclaimCommitted(root,progress);
}

// A power loss can interrupt extraction before there is a swap journal.
// On an explicit retry of that exact package, reclaim only incoming files
// whose bytes still match its reviewed index. Never remove an old installation,
// a backup, a directory tree, or anything based on a recorded path alone.
inline void reclaimIncoming(const fs::path& root,const Package& pack,Progress& progress) {
    const auto& info=pack.info;
    for (const auto& entry:fs::directory_iterator(store(root))) {
        const auto stage=entry.path();
        if (!matchesIncoming(stage,info)) continue;
        const auto flag=stage/".receiving";
        const auto incoming=stage/"new";
        try {
            config::safePath(incoming);
            discardIndexed(incoming,info,pack.index,progress);
            removeEmpty(incoming/"ResourcePacks");
            removeEmpty(incoming/"ShaderPacks");
            removeEmpty(incoming);
            for (const auto* key:{"old","discard"}) {
                removeEmpty(stage/key/"ResourcePacks");
                removeEmpty(stage/key/"ShaderPacks");
                removeEmpty(stage/key);
            }
            fs::remove(flag);
            removeEmpty(stage);
        } catch (const std::exception&) {
            // A locked file or foreign receipt cannot authorise cleanup.
            progress.check();
        }
    }
}

inline void stageChoice(Json& plan,const fs::path& root,const fs::path& stage,
                        bool resources,const std::string& id,bool enable) {
    if (id.empty()) return;
    packs::Library lib;
    lib.root=root;
    lib.resources=resources;
    const auto path=lib.preferences();
    const auto name=portable(path.filename());
    const bool exists=occupied(path);
    const auto old=exists?receipt(path,512):std::string{};
    const auto selected=lib.selection().id;
    auto doc=exists?parse(old):Json::object();
    if (exists) require(doc.at("selected")==selected,changed);
    if (enable ? selected==id : selected!=id) return;
    doc["selected"]=enable?id:std::string{};
    const auto data=doc.dump();
    require(data.size()<=512,"Invalid shader choice.");
    config::writeAtomic(needFolder(stage,"choices")/name,data);
    plan[name]={{"before",exists?digest(old):""},{"after",digest(data)}};
}

inline void apply(const fs::path& mods,const Review& r,Progress& progress,bool textures=true,bool shader=false) {
    require(validName(r.info.id) && !r.same,"Review this pack again.");
    auto dir=fs::absolute(mods).lexically_normal();
    if (!occupied(dir)) {
        config::safePath(dir.parent_path());
        config::ensureDirectory(dir);
    }
    const auto root=absoluteRoot(dir);
    FileLock lock(lockPath(root));
    needFolder(root/".slyforge","resource-installs");
    recoverLocked(root);
    const auto prev=backup(root,r.info.id);
    auto folders=[&](const fs::path& base) {
        needFolder(base,"ResourcePacks");
        if (!r.info.preset.empty()) needFolder(base,"ShaderPacks");
    };
    auto check=[&](const fs::path& where,const std::optional<Info>& expected) {
        const auto actual=installed(where,r.info.id);
        require(same(actual,expected),changed);
        if (actual) {
            require(actual->preset==r.info.preset && actual->materialOnly()==r.info.materialOnly(),changed);
        } else require(r.info.preset.empty() || !occupied(where/r.info.shader()),"This folder already contains a different pack.");
    };
    check(root,r.current);
    check(prev,r.previous);
    const auto parent=fs::canonical(store(root));
    zip::Stage staging{parent,{}};
    if (r.action==Action::Install) {
        zip::Contents contents;
        zip::open(contents,r.source);
        auto pack=inspect(contents);
        require(pack.info.identity==r.info.identity && contents.total+uint64_t(contents.entries.size())*4096==r.bytes,
                "The package changed after review. Please import it again.");
        progress.check();
        reclaimCommitted(root,progress);
        reclaimIncoming(root,pack,progress);
        require(hasSpace(root,r.bytes),noSpace);
        staging.path=zip::stagingDirectory(parent);
        config::writeAtomic(staging.path/".receiving",pack.info.identity);
        extract(contents,pack,needFolder(staging.path,"new"),progress);
    } else staging.path=zip::stagingDirectory(parent);
    const auto stage=staging.path;
    folders(root);
    folders(needFolder(needFolder(store(root),"previous"),r.info.id));
    folders(needFolder(stage,"old"));
    folders(needFolder(stage,"discard"));
    // Nothing from the installed pack may be deleted on the strength of a
    // check performed before a potentially long extraction. Verify retained
    // folders now, and the ones due to be discarded after moving them.
    const bool remove=r.action==Action::Remove;
    if (r.current && !remove) verifyInstalled(root,*r.current,progress);
    if (r.previous && r.action==Action::Restore) verifyInstalled(prev,*r.previous,progress);
    progress.check();
    Json plan={{"id",r.info.id},{"preset",r.info.preset},{"action",int(r.action)},
               {"stage",portable(stage.filename())},{"new",r.info.identity},
               {"current",r.current?r.current->identity:""},{"previous",r.previous?r.previous->identity:""}};
    stageChoice(plan,root,stage,true,r.info.id,textures && !remove);
    stageChoice(plan,root,stage,false,r.info.preset,shader && !remove);
    Transaction t(root,std::move(plan));
    progress.phase=Progress::Phase::Installing;
    try {
        t.commit([&]{
            if (r.previous && r.action!=Action::Restore) verifyInstalled(stage/"discard",*r.previous,progress);
            if (r.current && remove) verifyInstalled(stage/"old",*r.current,progress);
            progress.check();
            progress.phase=Progress::Phase::Installing;
        });
    } catch (...) {
        // An unreadable or missing journal is not proof of a clean rollback.
        if (!t.safeToClean) staging.path.clear();
        throw;
    }
    // A successful commit cannot be undone. Keep its receipt if a file is
    // locked or the launcher closes, and finish from the next import worker.
    progress.committed=true;
    staging.path.clear();
    try { cleanCommitted(t,progress); } catch (const std::exception&) {}
}
} // namespace cane::mods::resource
