// The map editor's prefabs (notes/EDITOR_PLAN.md round 5, item 4): several objects saved as one reusable piece and
// placed in any level. A prefab is a JSON file (format "safehouse-prefab"): each member's top-level record as stored
// in the level (its bytes, hex), where its records' oids are (the top one and the nested ones), where the oids of
// other members are named inside it (oid options and list options: links, paths, targets, a guard's patrol), where
// its matrix is, and the script modules its records use (their text from the group's scripts). Placing one gives every
// member and nested record a new oid of the level, points the references at the new oids, moves the members by one
// offset to the view's point, carries the scripts into the level group's scripts (renumbered, the oids in them
// replaced) and appends the records to the level group (one undo step). Prefabs live in the project's prefabs/
// folder (shared with the mod) and the user's library (Editor/Prefabs/<game>/), with a picture; the Assets tab lists
// them (this project's, the library's, the installed packages'). Sly 2 and Sly 3 (the record format is the games').

#include "editor_prefab_validation.h"
#include <regex>
#include <functional>

namespace edimpl
{

namespace
{
std::string HexOf(const uint8_t *pb, std::size_t cb)
{
    static const char *s_h = "0123456789abcdef";
    std::string s(cb * 2, '0');
    for (std::size_t i = 0; i < cb; ++i)
    {
        s[2 * i] = s_h[pb[i] >> 4];
        s[2 * i + 1] = s_h[pb[i] & 15];
    }
    return s;
}
std::string SafeFileName(const std::string &name)
{
    std::string s;
    for (char c : name)
        s += (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') ? c : '_';
    while (!s.empty() && s.back() == ' ')
        s.pop_back();
    return s.empty() ? std::string("prefab") : s;
}
} // namespace

std::string CEditor::PrefabLibraryDir() const
{
    return ce::utf8(cane::userDirectory() / "Editor" / "Prefabs" / EDGAME_NAME);
}

// An SDK project can carry a stock script with a member, but cannot supply new
// executable source via an imported prefab. Resolve the original from the
// installation by identity, never from a path in the template.
static bool StockPrefabScripts(const ce::prefab::Template &item, const ce::Installation &inst,
                               const std::function<bool(const std::string &, int, std::string &)> &module)
{
    if (std::none_of(item.members.begin(), item.members.end(), [](const auto &m) { return !m.scripts.empty(); })) return true;
    const ce::WorldEntry *source = nullptr;
    for (const auto &world : inst.worlds)
        if (world.name == item.source && world.indexBase.empty())
        {
            if (source) return false;
            source = &world;
        }
    ce::WorldIndex index;
    std::string error;
    if (!source || !index.load(inst, *source, error)) return false;
    std::map<std::string, ce::prefab::Bytes> cache;
    auto read = [&](const std::string &part) -> const ce::prefab::Bytes & {
        auto [it, fresh] = cache.try_emplace(part);
        if (fresh && !ce::readFile(inst.dir / ce::pathOf(part), it->second))
            throw std::invalid_argument("Cannot read the installed prefab script source.");
        return it->second;
    };
    for (const auto &m : item.members)
    {
        if (m.scripts.empty()) continue;
        const ce::GroupInfo *origin = nullptr;
        const ce::ObjRecord *record = nullptr;
        for (const auto &g : index.groups)
            for (const auto &r : g.objects)
                if (r.oid == m.oid && r.cid == m.cid)
                {
                    if (origin) return false;
                    origin = &g;
                    record = &r;
                }
        if (!origin || origin->scriptsPart.empty() || origin->objectsPart.empty()) return false;
        const auto &stock = read(origin->objectsPart);
        if (record->ib > stock.size() || record->cb > stock.size() - record->ib) return false;
        const auto &bytes = read(origin->scriptsPart);
        const std::string scripts(bytes.begin(), bytes.end());
        for (const auto &[at, binding] : m.scripts)
        {
            std::string inner;
            if (size_t(at) + 2 > record->cb || ce::prefab::get<int16_t>(stock, record->ib + at) != binding.first ||
                ce::prefab::get<int32_t>(stock, record->ib + at - 4) != m.records.at(at - 4) ||
                !module(scripts, binding.first, inner) || inner != binding.second)
                return false;
        }
    }
    return true;
}

// the selection as a prefab: written to the project's prefabs/ and the library (path: the project's file)
bool CEditor::FSavePrefab(const std::string &name, std::string &path, std::string &error)
{
#if EDFEAT_STRUCT
    try
    {
        const std::vector<PLACE> apl = PlacesOfSelection();
        if (apl.empty() && !m_asel.empty())
        {
            error = T("Select only objects with stored placements.");
            return false;
        }
        if (apl.empty() || apl.size() > ce::prefab::MaxMembers)
        {
            error = T("A prefab needs 1 to 2048 stored objects.");
            return false;
        }
        // the members: the top-level records (a proxy's for an instance)
        struct MEM
        {
            int iobj;
            std::size_t ibMat;
            std::string rel;
            std::size_t ib, cb;
        };
        std::vector<MEM> amem;
        std::set<int> setIobj;
        std::set<const LO *> setRoot;
        for (const PLACE &pl : apl)
        {
            // A child's local matrix cannot relocate its entire record. A
            // selected parent already covers all of its nested children.
            const int iobj = pl.iobjrec;
            if (iobj < 0 || size_t(iobj) >= m_rec.aobj.size() || m_rec.aobj[iobj].depth != 0 || !pl.ibMat)
            {
                error = T("Select only objects with stored placements.");
                return false;
            }
            if ((!pl.fProxy && PloTopLevel(pl.ploLive) != pl.ploLive) || !setIobj.insert(iobj).second)
            {
                error = T("Select the top-level objects instead of their children.");
                return false;
            }
            setRoot.insert(pl.ploLive);
            MEM m{iobj, pl.ibMat, {}, 0, 0};
            if (!FRecordRange(iobj, m.rel, m.ib, m.cb))
            {
                error = "Cannot locate a selected prefab member.";
                return false;
            }
            amem.push_back(m);
        }
        // The transform tool skips immovable objects and some load-time
        // attachments. Account for each selected object by its actual root.
        for (LO *selected : m_asel)
        {
            PLACE pl;
            if (FPlace(selected, pl) && pl.fProxy && setIobj.count(pl.iobjrec)) continue;
            if (!setRoot.count(PloTopLevel(selected)))
            {
                error = T("Select only objects with stored placements.");
                return false;
            }
        }
        // every oid the members' records have (top and nested): references to these are rewritten when placed
        std::set<int> setOid;
        for (const MEM &m : amem)
            for (const EDITOBJREC &r : m_rec.aobj)
            {
                std::string rel;
                std::size_t ib = 0;
                if (r.oid > 0 && FLocate(r.ibRecord, 1, rel, ib) && rel == m.rel && ib >= m.ib && ib < m.ib + m.cb)
                    setOid.insert(r.oid);
            }
        glm::vec3 center(0.0f);
        for (const PLACE &pl : apl)
            center += PosWorld(pl.ploLive);
        center /= float(amem.size());
        nlohmann::json j;
        j["format"] = "safehouse-prefab";
        j["version"] = 1;
        j["game"] = EDGAME_NAME;
        j["name"] = name;
        j["from"] = m_index.entry.name;
        j["center"] = {center.x, center.y, center.z};
        nlohmann::json amj = nlohmann::json::array();
        int cRef = 0, cScript = 0;
        size_t recordsSize = 0;
        for (const MEM &m : amem)
        {
            const std::vector<uint8_t> *pab = m_proj.partRef(m.rel);
            if (!pab || m.ib > pab->size() || m.cb > pab->size() - m.ib)
            {
                error = "Missing source record.";
                return false;
            }
            if (m.cb > ce::prefab::MaxFile / 2 - recordsSize)
            {
                error = "Prefab exceeds 16 MiB.";
                return false;
            }
            recordsSize += m.cb;
            const uint8_t *pb = pab->data() + m.ib;
            nlohmann::json mj;
            const EDITOBJREC &rt = m_rec.aobj[std::size_t(m.iobj)];
            mj["oid"] = rt.oid;
            mj["cid"] = rt.cid;
            mj["name"] = rt.plo ? NameOfObject(rt.plo) : std::string(SzClass(rt.cid));
            mj["record"] = HexOf(pb, m.cb);
            // its matrix
            std::string rel;
            std::size_t ib = 0;
            mj["matrix"] =
                m.ibMat && FLocate(m.ibMat, 48, rel, ib) && rel == m.rel && ib >= m.ib && ib + 48 <= m.ib + m.cb ? int(ib - m.ib) : -1;
            // its records' headers (oid at), the script modules they use (n at)
            nlohmann::json ahead = nlohmann::json::array(), ascr = nlohmann::json::array();
            std::string textSrc;
            for (const ce::GroupInfo &g : m_index.groups)
                if (g.objectsPart == m.rel && !g.scriptsPart.empty())
                {
                    std::vector<uint8_t> abs;
                    if (m_proj.readPart(g.scriptsPart, abs)) textSrc = ScriptTextRaw(std::string(abs.begin(), abs.end()));
                }
            std::set<std::size_t> setAt;
            for (const EDITOBJREC &r : m_rec.aobj)
            {
                if (!FLocate(r.ibRecord, 1, rel, ib) || rel != m.rel || ib < m.ib || ib >= m.ib + m.cb || !setAt.insert(ib).second)
                    continue;
                const std::size_t o = ib - m.ib;
                if (m.cb - o < 13)
                {
                    error = "Truncated prefab record.";
                    return false;
                }
                const std::size_t ibOid = o + IbOidOfRecord(pb + o);
                if (ibOid + 10 > m.cb)
                {
                    error = "Invalid prefab record header.";
                    return false;
                }
                ahead.push_back({{"at", ibOid}, {"oid", r.oid}});
                int16_t n;
                std::memcpy(&n, pb + ibOid + 4, 2);
                if (n < 0) continue;
                std::string inner;
                if (!textSrc.empty() && FModuleInner(textSrc, n, inner))
                {
                    ascr.push_back({{"at", ibOid + 4}, {"module", n}, {"text", inner}});
                    ++cScript;
                }
                else
                    ascr.push_back({{"at", ibOid + 4}, {"module", n}}); // (not found: dropped when placed)
            }
            mj["records"] = ahead;
            mj["scripts"] = ascr;
            // the references to members' oids inside it: oid options and list options' 4-byte values
            nlohmann::json aref = nlohmann::json::array();
            for (std::size_t i = 0; i < m_rec.afield.size(); ++i)
            {
                const EDITFIELD &f = m_rec.afield[i];
                if (f.fk == EDITFK_Option)
                {
                    const OPTTYPE t = OptType(f.k);
                    if (t.cb != 4 || t.cf || !(std::string(t.name) == "object id" || FOidOption(f.eopid))) continue;
                    if (!FLocate(f.ib, 4, rel, ib) || rel != m.rel || ib < m.ib || ib + 4 > m.ib + m.cb) continue;
                    int32_t v;
                    std::memcpy(&v, pb + (ib - m.ib), 4);
                    if (setOid.count(v))
                    {
                        aref.push_back({{"at", ib - m.ib}, {"oid", v}});
                        ++cRef;
                    }
                }
                else if (f.fk == EDITFK_OptionArray)
                {
                    std::vector<LISTEL> ael;
                    std::string relL;
                    if (!FListElements(int(i), relL, ael) || relL != m.rel) continue;
                    for (const LISTEL &e : ael)
                    {
                        if (e.cb != 4 || e.fFloat || e.ib < m.ib || e.ib + 4 > m.ib + m.cb) continue;
                        int32_t v;
                        std::memcpy(&v, pb + (e.ib - m.ib), 4);
                        if (setOid.count(v))
                        {
                            aref.push_back({{"at", e.ib - m.ib}, {"oid", v}});
                            ++cRef;
                        }
                    }
                }
            }
            mj["refs"] = aref;
            amj.push_back(mj);
        }
        j["members"] = amj;
        const std::string file = SafeFileName(name) + ".prefab.json";
        const std::string dump = j.dump(1);
        ce::prefab::check(dump.size() <= ce::prefab::MaxFile, "Prefab exceeds 16 MiB.");
        const auto item = ce::prefab::validate(j, EDGAME_NAME);
        if (m_fLibraryRun && !StockPrefabScripts(item, m_inst, [&](const std::string &text, int n, std::string &inner) {
                return FModuleInner(ScriptTextRaw(text), n, inner);
            }))
        {
            error = T("A prefab script does not match the installed game.");
            return false;
        }
        const auto dirProj = m_proj.dir / "prefabs";
        const auto png = SafeFileName(name) + ".png";
        const auto dest = dirProj / file;
        if (m_fLibraryRun)
        {
            ce::fs::create_directories(dirProj);
            ce::prefab::check(ce::fs::canonical(dirProj) == ce::fs::canonical(m_proj.dir) / "prefabs",
                              "Invalid prefab project directory.");
            if (ce::fs::exists(dest) || ce::fs::exists(dirProj / png))
            {
                error = T("A prefab with this file name already exists.");
                return false;
            }
        }
        auto writeJson = [&](std::ostream &out) { return bool(out.write(dump.data(), std::streamsize(dump.size()))); };
        ce::prefab::publish(dest, m_fLibraryRun, writeJson);
        path = ce::utf8(dest);
        m_proj.markAuthoringDirty();
        m_fPrefabsListed = false;

        // A missing library copy or picture must not undo the project save.
        auto optional = [](auto action) {
            try { action(); }
            catch (const std::exception &ex) { std::fprintf(stderr, "editor: optional prefab file: %s\n", ex.what()); }
        };
        if (!m_fLibraryRun)
            optional([&] { ce::prefab::publish(ce::pathOf(PrefabLibraryDir()) / file, false, writeJson); });

        // Render just the selected members and publish a complete PNG.
        std::vector<int> aentry;
        for (std::size_t k = 0; k < m_scene.aglobset.size() && k < m_apalo.size(); ++k)
            for (const LO *p = m_apalo[k]; p; p = p->paloParent)
                if (setRoot.count(p))
                {
                    aentry.push_back(int(k));
                    break;
                }
        unsigned tex = 0;
        std::vector<uint8_t> rgba;
        bool rendered = false;
        if (g_gl.window && !aentry.empty())
            optional([&] { rendered = FRenderThumb(aentry, tex, &rgba); });
        if (tex) glDeleteTextures(1, &tex);
        if (rendered && rgba.size() == 128 * 128 * 4)
        {
            auto writePng = [&](std::ostream &out) {
                auto emit = [](void *stream, void *data, int size) {
                    static_cast<std::ostream *>(stream)->write(static_cast<const char *>(data), size);
                };
                return stbi_write_png_to_func(emit, &out, 128, 128, 4, rgba.data(), 128 * 4) != 0 && out.good();
            };
            optional([&] { ce::prefab::publish(dirProj / png, m_fLibraryRun, writePng); });
            if (!m_fLibraryRun)
                optional([&] { ce::prefab::publish(ce::pathOf(PrefabLibraryDir()) / png, false, writePng); });
        }
        Status(Fmt(T("saved prefab %s: %d objects, %d references between them, %d script modules"), name.c_str(), int(amj.size()),
                   cRef, cScript));
        return true;
    }
    catch (const std::exception &ex)
    {
        error = ex.what();
        return false;
    }
#else
    (void)name;
    (void)path;
    error = "not for " EDGAME_NAME " yet";
    return false;
#endif
}

// module n's text after "(module n" up to its closing parenthesis
bool CEditor::FModuleInner(const std::string &text, int n, std::string &inner) const
{
    const std::regex reOne("(^|\\n)\\(module\\s+" + std::to_string(n) + "(?=[\\s)])");
    std::smatch m;
    if (!std::regex_search(text, m, reOne)) return false;
    const std::size_t ibOpen = std::size_t(m.position(0)) + (m[1].length() ? 1 : 0);
    const std::size_t ibBody = std::size_t(m.position(0) + m.length(0));
    int depth = 0;
    bool fStr = false;
    for (std::size_t i = ibOpen; i < text.size(); ++i)
    {
        const char ch = text[i];
        if (fStr)
        {
            if (ch == '\\')
                ++i;
            else if (ch == '"')
                fStr = false;
            continue;
        }
        if (ch == '"')
            fStr = true;
        else if (ch == ';')
        {
            while (i < text.size() && text[i] != '\n')
                ++i;
        }
        else if (ch == '(')
            ++depth;
        else if (ch == ')' && --depth == 0)
        {
            inner = text.substr(ibBody, i - ibBody);
            return true;
        }
    }
    return false;
}

// a prefab placed with its middle at pos (one undo step); the number of objects placed (0: error)
int CEditor::PlacePrefab(const std::string &path, const glm::vec3 &pos, std::string &error)
{
    return PlacePrefabBatch(path, {pos}, error);
}

// Each point gets its own copy of the complete graph, including nested records and script bindings.
int CEditor::PlacePrefabBatch(const std::string &path, const std::vector<glm::vec3> &points, std::string &error)
{
#if EDFEAT_STRUCT
    bool restoring = false;
    try
    {
        using ce::prefab::check;
        error.clear();
        constexpr size_t maxPart = 128 * 1024 * 1024;
        const size_t count = points.size();
        check(count && count <= 64, "Place 1 to 64 prefab instances at a time.");
        for (const auto &p : points)
            check(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z), "Non-finite prefab placement.");
        const auto source = ce::pathOf(path);
        if (m_fLibraryRun)
            check(ce::fs::canonical(source).parent_path() == ce::fs::canonical(m_proj.dir) / "prefabs",
                  "Select a prefab stored in this project.");
        const auto item = ce::prefab::validate(ce::prefab::read(source), EDGAME_NAME);
        check(item.members.size() <= ce::prefab::MaxMembers / count, "A batch can place at most 2048 objects.");
        check(item.ids.size() <= INT16_MAX / count, "Too many prefab records in one batch.");
        const auto cPlaced = int(item.members.size() * count);
        size_t bytes = 0, refs = 0;
        for (const auto &m : item.members)
        {
            check(m.cid < CID_Max, "Unknown prefab class.");
            bytes += m.data.size();
            refs += m.refs.size();
        }
        check(bytes <= ce::prefab::MaxFile / count, "Prefab placement exceeds 16 MiB.");
        check(refs <= 65536 / count, "Too many prefab references in one batch.");
        const size_t addedBytes = bytes * count;
        if (m_fLibraryRun && item.source != m_index.entry.name)
        {
            error = T("This prefab belongs to another level.");
            return 0;
        }
        if (m_proj.editing() || m_fScriptDirty)
        {
            error = "Finish your current edit before placing a prefab.";
            return 0;
        }
        const int igrp = CopyGroup();
        if (igrp < 0 || igrp >= int(m_index.groups.size()) || m_index.groups[std::size_t(igrp)].objectsPart.empty())
        {
            error = "no level group";
            return 0;
        }
        const auto &g = m_index.groups[std::size_t(igrp)];
        if (m_fLibraryRun && !StockPrefabScripts(item, m_inst, [&](const std::string &text, int n, std::string &inner) {
                return FModuleInner(ScriptTextRaw(text), n, inner);
            }))
        {
            error = T("A prefab script does not match the installed game.");
            return 0;
        }

        // Assemble the entire Objects part in private memory. A failed parse or
        // compilation must never consume the previous undo or invalidate its redo.
        const auto *destination = m_proj.partRef(g.objectsPart);
        check(destination && destination->size() <= maxPart - addedBytes, "Missing or oversized destination objects (128 MiB maximum).");
        std::vector<ce::ObjRecord> original;
        if (!ce::parseObjects(destination->data(), destination->size(), original, error, EDGAME_SLY3))
        {
            if (error.empty()) error = "Cannot read the destination objects.";
            return 0;
        }
        const size_t insertAt = original.empty() ? 2 : original.back().ib + original.back().cb;
        check(ce::prefab::get<int16_t>(*destination, 0) == int(original.size()) && original.size() + cPlaced <= INT16_MAX,
              "Invalid or full destination group.");

        // OidNew() advances a process-wide counter, even on rejection. Reserve a local range above every
        // current ID instead. A successful reload exposes all of these IDs to the next ordinary allocation.
        int lastOid = m_index.maxOid();
        for (const auto &record : m_rec.aobj) lastOid = std::max(lastOid, record.oid);
        for (const auto &live : m_psw->aploAll) lastOid = std::max({lastOid, live->oid, live->oidInstance});
        for (const auto &record : original) lastOid = std::max(lastOid, record.oid);
        // A modified group may be filtered out of the active world and newer than its installed index.
        for (const auto &other : m_index.groups)
        {
            if (other.objectsPart.empty() || other.objectsPart == g.objectsPart || !m_proj.partChanged(other.objectsPart))
                continue;
            const auto *part = m_proj.partRef(other.objectsPart);
            std::vector<ce::ObjRecord> records;
            check(part && part->size() <= maxPart && ce::parseObjects(part->data(), part->size(), records, error, EDGAME_SLY3) &&
                      ce::prefab::get<int16_t>(*part, 0) == int(records.size()), "Cannot verify IDs in another edited group.");
            for (const auto &record : records) lastOid = std::max(lastOid, record.oid);
        }
        check(lastOid < INT32_MAX - int(item.ids.size() * count), "No free prefab object IDs.");
        std::string textDst;
        size_t scriptLimit = 0;
        int nNext = 0, cScript = 0;
        if (std::any_of(item.members.begin(), item.members.end(), [](const auto &m) { return !m.scripts.empty(); }))
        {
            check(!g.scriptsPart.empty() && g.scriptsPart != g.objectsPart, "No destination scripts for this prefab.");
            const auto *scripts = m_proj.partRef(g.scriptsPart);
            check(scripts && scripts->size() <= maxPart, "Missing or oversized destination scripts (128 MiB maximum).");
            scriptLimit = std::min(maxPart, scripts->size() + ce::prefab::MaxFile - addedBytes);
            textDst.assign(scripts->begin(), scripts->end());
            int line = 0;
            if (!FCheckScript(textDst, error, line, nullptr)) return 0;
            static const std::regex reMod(R"((^|\n)\(module\s+(\d+))");
            for (auto it = std::sregex_iterator(textDst.begin(), textDst.end(), reMod); it != std::sregex_iterator(); ++it)
            {
                check((*it)[2].str() == std::to_string(nNext) && nNext < INT16_MAX, "Ambiguous destination script indices.");
                ++nNext;
            }
        }
        std::vector<uint8_t> objects;
        objects.reserve(destination->size() + addedBytes);
        objects.insert(objects.end(), destination->begin(), destination->begin() + insertAt);
        struct Placement
        {
            size_t offset;
            const ce::prefab::Member *member;
            int oid;
        };
        std::vector<Placement> placed;
        placed.reserve(cPlaced);
        const glm::vec3 center(item.center[0], item.center[1], item.center[2]);
        for (const auto &point : points)
        {
            const glm::vec3 delta = point - center;
            std::map<int, int> remap;
            for (const int oid : item.ids) remap.emplace(oid, ++lastOid);
            for (const auto &m : item.members)
            {
                const size_t offset = objects.size();
                placed.push_back({offset, &m, remap.at(m.oid)});
                ce::prefab::appendMember(objects, m, remap);
                auto *data = objects.data() + offset;
                std::map<int, std::pair<int16_t, const std::string *>> modules;
                for (const auto &[at, binding] : m.scripts)
                {
                    const auto &[id, body] = binding;
                    auto [it, fresh] = modules.try_emplace(id, int16_t(nNext), &body);
                    check(*it->second.second == body, "Ambiguous prefab script binding.");
                    if (fresh)
                    {
                        check(nNext < INT16_MAX, "No free script module IDs.");
                        const auto module = "\n(module " + std::to_string(nNext++) + ce::prefab::rewriteModule(body, remap) + ")\n";
                        check(module.size() <= scriptLimit - textDst.size(), "Prefab placement exceeds the script size limit.");
                        textDst += module;
                        ++cScript;
                    }
                    std::memcpy(data + at, &it->second.first, 2);
                }
                glm::mat4 mat = MatFromBytes(data + m.matrix);
                mat[3] += glm::vec4(delta, 0.0f);
                float values[12];
                check(FBytesFromMat(mat, values), "Non-finite prefab placement.");
                std::memcpy(data + m.matrix, values, 48);
                MakeOwnRecord(data);
            }
        }
        objects.insert(objects.end(), destination->begin() + insertAt, destination->end());
        const int16_t total = int16_t(original.size() + cPlaced);
        std::memcpy(objects.data(), &total, 2);
        if (cScript)
        {
            int line = 0;
            if (!FCheckScript(textDst, error, line, nullptr)) return 0;
        }
        std::vector<ce::ObjRecord> checked;
        if (!ce::parseObjects(objects.data(), objects.size(), checked, error, EDGAME_SLY3)) return 0;
        check(checked.size() == size_t(total), "Invalid prefab object count.");
        for (size_t i = 0; i < placed.size(); ++i)
        {
            const auto &[offset, m, oid] = placed[i];
            const auto &r = checked[original.size() + i];
            check(r.ib == offset && r.cb == m->data.size() && r.oid == oid && r.cid == m->cid, "Invalid prefab object record.");
        }

        // Keep the transaction open through a real loader pass. Reload() normally
        // undoes on failure, which would expose a rejected edit on the redo stack.
        const auto previous = KeysOfSelection();
        const CAMERA cam = m_cam;
#if EDGAME_SLY3
        const auto previousErrors = g_brxstats.mpcidcError;
        const int previousMismatches = g_brxstats.ccbMismatch;
#endif
        std::vector<LO *> selected;
        selected.reserve(placed.size());
        m_proj.begin(std::string(T("Place prefab")) + " " + item.name, true);
        try
        {
            check(m_proj.setPart(g.objectsPart, std::move(objects)), "Cannot stage prefab objects.");
            if (cScript) check(m_proj.setPart(g.scriptsPart, {textDst.begin(), textDst.end()}), "Cannot stage prefab scripts.");
            m_asel.clear();
            m_plSel = nullptr;
            check(FLoad(error), "Native prefab load failed.");
#if EDGAME_SLY3
            check(g_brxstats.mpcidcError == previousErrors && g_brxstats.ccbMismatch <= previousMismatches,
                  "The native loader rejected a record.");
#endif
            // Every expected ID and matrix must coincide with the loader's actual
            // field offsets. Filtered objects and unresolved proxies fail the group.
            std::set<size_t> seenIds, seenMatrices, seenRefs;
            std::map<size_t, const EDITOBJREC *> roots;
            auto locate = [&](size_t ib, size_t cb, size_t &posFile) {
                std::string rel;
                return FLocate(ib, cb, rel, posFile) && rel == g.objectsPart && posFile >= insertAt;
            };
            size_t ib = 0;
            for (const auto &r : m_rec.aobj)
            {
                if (!locate(r.ibRecord, 1, ib)) continue;
                if (r.depth == 0) roots.emplace(ib, &r);
                if (r.ibBody >= 10 && locate(r.ibBody - 10, 4, ib)) seenIds.insert(ib);
                if (r.ibMatrix && locate(r.ibMatrix, 48, ib)) seenMatrices.insert(ib);
            }
            for (size_t i = 0; i < m_rec.afield.size(); ++i)
            {
                const auto &f = m_rec.afield[i];
                if (f.fk == EDITFK_LoxMatrix || f.fk == EDITFK_XfMatrix)
                {
                    if (locate(f.ib, 48, ib))
                    {
                        const auto *part = m_proj.partRef(g.objectsPart);
                        check(part != nullptr, "Missing prefab part.");
                        for (int k = 0; k < 12; ++k)
                            check(std::isfinite(ce::prefab::get<float>(*part, ib + 4 * k)), "Non-finite nested transform.");
                        seenMatrices.insert(ib);
                    }
                }
                else if (f.fk == EDITFK_Option)
                {
                    const auto type = OptType(f.k);
                    if (type.cf && locate(f.ib, type.cb, ib))
                    {
                        const auto *part = m_proj.partRef(g.objectsPart);
                        check(part != nullptr, "Missing prefab part.");
                        for (int k = 0; k < type.cf; ++k)
                            check(std::isfinite(ce::prefab::get<float>(*part, ib + 4 * k)), "Non-finite prefab option.");
                    }
                    if (type.cb == 4 && !type.cf && (std::string(type.name) == "object id" || FOidOption(f.eopid)) &&
                        locate(f.ib, 4, ib))
                        seenRefs.insert(ib);
                }
                else if (f.fk == EDITFK_OptionArray && locate(f.ib, 1, ib))
                {
                    std::vector<LISTEL> elements;
                    std::string rel;
                    if (FListElements(int(i), rel, elements) && rel == g.objectsPart)
                        for (const auto &e : elements)
                            if (e.cb == 4 && !e.fFloat) seenRefs.insert(e.ib);
                }
            }
            for (const auto &[offset, m, oid] : placed)
            {
                const auto *r = roots.at(offset);
                check(r->cid == m->cid && r->oid == oid && seenMatrices.contains(offset + m->matrix),
                      "Unexpected prefab record or transform.");
                for (const auto &[at, old] : m->records)
                    check(seenIds.erase(offset + at) == 1, "Bad prefab ID offset.");
                ce::prefab::validateReferences(item, *m, offset, seenRefs);
                LO *live = r->plo;
                if (r->ibMatrix)
                {
                    live = nullptr;
                    for (const auto &p : m_psw->aploAll)
                        if (!p->paloParent && p->oidInstance == oid && FHasMatrix(p.get()))
                        {
                            live = p.get();
                            break;
                        }
                }
                check(live != nullptr, "Missing prefab member.");
                selected.push_back(live);
            }
            check(seenIds.empty(), "Incomplete prefab record list.");
            BuildSceneGpu(m_scene);
            m_proj.end();
        }
        catch (const std::exception &ex)
        {
            std::fprintf(stderr, "editor: prefab refused: %s\n", ex.what());
            restoring = true;
            m_proj.cancel();
            if (!FLoad(error)) throw std::runtime_error("Cannot restore level after rejecting prefab: " + error);
            BuildSceneGpu(m_scene);
            m_cam = cam;
            SelectKeys(previous);
            error = T("The level rejected one or more prefab members. No objects were added.");
            return 0;
        }
        m_cam = cam;
        m_asel = std::move(selected);
        m_plSel = m_asel.front();
        if (cScript && m_igroupScript == igrp) LoadScriptText(igrp);
        Status(Fmt(T("placed prefab %s: %d objects (%d this level cannot load left out), %d script modules carried, %d dropped"),
                   item.name.c_str(), cPlaced, 0, cScript, 0));
        std::printf("editor: prefab %s placed: %d objects, 0 left out, oids from %d, scripts %d carried 0 dropped\n",
                    item.name.c_str(), cPlaced, placed.front().oid, cScript);
        return cPlaced;
    }
    catch (const std::exception &ex)
    {
        if (restoring) throw;
        error = std::string(T("The prefab is invalid or incompatible with this level.")) + " " + ex.what();
        return 0;
    }
#else
    (void)path;
    (void)points;
    error = "not for " EDGAME_NAME " yet";
    return 0;
#endif
}

// the prefabs: this project's, the library's, the installed packages' (by name: the first found wins)
void CEditor::ListPrefabs()
{
    m_aprefab.clear();
    std::set<std::string> setName;
    auto scan = [&](const cane::fs::path &dir, const char *where) {
        std::error_code ec;
        if (!cane::fs::is_directory(dir, ec)) return;
        std::vector<cane::fs::path> af;
        if (m_fLibraryRun)
        {
            const auto base = ce::fs::canonical(m_proj.dir, ec);
            if (ec || ce::fs::canonical(dir, ec) != base / "prefabs" || ec) return;
        }
        for (ce::fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        {
            const auto &file = *it;
            if (file.is_symlink(ec) || !file.is_regular_file(ec)) continue;
            const auto name = ce::utf8(file.path().filename());
            if (name.size() > 12 && name.ends_with(".prefab.json")) af.push_back(file.path());
        }
        std::sort(af.begin(), af.end());
        for (const auto &f : af)
        {
            PREFAB p;
            try
            {
                const auto j = ce::prefab::read(f);
                if (j.at("format") != "safehouse-prefab" || j.at("game") != EDGAME_NAME) continue;
                ce::prefab::integer(j.at("version"), 1, 1);
                p.name = ce::prefab::label(j.at("name"));
                p.from = ce::prefab::label(j.at("from"));
                if (m_fLibraryRun && p.from != m_index.entry.name) continue;
                const auto &members = j.at("members");
                if (!members.is_array() || members.empty() || members.size() > ce::prefab::MaxMembers) continue;
                p.c = int(members.size());
            }
            catch (const std::exception &)
            {
                continue;
            }
            if (!setName.insert(p.name).second) continue;
            p.where = where;
            p.path = ce::utf8(f);
            std::string png = ce::utf8(f);
            png = png.substr(0, png.size() - 12) + ".png";
            if (cane::fs::exists(ce::pathOf(png), ec)) p.thumb = png;
            m_aprefab.push_back(p);
        }
    };
    scan(m_proj.dir / "prefabs", T("this project"));
    if (m_fLibraryRun)
    {
        m_fPrefabsListed = true;
        return;
    }
    scan(ce::pathOf(PrefabLibraryDir()), T("library"));
    std::error_code ec;
    const auto pkgs = cane::userDirectory() / "Mods" / "Packages";
    if (cane::fs::is_directory(pkgs, ec))
        for (const auto &e : cane::fs::directory_iterator(pkgs, ec))
            scan(e.path() / "prefabs", T("installed mod"));
    m_fPrefabsListed = true;
}

void CEditor::DrawPrefabs(float tile, int ccol, const std::function<bool(const std::string &, const std::string &)> &match)
{
    if (!m_fPrefabsListed) ListPrefabs();
    ImGui::SameLine();
    ImGui::BeginDisabled(m_asel.empty());
    if (ImGui::Button(T("Save the selection as a prefab..."))) ImGui::OpenPopup("##prefabsave");
    ImGui::EndDisabled();
    EdTip(m_fLibraryRun ? T("Save the selection as a prefab...") :
          T("The selected objects (their links between them, paths and scripts) as one piece you can place in any level; kept in the "
            "project (shared with the mod) and in your library"));
    ImGui::SameLine();
    if (ImGui::SmallButton(T("Refresh"))) ListPrefabs();
    if (ImGui::BeginPopup("##prefabsave"))
    {
        ImGui::SetNextItemWidth(260);
        ImGui::InputText(T("Name"), m_szPrefabName, sizeof(m_szPrefabName));
        if (ImGui::Button(T("Save")) && m_szPrefabName[0])
        {
            std::string path, error;
            if (!FSavePrefab(m_szPrefabName, path, error)) Status(error);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::BeginChild("prefabgrid");
    int col = 0;
    for (std::size_t i = 0; i < m_aprefab.size(); ++i)
    {
        const PREFAB &p = m_aprefab[i];
        if (!match(p.name, p.from)) continue;
        if (col++ % ccol) ImGui::SameLine();
        ImGui::PushID(int(i));
        ImGui::BeginGroup();
        const unsigned tex = !p.thumb.empty() && ImGui::IsRectVisible(ImVec2(tile, tile)) ? TexOfFile(p.thumb) : 0;
        if (tex)
            ImGui::Image(ImTextureID(intptr_t(tex)), ImVec2(tile, tile));
        else
        {
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(tile, tile));
            ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + tile, p0.y + tile), st::u32(st::raised), 4.0f);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s\n%d %s, %s %s (%s)\n%s", p.name.c_str(), p.c, T("objects"), T("from"), p.from.c_str(),
                              p.where.c_str(), T("Double-click: place it in the middle of the view"));
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            std::string error;
            if (!PlacePrefab(p.path, PosViewGround(), error)) Status(std::string(T("prefab")) + ": " + error);
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + tile);
        ImGui::TextUnformatted(p.name.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        ImGui::PopID();
    }
    if (m_aprefab.empty()) ImGui::TextDisabled("%s", T("(no prefabs yet: select objects and save them as a prefab)"));
    ImGui::EndChild();
}

bool CEditor::FPrefabVerb(const std::string &verb, const std::string &arg)
{
    if (verb == "prefabsave") // prefabsave:NAME (the selection)
    {
        std::string path, error;
        if (!FSavePrefab(arg, path, error))
            Status("prefabsave: " + error);
        else
            std::printf("editor: prefab saved %s\n", path.c_str());
        return true;
    }
    if (verb == "prefabs")
    {
        ListPrefabs();
        for (const PREFAB &p : m_aprefab)
            std::printf("editor: prefab %s (%d objects, from %s, %s)\n", p.name.c_str(), p.c, p.from.c_str(), p.where.c_str());
        return true;
    }
    if (verb == "prefabplace") // prefabplace:NAME[:X,Y,Z] (default: the view's point)
    {
        const std::size_t c = arg.find(':');
        const std::string name = arg.substr(0, c);
        glm::vec3 p = PosViewGround();
        if (c != std::string::npos) std::sscanf(arg.c_str() + c + 1, "%f,%f,%f", &p.x, &p.y, &p.z);
        ListPrefabs();
        std::string error = std::string("no prefab ") + name;
        for (const PREFAB &pf : m_aprefab)
            if (pf.name == name)
            {
                error.clear();
                if (!PlacePrefab(pf.path, p, error)) break;
            }
        if (!error.empty()) Status("prefabplace: " + error);
        return true;
    }
    return false;
}

} // namespace edimpl
