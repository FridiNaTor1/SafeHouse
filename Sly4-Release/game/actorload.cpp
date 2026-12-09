// Any character in any level: an actor's data copied from another level's cooked pack. See actorload.h.
#include "actorload.h"

#include "data.h"
#include "level.h"
#include "progress.h"
#include "streaming.h"

#include "cooked.h"
#include "havok_native.h"
#include "material.h"
#include "mesh.h"
#include "name_hash.h"
#include "world/hud.h"
#include "scene.h"
#include "xmbl.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>

namespace cane::sly4::actors {
namespace {

// copied external leaves get node numbers from here on: the level's fetch hands them to the other level's tree
constexpr uint32_t kForeignNode = 0x80000000u;

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    std::replace(s.begin(), s.end(), '/', '\\');
    return s;
}

std::string attr(const ape::XmbNode& n, const char* name) {
    const char* v = n.GetString(ape::HashName(name));
    return v ? v : "";
}

// the ENTF documents of a cooked level, parsed (path, document)
struct EntityDoc {
    const hp::CookedResource* res;
    std::unique_ptr<ape::XmblDocument> doc;
};
std::vector<EntityDoc> entityDocs(const hp::Cooked& cooked) {
    std::vector<EntityDoc> out;
    for (const hp::CookedResource& r : cooked.resources)
        if (r.group == "ENTF") {
            try {
                out.push_back({&r, std::make_unique<ape::XmblDocument>(readXmb(r.data, r.path))});
            } catch (const std::exception&) {
            }
        }
    return out;
}

// the definition named `actor` in a document (a <Defs> child), or a null node
ape::XmbNode findDef(const ape::XmblDocument& doc, const std::string& actor) {
    static const uint32_t kDefs = ape::HashName("Defs");
    const uint32_t want = ape::HashName(actor);
    const ape::XmbNode ents = doc.FindRoot("ENTITIES");
    for (ape::XmbNode defs = ents ? ents.FirstChild(kDefs) : ape::XmbNode(); defs; defs = defs.NextSibling(kDefs))
        for (ape::XmbNode d = defs.FirstChild(); d; d = d.NextSibling())
            if (const char* n = d.GetString(ape::HashName("Name")); n && ape::HashName(n) == want) return d;
    return {};
}

// every string attribute's hash and every 32-bit value under a node (the names a document can refer to)
void collectNames(const ape::XmbNode& n, std::set<uint32_t>& out, std::vector<std::string>* groups) {
    for (uint32_t i = 0; i < n.AttrCount(); ++i) {
        uint32_t hash = 0;
        ape::XmbType type{};
        const uint8_t* value = nullptr;
        if (!n.Attr(i, &hash, &type, &value)) continue;
        if (const char* s = n.GetString(hash)) out.insert(ape::HashName(s));
        uint32_t u = 0;
        if (n.GetU32(hash, &u, 0) && u) out.insert(u);
    }
    static const uint32_t kGroup = ape::HashName("AsyncFileGroup");
    if (groups && n.NameHash() == kGroup)
        if (const char* g = n.GetString(ape::HashName("Name")); g && std::find(groups->begin(), groups->end(), g) == groups->end())
            groups->push_back(g);
    for (ape::XmbNode c = n.FirstChild(); c; c = c.NextSibling()) collectNames(c, out, groups);
}

const hp::CookedChunk* child(const hp::CookedChunk* it, std::string_view tag) {
    for (const auto& k : it->children)
        if (k.name() == tag) return &k;
    return nullptr;
}

// the items of a cooked level by kind and name hash
struct Items {
    struct Item {
        std::string profile;
        const hp::CookedChunk* chunk;
    };
    std::map<uint32_t, Item> textures, materials, meshes, geoms, skeletons;   // skeletons: by the skeleton's own name
    std::vector<Item> clips, maps;
    struct Placed {
        Item item;
        uint32_t def, flags;
        std::string name;
    };
    std::vector<Placed> instances;   // the top-level GINS (a geometry's template instance: entities clone it)                                           // HKAF / HKMF with their source paths
    std::vector<std::string> clipPaths, mapPaths;
    std::set<uint32_t> clipNames;
    void read(const hp::Cooked& c, bool skeletonNames) {
        const hp::Bytes& d = c.raw;
        for (const auto& [prof, it] : c.items()) {
            const std::string_view t = it->name();
            if (t == "TEXR") {
                if (const hp::CookedChunk* h = child(it, "TXRH")) {
                    const auto p = h->inlinePayload(d);
                    hp::LeIn r(p.data(), p.size());
                    textures[hp::TextureHeader::read(r).nameHash] = {prof, it};
                }
            } else if (t == "MATL") {
                if (const hp::CookedChunk* h = child(it, "MTLH"))
                    if (auto m = hp::MaterialHeader::parse(h->inlinePayload(d))) materials[m->nameHash] = {prof, it};
            } else if (t == "MESH") {
                if (const hp::CookedChunk* h = child(it, "MSHH")) {
                    const auto p = h->inlinePayload(d);
                    meshes[hp::MeshItemHeader::parse(p.data(), p.size()).hash] = {prof, it};
                }
            } else if (t == "GINS") {
                if (!it->children.empty()) {
                    const hp::Record r = hp::readHeaderRecord(d, it->children[0]);
                    instances.push_back({{prof, it}, r.u("defHash"), r.u("flags"), r.str("name")});
                }
            } else if (t == "GEOB") {
                if (const hp::CookedChunk* h = child(it, "GEOH")) geoms[hp::readHeaderRecord(d, *h).u("nameHash")] = {prof, it};
            } else if ((t == "HKSF" || t == "HKAF" || t == "HKMF") && it->children.size() == 2) {
                const hp::CookedChunk& h = it->children[0];
                const hp::CookedChunk& data = it->children[1];
                const auto hp_ = h.inlinePayload(d);
                auto fixed = [&](size_t at) {
                    if (hp_.size() <= at) return std::string();
                    const char* s = reinterpret_cast<const char*>(hp_.data() + at);
                    return std::string(s, strnlen(s, std::min<size_t>(64, hp_.size() - at)));
                };
                if (t == "HKAF") {
                    clips.push_back({prof, it}), clipPaths.push_back(lower(fixed(65)));
                    clipNames.insert(ape::HashName(fixed(1)));
                } else if (t == "HKMF") {
                    maps.push_back({prof, it}), mapPaths.push_back(lower(hp::Cooked::headerPath(d, h)));
                } else if (skeletonNames && !data.external) {
                    const auto p = data.inlinePayload(d);
                    if (auto sk = hp::hkn::readSkeleton(p.data(), p.size())) skeletons[ape::HashName(sk->name)] = {prof, it};
                } else {
                    skeletons[ape::HashName(fixed(1))] = {prof, it};
                }
            }
        }
    }
};

// the level's PROF by its PRFN name
hp::CookedChunk* profile(hp::Cooked& c, const std::string& name) {
    for (auto& prof : c.roots[0].children)
        if (prof.name() == "PROF")
            for (const auto& it : prof.children)
                if (it.name() == "PRFN" && hp::Cooked::headerPath(c.raw, it) == name) return &prof;
    return nullptr;
}

void put32(hp::Bytes& out, size_t at, uint32_t v) {
    for (int k = 0; k < 4; ++k) out[at + size_t(k)] = uint8_t(v >> (8 * k));
}

// copies chunks of another cooked level into this one's raw bytes
struct Copier {
    hp::Cooked& dst;
    const hp::Cooked& src;
    std::vector<uint32_t>* foreignNodes;   // copied external leaves -> their node in the other level's tree (null: the
                                           // leaf keeps its node: a bundle read through the other level's own fetch)
    uint32_t nodeBase;
    hp::CookedChunk copy(const hp::CookedChunk& c) {
        hp::Bytes& out = dst.raw;
        hp::CookedChunk ch;
        std::memcpy(ch.tag, c.tag, 4);
        ch.codec = c.codec, ch.external = c.external, ch.container = c.container;
        if (!c.container) out.insert(out.end(), (16 - (out.size() + 8) % 16) % 16, 0);   // (payloads 16-aligned)
        ch.offset = uint32_t(out.size());
        out.insert(out.end(), c.tag, c.tag + 4);
        out.resize(out.size() + 4);
        if (c.external) {
            ch.size = c.size;   // (4 + the stored size; raw holds no payload: fetched while agl uploads it)
            if (foreignNodes) {
                ch.node = nodeBase + uint32_t(foreignNodes->size());
                foreignNodes->push_back(c.node);
            } else {
                ch.node = c.node;
            }
            put32(out, ch.offset + 4, 4);
            return ch;
        }
        if (c.container) {
            for (const auto& k : c.children) ch.children.push_back(copy(k));
        } else {
            const auto p = c.inlinePayload(src.raw);
            out.insert(out.end(), p.begin(), p.end());
        }
        ch.size = uint32_t(out.size() - ch.offset - 4);
        put32(out, ch.offset + 4, ch.size);
        return ch;
    }
};

// the registry levels in order (name, path)
std::vector<std::pair<std::string, std::string>> registryLevels(const Assets& assets) {
    std::vector<std::pair<std::string, std::string>> out;
    const auto doc = readXmb(assets, "Scripts/Sly4Levels.xmb");
    for (ape::XmbNode r = doc.Root(0); r; r = r.NextSibling())
        for (ape::XmbNode ls = r.FirstChild("levels"); ls; ls = ls.NextSibling("levels"))
            for (ape::XmbNode l = ls.FirstChild("Level"); l; l = l.NextSibling("Level"))
                out.emplace_back(attr(l, "Name"), attr(l, "path"));
    return out;
}

// where an actor was found (for the run)
std::map<std::string, std::string> g_source;

// the levels to look in, the likeliest first: the levels of the jobs played as the actor (or with it), then the
// worlds' hubs, then every level
std::vector<std::string> candidates(const Assets& assets, const std::string& actor) {
    std::vector<std::string> out;
    auto add = [&](const std::string& p) {
        if (!p.empty() && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    };
    if (const auto it = g_source.find(actor); it != g_source.end()) add(it->second);
    const auto levels = registryLevels(assets);
    auto pathOf = [&](const std::string& name) {
        for (const auto& [n, p] : levels)
            if (ape::HashName(n) == ape::HashName(name)) return p;
        return std::string();
    };
    // (Rioichi_NoHood_PC -> Rioichi; Murray / Madame Murray; CarmelitaFox)
    const std::string base = actor.substr(0, actor.find('_'));
    if (progress::Ready()) {
        const progress::Catalog& data = progress::Data();
        for (int pass = 0; pass < 2; ++pass)
            for (const progress::JobInfo& j : data.jobs) {
                bool match = ape::HashName(j.character) == ape::HashName(actor) || ape::HashName(j.character) == ape::HashName(base);
                if (pass == 1)
                    for (const std::string& n : j.playable) match = match || ape::HashName(n) == ape::HashName(base);
                if (match) add(pathOf(j.level));
            }
    }
    for (const auto& [n, p] : levels) {
        const std::string leaf = p.substr(p.rfind('/') + 1);
        if (leaf == "Village" || leaf == "Town" || leaf == "Streets") add(p);
    }
    for (const auto& [n, p] : levels)
        if (!p.starts_with("Dev/") && !p.starts_with("UI/") && !p.starts_with("MiniGames/")) add(p);
    return out;
}

}  // namespace

// ---------------------------------------------------------------- the actors' bundles
// One actor's data taken out of the level that has it, once per run: every chunk AddActors may copy, by kind and key
// (a level that has one keeps its own: the same choices as copying straight from the other level), the documents and
// the sound bank, the streamed groups. The bundle's raw holds the chunks' inline bytes only; an external leaf (texture
// and mesh payloads) keeps its node in the other level's install tree and is read from the packs while agl uploads it,
// as before. Building one reads the other level (its tree, every resource, its Havok leaves converted: the slow part
// of an actor's first load); every later level copies from the bundle.
namespace {

enum class Kind : uint8_t { Geom, Mesh, Instance, Material, Texture, Skeleton, Map, Clip };

struct BundleItem {
    Kind kind;
    uint32_t key = 0;             // the geometry / mesh / material / texture / skeleton name hash, the instance's
                                  // geometry, the clip's name hash (Map: unused)
    std::vector<uint32_t> from;   // Mesh: the geometries naming it; Material: the meshes naming it; Texture: the
                                  // materials naming it
    bool byName = false;          // Material: the documents name it (copied whatever the meshes)
    std::string profile;
    hp::CookedChunk chunk;        // in the bundle's raw
};

struct Bundle {
    std::string actor, from;
    std::shared_ptr<hp::Cooked> cooked;   // raw: the items' bytes; resources: the documents, the sound bank; fetch: the
                                          // other level's tree
    std::vector<BundleItem> items;
    // the names the documents give (what a copy takes is what the documents new to the level name, as the direct copy
    // did): per resource (parallel to cooked->resources; kind 0 the actor folder's, 1 a HUD folder's, 2 the bank), the
    // definition's own (when no folder document is new), the template instances' child instances' definitions (in the
    // other level's order: (an instance's definition, its child instances' definitions))
    struct ResNames {
        int kind = 2;
        std::vector<uint32_t> names;
        std::vector<std::string> groups;
    };
    std::vector<ResNames> resNames;
    std::vector<uint32_t> defNames;
    std::vector<std::string> defGroups;
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> subs;
    size_t externalBytes = 0;   // the external leaves' stored payloads (read from the packs per load)
    double readMs = 0;          // (developers) the other level's read when it was built
    size_t bytes() const {
        size_t n = cooked->raw.capacity();
        for (const hp::CookedResource& r : cooked->resources) n += r.data.capacity() + r.path.size() + r.group.size();
        for (const BundleItem& i : items) n += sizeof(BundleItem) + i.from.capacity() * 4 + i.profile.size();
        for (const ResNames& r : resNames) n += sizeof(ResNames) + r.names.capacity() * 4;
        for (const auto& [d, kids] : subs) n += sizeof(d) + kids.capacity() * 4;
        return n;
    }
};

struct BundleCache {
    std::mutex lock;
    std::map<std::string, std::shared_ptr<const Bundle>> bundles;   // (null: no level defines the actor)
};
BundleCache& cache() {
    static BundleCache c;
    return c;
}

// the last level read for a bundle, kept while one AddActors builds its bundles (Sly's costumes and Rioichi all come
// from Japan Village: read once)
struct Source {
    std::string path;
    std::shared_ptr<hp::Cooked> cooked;
    std::shared_ptr<std::vector<EntityDoc>> docs;
};

std::shared_ptr<const Bundle> buildBundle(const Assets& assets, const std::string& actor, Source& last, std::string* why) {
    const auto t0 = std::chrono::steady_clock::now();
    std::shared_ptr<hp::Cooked> src;
    std::shared_ptr<std::vector<EntityDoc>> docsOf;
    std::string folder;   // "scripts\actors\rioichi\"
    ape::XmbNode def;
    auto b = std::make_shared<Bundle>();
    b->actor = actor;
    // (the definitions of every level read so far: a level known not to define the actor is not read again)
    static std::map<std::string, std::set<uint32_t>> defines;
    for (const std::string& path : candidates(assets, actor)) {
        if (const auto it = defines.find(path); it != defines.end() && !it->second.count(ape::HashName(actor))) continue;
        if (last.path != path) {
            last = {};
            try {
                last.cooked = std::make_shared<hp::Cooked>(std::move(readLevel(assets, path).cooked));
            } catch (const std::exception&) {
                continue;
            }
            last.docs = std::make_shared<std::vector<EntityDoc>>(entityDocs(*last.cooked));
            last.path = path;
            std::set<uint32_t>& names = defines[path];
            static const uint32_t kDefs = ape::HashName("Defs");
            for (const EntityDoc& d : *last.docs)
                if (const ape::XmbNode ents = d.doc->FindRoot("ENTITIES"))
                    for (ape::XmbNode ds = ents.FirstChild(kDefs); ds; ds = ds.NextSibling(kDefs))
                        for (ape::XmbNode n = ds.FirstChild(); n; n = n.NextSibling())
                            if (const char* nm = n.GetString(ape::HashName("Name"))) names.insert(ape::HashName(nm));
        }
        for (EntityDoc& d : *last.docs)
            if (ape::XmbNode n = findDef(*d.doc, actor)) {
                const std::string p = lower(d.res->path);
                folder = p.substr(0, p.rfind('\\') + 1);
                def = n;
                break;
            }
        if (folder.empty()) continue;
        src = last.cooked, docsOf = last.docs, b->from = path;
        break;
    }
    if (!src) {
        *why = "no level defines it";
        return nullptr;
    }
    const std::vector<EntityDoc>& srcDocs = *docsOf;
    b->readMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    b->cooked = std::make_shared<hp::Cooked>();
    hp::Cooked& out = *b->cooked;
    out.fetch = src->fetch;   // (the bundle's external leaves keep their node in the other level's tree)
    Items theirs;
    theirs.read(*src, true);
    // the documents of the actor's folder (Scripts\Actors\Rioichi\*) and its sound bank
    std::set<uint32_t> names;
    std::set<std::string> paths;
    const std::string bank = lower(attr(def, "SoundBank"));
    for (const hp::CookedResource& r : src->resources) {
        const std::string p = lower(r.path);
        const bool mineFolder = p.starts_with(folder) && (r.group == "ENTF" || r.group == "ACLF" || r.group == "DIRF");
        const bool isBank = r.group == "SBKF" && !bank.empty() && p.ends_with("\\" + bank + ".sbnk");
        if (!mineFolder && !isBank) continue;
        if (!paths.insert(lower(r.group + ":" + r.path)).second) continue;
        out.resources.push_back(r);
        Bundle::ResNames rn;
        rn.kind = mineFolder ? 0 : 2;
        if (r.group == "ENTF")
            for (const EntityDoc& d : srcDocs)
                if (d.res == &r) {
                    std::set<uint32_t> own;
                    collectNames(d.doc->Root(0), own, &rn.groups);
                    rn.names.assign(own.begin(), own.end());
                    names.insert(own.begin(), own.end());
                }
        b->resNames.push_back(std::move(rn));
    }
    {   // (a definition outside an actor folder: its own document's names)
        std::set<uint32_t> own;
        collectNames(def, own, &b->defGroups);
        b->defNames.assign(own.begin(), own.end());
        names.insert(own.begin(), own.end());
    }
    std::vector<std::string> hudClips;   // the HUDs' clip prefixes: their Intro / OnUpdate / Idle / Outro clips go too
    // the actor's own HUDs (Scripts\Levels\UI\Meters\<Actor>\: the health meter named after the definition, else
    // its Type; the collect HUD its h_f14803cd names, Scripts\Levels\UI\Collects\<Actor>\): every document of the
    // folder that holds one, so the job shows the actor's meter, not the level's Sly one
    {
        std::set<uint32_t> huds = {ape::HashName(actor)};
        for (const char* a : {"Type", "h_f14803cd"})
            if (const std::string v = attr(def, a); !v.empty()) huds.insert(ape::HashName(v));
        std::set<std::string> hudFolders;   // (the documents: their whole folder for a HUD, the one document for a marker)
        const std::string markerType = attr(def, "h_c9796122");
        for (const EntityDoc& d : srcDocs) {
            const std::string p = lower(d.res->path);
            const ape::XmbNode ents = d.doc->FindRoot("ENTITIES");
            bool mine = false;
            for (ape::XmbNode h = ents ? ents.FirstChild("hud") : ape::XmbNode(); h && !mine; h = h.NextSibling("hud"))
                for (ape::XmbNode e = h.FirstChild(); e && !mine; e = e.NextSibling())
                    if (const char* n = e.GetString(ape::HashName("Name")); n && huds.count(ape::HashName(n))) {
                        mine = true;
                        hudClips.push_back(ape::Hud_ClipPrefix(e));   // (its clips: RioichiHealthMeter_Intro ...)
                    }
            if (mine) hudFolders.insert(p.substr(0, p.rfind('\\') + 1));
            // (and the document of the actor's Marker: its type is the definition's h_c9796122; the ticker's colour,
            // LevelSession::CharacterColour)
            bool marker = false;
            if (!markerType.empty() && ents)
                for (ape::XmbNode ds = ents.FirstChild("Defs"); ds && !marker; ds = ds.NextSibling("Defs"))
                    for (ape::XmbNode m = ds.FirstChild("Marker"); m && !marker; m = m.NextSibling("Marker"))
                        if (const char* t = m.GetString(0xc9796122u)) marker = ape::HashName(t) == ape::HashName(markerType);
            if (marker) hudFolders.insert(p);
        }
        for (const hp::CookedResource& r : src->resources) {
            const std::string p = lower(r.path);
            if (r.group != "ENTF" && r.group != "ACLF" && r.group != "DIRF") continue;
            if (!hudFolders.count(p.substr(0, p.rfind('\\') + 1)) && !hudFolders.count(p)) continue;
            if (!paths.insert(lower(r.group + ":" + r.path)).second) continue;
            out.resources.push_back(r);
            Bundle::ResNames rn;
            rn.kind = 1;
            if (r.group == "ENTF")
                for (const EntityDoc& d : srcDocs)
                    if (d.res == &r) {
                        std::set<uint32_t> own;
                        collectNames(d.doc->Root(0), own, nullptr);
                        rn.names.assign(own.begin(), own.end());
                        names.insert(own.begin(), own.end());
                    }
            b->resNames.push_back(std::move(rn));
        }
    }
    // (a template instance's child instances use geometries of their own: the HUD meter's handle, icon, eyes, bars)
    {
        std::vector<uint32_t>* kids = nullptr;
        std::function<void(const hp::CookedChunk&)> sub = [&](const hp::CookedChunk& gins) {
            for (const auto& k : gins.children)
                if (k.name() == "GINS" && !k.children.empty()) {
                    const uint32_t d = hp::readHeaderRecord(src->raw, k.children[0]).u("defHash");
                    names.insert(d), kids->push_back(d);
                    sub(k);
                }
        };
        for (const Items::Placed& p : theirs.instances)
            if (names.count(p.def) && (p.flags & 0x400) && !(p.flags & 0x01)) {
                b->subs.emplace_back(p.def, std::vector<uint32_t>{});
                kids = &b->subs.back().second;
                sub(*p.item.chunk);
            }
    }
    Copier copier{out, *src, nullptr, 0};
    auto item = [&](Kind kind, uint32_t key, const Items::Item& it) -> BundleItem& {
        b->items.push_back({kind, key, {}, false, it.profile, copier.copy(*it.chunk)});
        return b->items.back();
    };
    // the geometries they name and their meshes (a mesh once, after the first geometry naming it)
    std::map<uint32_t, size_t> meshAt, materialAt, textureAt;
    std::map<uint32_t, std::vector<uint32_t>> materialFrom;   // material -> the meshes naming it
    std::set<uint32_t> geoms;
    for (uint32_t h : names) {
        const auto g = theirs.geoms.find(h);
        if (g == theirs.geoms.end()) continue;
        item(Kind::Geom, h, g->second);
        geoms.insert(h);
        for (const auto& k : g->second.chunk->children) {
            if (k.name() != "GLOD") continue;
            const uint32_t mh = hp::readHeaderRecord(src->raw, k).u("meshHash");
            const auto m = theirs.meshes.find(mh);
            if (m == theirs.meshes.end()) continue;
            if (const auto at = meshAt.find(mh); at != meshAt.end()) {
                b->items[at->second].from.push_back(h);
                continue;
            }
            meshAt[mh] = b->items.size();
            item(Kind::Mesh, mh, m->second).from.push_back(h);
            for (const auto& s : m->second.chunk->children)
                if (s.name() == "SMSH")
                    if (const hp::CookedChunk* mhdr = child(&s, "MHDR")) {
                        const auto p = mhdr->inlinePayload(src->raw);
                        if (auto hdr = hp::MeshHeader::parse(p.data(), p.size())) materialFrom[hdr->materialHash].push_back(mh);
                    }
        }
    }
    // the geometries' template instances (entity-owned, parked: hidden until an entity clones one; agl builds a model
    // only for a geometry some instance uses): the first of each
    {
        std::set<uint32_t> placed;
        for (const Items::Placed& p : theirs.instances) {
            if (!geoms.count(p.def) || placed.count(p.def)) continue;
            if (!(p.flags & 0x400) || (p.flags & 0x01)) continue;   // (never a placed piece of the other level)
            placed.insert(p.def);
            item(Kind::Instance, p.def, p.item);
        }
    }
    // the materials (the meshes'; the eyes' and the like are named by the documents too) and their textures: the
    // header's maps and any shader parameter or UV animation word naming one
    std::set<uint32_t> materials;
    for (const auto& [h, from] : materialFrom) materials.insert(h);
    for (uint32_t h : names)
        if (theirs.materials.count(h)) materials.insert(h);
    std::map<uint32_t, std::vector<uint32_t>> textureFrom;   // texture -> the materials naming it
    for (uint32_t h : materials) {
        const auto m = theirs.materials.find(h);
        if (m == theirs.materials.end()) continue;
        BundleItem& it = item(Kind::Material, h, m->second);
        if (const auto f = materialFrom.find(h); f != materialFrom.end()) it.from = f->second;
        it.byName = names.count(h) > 0;
        for (const auto& k : m->second.chunk->children) {
            const auto p = k.inlinePayload(src->raw);
            for (size_t o = 0; o + 4 <= p.size(); ++o) {
                uint32_t w;
                std::memcpy(&w, p.data() + o, 4);
                if (theirs.textures.count(w)) {
                    auto& v = textureFrom[w];
                    if (std::find(v.begin(), v.end(), h) == v.end()) v.push_back(h);
                }
            }
        }
    }
    for (const auto& [h, from] : textureFrom) {
        const auto t = theirs.textures.find(h);
        if (t == theirs.textures.end()) continue;
        item(Kind::Texture, h, t->second).from = from;
    }
    for (uint32_t h : names)
        if (const auto s = theirs.skeletons.find(h); s != theirs.skeletons.end()) item(Kind::Skeleton, h, s->second);
    const std::string sub = folder.substr(std::string("scripts\\").size());   // "actors\rioichi\"
    for (size_t i = 0; i < theirs.maps.size(); ++i)
        if (theirs.mapPaths[i].starts_with(sub)) item(Kind::Map, 0, theirs.maps[i]);
    auto clipName = [&](const Items::Item& c) {
        const hp::CookedChunk& h = c.chunk->children[0];
        const auto p = h.inlinePayload(src->raw);
        if (p.size() < 2) return std::string();
        return std::string(reinterpret_cast<const char*>(p.data() + 1), strnlen(reinterpret_cast<const char*>(p.data() + 1), std::min<size_t>(64, p.size() - 1)));
    };
    std::set<uint32_t> clips;
    for (size_t i = 0; i < theirs.clips.size(); ++i) {
        if (!theirs.clipPaths[i].starts_with(sub)) continue;
        const std::string name = clipName(theirs.clips[i]);
        if (name.empty() || !clips.insert(ape::HashName(name)).second) continue;
        item(Kind::Clip, ape::HashName(name), theirs.clips[i]);
    }
    // the HUDs' clips (hud3d plays "<prefix>_Intro" / _IntroA / _OnUpdate / _Idle / _Outro; the skeleton comes with
    // the clip: RioichiHealthMeter_Intro carries RioichiHealthMeter)
    if (!hudClips.empty()) {
        std::set<uint32_t> want;
        for (const std::string& pfx : hudClips)
            for (const char* suffix : {"_Intro", "_IntroA", "_OnUpdate", "_Idle", "_Outro"}) want.insert(ape::HashName(pfx + suffix));
        for (size_t i = 0; i < theirs.clips.size(); ++i) {
            const std::string name = clipName(theirs.clips[i]);
            if (name.empty() || !want.count(ape::HashName(name)) || !clips.insert(ape::HashName(name)).second) continue;
            item(Kind::Clip, ape::HashName(name), theirs.clips[i]);
        }
    }
    std::function<void(const hp::CookedChunk&)> ext = [&](const hp::CookedChunk& c) {
        if (c.external) b->externalBytes += c.size - 4;
        for (const auto& k : c.children) ext(k);
    };
    for (const BundleItem& i : b->items) ext(i.chunk);
    b->cooked->raw.shrink_to_fit();
    return b;
}

// the actor's bundle: the cache's, else built now (and kept)
std::shared_ptr<const Bundle> bundleOf(const Assets& assets, const std::string& actor, Source& last, bool* built, std::string* why) {
    BundleCache& c = cache();
    {
        std::lock_guard<std::mutex> l(c.lock);
        if (const auto it = c.bundles.find(actor); it != c.bundles.end()) {
            *built = false;
            if (!it->second) *why = "no level defines it";
            return it->second;
        }
    }
    *built = true;
    auto b = buildBundle(assets, actor, last, why);
    std::lock_guard<std::mutex> l(c.lock);
    if (b) g_source[actor] = b->from;
    return c.bundles.emplace(actor, b).first->second;
}

}  // namespace

bool Defined(const hp::Cooked& cooked, const std::string& actor) {
    for (const EntityDoc& d : entityDocs(cooked))
        if (findDef(*d.doc, actor)) return true;
    return false;
}

const std::vector<std::string>& Playable(const Assets& assets) {
    static std::vector<std::string> out;
    static std::once_flag once;
    std::call_once(once, [&] {
        try {
            const auto doc = readXmb(assets, "Scripts/Sly4Levels.xmb");
            for (ape::XmbNode r = doc.Root(0); r; r = r.NextSibling())
                for (ape::XmbNode as = r.FirstChild("Actors"); as; as = as.NextSibling("Actors"))
                    for (ape::XmbNode a = as.FirstChild("Actor"); a; a = a.NextSibling("Actor"))
                        if (const std::string n = attr(a, "Name"); !n.empty() && std::find(out.begin(), out.end(), n) == out.end())
                            out.push_back(n);
        } catch (const std::exception&) {
        }
    });
    return out;
}

CacheStats Cached() {
    CacheStats s;
    BundleCache& c = cache();
    std::lock_guard<std::mutex> l(c.lock);
    for (const auto& [a, b] : c.bundles)
        if (b) ++s.actors, s.bytes += b->bytes(), s.externalBytes += b->externalBytes;
    return s;
}

std::vector<Added> AddActors(const Assets& assets, hp::Cooked& cooked, const std::vector<std::string>& wanted,
                             const std::function<void(const std::string&)>& trace, std::vector<std::string>* streamed) {
    std::vector<Added> report;
    if (cooked.roots.empty() || wanted.empty()) return report;
    auto log = [&](const std::string& s) {
        if (trace) trace(s);
    };
    auto here = entityDocs(cooked);
    std::vector<std::string> missing;
    for (const std::string& a : wanted) {
        if (a.empty() || std::find(missing.begin(), missing.end(), a) != missing.end()) continue;
        bool found = false;
        for (const EntityDoc& d : here) found = found || bool(findDef(*d.doc, a));
        if (!found) missing.push_back(a);
    }
    Items mine;
    mine.read(cooked, true);
    // an actor the level defines whose meter HUD cannot play here (its prefab's skeleton clips,
    // Levels\UI\Meters\Animation\CarmelitaHealthMeter_Intro, are only in levels where the actor is played): its HUD
    // documents, skeleton and clips are copied like a missing actor's (the rest is here already and skipped)
    for (const std::string& a : wanted) {
        if (a.empty() || std::find(missing.begin(), missing.end(), a) != missing.end()) continue;
        std::string prefab;
        for (const EntityDoc& d : here) {
            const ape::XmbNode ents = d.doc->FindRoot("ENTITIES");
            for (ape::XmbNode h = ents ? ents.FirstChild("hud") : ape::XmbNode(); h && prefab.empty(); h = h.NextSibling("hud"))
                for (ape::XmbNode e = h.FirstChild(); e && prefab.empty(); e = e.NextSibling())
                    if (e.NameHash() == 0xd22f2156u)
                        if (const char* n = e.GetString(ape::HashName("Name")); n && ape::HashName(n) == ape::HashName(a))
                            prefab = ape::Hud_ClipPrefix(e);   // (hud3d's clips: "<prefix>_Intro")
        }
        if (prefab.empty()) continue;
        if (!mine.clipNames.count(ape::HashName(prefab + "_Intro"))) missing.push_back(a);
    }
    if (missing.empty()) return report;
    std::set<std::string> havePaths;
    for (const hp::CookedResource& r : cooked.resources) havePaths.insert(lower(r.group + ":" + r.path));
    // (the copied external leaves: one table for this level; the level's own fetch for the rest)
    auto foreign = std::make_shared<std::vector<std::pair<std::shared_ptr<hp::Cooked>, uint32_t>>>();
    std::vector<std::string> streamGroups;
    static const bool timeTrace = std::getenv("SLY4_MEM_TRACE") != nullptr;
    // (the bundles not built yet: built first, grouped by the level they likely come from, each level read once; the
    // last one is let go after the builds)
    std::set<std::string> builtNow;
    {
        std::vector<std::pair<std::string, std::string>> todo;   // (likely level, actor)
        {
            BundleCache& c = cache();
            std::lock_guard<std::mutex> l(c.lock);
            for (const std::string& a : missing)
                if (!c.bundles.count(a)) todo.emplace_back(std::string(), a);
        }
        for (auto& [path, a] : todo) {
            const std::vector<std::string> cand = candidates(assets, a);
            if (!cand.empty()) path = cand.front();
        }
        std::stable_sort(todo.begin(), todo.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        Source last;
        for (const auto& [path, a] : todo) {
            bool built = false;
            std::string why;
            bundleOf(assets, a, last, &built, &why);
            if (built) builtNow.insert(a);
        }
    }
    Source last;

    for (const std::string& actor : missing) {
        const auto t0 = std::chrono::steady_clock::now();
        Added add;
        add.actor = actor;
        bool built = false;
        std::string why;
        const std::shared_ptr<const Bundle> b = bundleOf(assets, actor, last, &built, &why);
        built = built || builtNow.count(actor) > 0;
        if (!b) {
            log("actors: " + actor + ": " + why);
            report.push_back(add);
            continue;
        }
        add.from = b->from;
        // the documents new to the level and the names they give (the folder's and the bank, else the definition's own;
        // then the HUDs'; then the template instances' child instances)
        std::set<uint32_t> names;
        auto groups = [&streamGroups](const std::vector<std::string>& gs) {
            for (const std::string& g : gs)
                if (std::find(streamGroups.begin(), streamGroups.end(), g) == streamGroups.end()) streamGroups.push_back(g);
        };
        for (int pass = 0; pass < 2; ++pass) {
            for (size_t i = 0; i < b->cooked->resources.size(); ++i) {
                const hp::CookedResource& r = b->cooked->resources[i];
                const Bundle::ResNames& rn = b->resNames[i];
                if ((rn.kind == 1) != (pass == 1)) continue;
                if (!havePaths.insert(lower(r.group + ":" + r.path)).second) continue;
                cooked.resources.push_back(r);
                ++add.docs;
                names.insert(rn.names.begin(), rn.names.end());
                if (pass == 0) groups(rn.groups);
            }
            if (pass == 0 && names.empty()) names.insert(b->defNames.begin(), b->defNames.end()), groups(b->defGroups);
        }
        for (const auto& [d, kids] : b->subs)
            if (names.count(d)) names.insert(kids.begin(), kids.end());
        std::vector<uint32_t> nodes;
        Copier copier{cooked, *b->cooked, &nodes, kForeignNode + uint32_t(foreign->size())};
        auto place = [&](const BundleItem& it) {
            hp::CookedChunk* prof = profile(cooked, it.profile);
            if (!prof) return false;
            prof->children.push_back(copier.copy(it.chunk));
            return true;
        };
        auto any = [](const std::vector<uint32_t>& from, const std::set<uint32_t>& placed) {
            return std::any_of(from.begin(), from.end(), [&](uint32_t h) { return placed.count(h) > 0; });
        };
        // (the geometries first, then the rest in the original's order: meshes, instances, materials, textures,
        // skeletons, maps, clips; a level that has an item keeps its own, and an item goes only with what named it)
        std::set<uint32_t> geoms, meshes, materials, instances;
        for (const Items::Placed& p : mine.instances) instances.insert(p.def);
        static const bool pieceTrace = std::getenv("SLY4_ACTORS_TRACE") != nullptr;
        for (const BundleItem& it : b->items)
            if (it.kind == Kind::Geom && names.count(it.key) && !mine.geoms.count(it.key) && place(it)) {
                mine.geoms[it.key] = {it.profile, &it.chunk}, geoms.insert(it.key), ++add.geoms;
                if (pieceTrace) log("actors:   geometry " + hp::readHeaderRecord(b->cooked->raw, *child(&it.chunk, "GEOH")).str("name") + " in " + it.profile);
            }
        for (const BundleItem& it : b->items) {
            switch (it.kind) {
            case Kind::Geom:
                break;
            case Kind::Mesh:
                if (!any(it.from, geoms) || mine.meshes.count(it.key) || !place(it)) break;
                mine.meshes[it.key] = {it.profile, &it.chunk}, meshes.insert(it.key), ++add.meshes;
                break;
            case Kind::Instance:
                if (!mine.geoms.count(it.key) || instances.count(it.key) || !place(it)) break;
                instances.insert(it.key);
                if (pieceTrace) {
                    const hp::Record r = hp::readHeaderRecord(b->cooked->raw, it.chunk.children[0]);
                    log("actors:   instance " + r.str("name") + " flags " + std::to_string(r.u("flags")));
                }
                break;
            case Kind::Material:
                if (!((it.byName && names.count(it.key)) || any(it.from, meshes)) || mine.materials.count(it.key) || !place(it)) break;
                mine.materials[it.key] = {it.profile, &it.chunk}, materials.insert(it.key), ++add.materials;
                break;
            case Kind::Texture:
                if (!any(it.from, materials) || mine.textures.count(it.key) || !place(it)) break;
                mine.textures[it.key] = {it.profile, &it.chunk}, ++add.textures;
                break;
            case Kind::Skeleton:
                if (!names.count(it.key) || mine.skeletons.count(it.key) || !place(it)) break;
                mine.skeletons[it.key] = {it.profile, &it.chunk}, ++add.skeletons;
                if (pieceTrace) log("actors:   skeleton " + hp::Cooked::headerPath(b->cooked->raw, it.chunk.children[0]));
                break;
            case Kind::Map:
                place(it);
                break;
            case Kind::Clip:
                if (!mine.clipNames.insert(it.key).second) break;
                if (place(it)) ++add.clips;
                break;
            }
        }
        for (uint32_t n : nodes) foreign->push_back({b->cooked, n});
        char line[320];
        std::snprintf(line, sizeof line, "actors: %s from %s: %zu documents, %zu geometries, %zu meshes, %zu materials, "
                      "%zu textures, %zu skeletons, %zu clips", actor.c_str(), add.from.c_str(), add.docs, add.geoms,
                      add.meshes, add.materials, add.textures, add.skeletons, add.clips);
        log(line);
        if (timeTrace) {   // (developers: the copy's time, the bundle's size)
            char t[200];
            std::snprintf(t, sizeof t, "actors: %s copied in %.0f ms (%s; bundle %.1f MB resident, %.1f MB external)", actor.c_str(),
                          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                          built ? ("bundle built, its level read in " + std::to_string(int(b->readMs)) + " ms").c_str() : "from the bundle cache", b->bytes() / 1048576.0,
                          b->externalBytes / 1048576.0);
            log(t);
        }
        report.push_back(add);
    }
    if (!foreign->empty()) {
        auto own = cooked.fetch;
        cooked.fetch = [own, foreign](const hp::CookedChunk& c) -> hp::Bytes {
            if (c.node >= kForeignNode && c.node - kForeignNode < foreign->size()) {
                const auto& [src, node] = (*foreign)[c.node - kForeignNode];
                hp::CookedChunk at = c;
                at.node = node;
                return src->fetch ? src->fetch(at) : hp::Bytes();
            }
            return own ? own(c) : hp::Bytes();
        };
    }
    // the definitions' streamed clips (<AsyncFileGroup Name="Rioichi_Animation"/>)
    for (const std::string& g : streamGroups) {
        if (!g.ends_with("_Animation")) continue;
        const std::string member = "Streaming/" + g + ".ftd";
        if (!assets.contains(member)) continue;
        const StreamedAnims s = addStreamedAnimations(cooked, readMember(assets, member, 64u << 20));
        log("actors: streamed " + g + ": " + std::to_string(s.added) + " clips added");
        if (streamed) streamed->push_back(g);
    }
    // (the installed scene table numbers the level's own chunks: the level is read by the chunk walk)
    cooked.sceneTable.clear();
    return report;
}

}  // namespace cane::sly4::actors
