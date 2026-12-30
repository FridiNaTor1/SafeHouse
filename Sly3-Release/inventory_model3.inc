// Static installed scenery, shared by the Sly 3 game and World Editor.
// A reference never names a path. Only the current disc's installed world
// index may select the source, without redirects through mods or the project.
#include "inventory_model3.h"
#include "disc.h"
#include "game/cond3.h"
#include "shd.h"
#include "worldparts.h"
#include "../platform/platform.h"
#ifdef __SWITCH__
#include "../platform/switch/mod_path.h"
#endif

#include <array>
#include <cmath>
#include <fstream>
#include <set>

namespace sly3::inventory {

namespace detail {

using Bytes = std::vector<uint8_t>;
using Key = std::vector<int32_t>;
using Json = nlohmann::json;
namespace fs = std::filesystem;

// GLOBSET::aids stores these ten integers in an otherwise empty, non-drawing
// record. Older readers leave it empty instead of using a wrong local shader.
constexpr int32_t MagicA = 0x46594C53, MagicB = 0x504F5250; // SLYF PROP
constexpr int32_t Version = 1;
enum { Region = 3, World, Group, Row, SourceOid, CheckLo, CheckHi, Count };
constexpr size_t MiB = 1024 * 1024;
constexpr size_t MaxModels = 24, MaxInstances = 128, MaxBytes = 48 * MiB;

int RegionCode()
{
    if (!g_disc.FConverted()) return 0;
    if (g_disc.Region() == DISCREGION::Europe) return 1;
    return g_disc.Region() == DISCREGION::Usa ? 2 : 0;
}

bool Valid(const Key& k)
{
    return k.size() == Count && k[0] == MagicA && k[1] == MagicB && k[2] == Version &&
           k[Region] != 0 && k[Region] == RegionCode() &&
           k[World] >= 0 && k[World] < sly3::CWORLD && k[Group] >= 0 && k[Group] < 32768 &&
           k[Row] >= 0 && k[Row] < 32767 && k[SourceOid] > 0;
}

void Check(bool ok, const char* reason = "source")
{
    if (!ok) throw std::runtime_error(reason);
}

Bytes Read(const fs::path& path, size_t maxBytes)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto size = in.tellg();
    Check(size > 0 && size <= std::streamoff(maxBytes));
    Bytes bytes(static_cast<size_t>(size));
    in.seekg(0);
    Check(bool(in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()))));
    return bytes;
}

struct Source
{
    // Private storage. These bytes are never included in the editor record.
    Bytes record, graphics;
    int32_t bulkSize = 0, bulkKey = 0;
    size_t graphicsPrefix = 0;
    uint64_t revision = 14695981039346656037ull;
    void Note(const uint8_t* bytes, size_t count)
    {
        for (size_t i = 0; i < count; ++i) revision = (revision ^ bytes[i]) * 1099511628211ull;
    }
};

// SD paths are already device-rooted. On newlib they are relative to
// std::filesystem, so canonical() can prefix a second working directory.
fs::path InstalledPath(const fs::path& path)
{
#ifdef __SWITCH__
    Check(cane::sly3mods::sdPath(path));
    for (fs::path part = path; part != "sdmc:"; part = part.parent_path())
    {
        Check(!part.empty());
        const auto kind = fs::symlink_status(part).type();
        Check(kind == fs::file_type::directory ||
              (part == path && kind == fs::file_type::regular));
    }
    return path;
#else
    return fs::canonical(path);
#endif
}

Source ReadSource(const Key& key)
{
    Check(Valid(key));
    const FK fk = g_disc.FkWorld(key[World]);
    Check(fk.cb != 0);
    const auto installed = g_disc.PathInstalled(fk.isector);
    Check(!installed.empty());
    const auto indexPath = InstalledPath(cane::path(installed));
    const auto folder = indexPath.parent_path();
    Check(folder.parent_path() == InstalledPath(cane::path(g_disc.Path()) / "Worlds"));
    const auto bytes = Read(indexPath, 8 * MiB);
    const Json index = Json::parse(bytes.begin(), bytes.end());
    Check(index.at("format") == SLY2_WORLD_PARTS_FORMAT && index.at("version") == SLY2_WORLD_PARTS_VERSION);
    const auto& group = index.at("groups").at(size_t(key[Group]));
    Check(group.at("index") == key[Group]);
    const std::string name = group.at("folder").get<std::string>();
    Check(name.size() > 6 && name.rfind("World/", 0) == 0 &&
          name.find_first_of("/\\:", 6) == std::string::npos && name.find("..") == std::string::npos);
    const auto base = InstalledPath(folder / cane::path(name));
    Check(base.parent_path() == folder / "World");
    const Json *objects = nullptr, *graphics = nullptr, *bulk = nullptr;
    for (const auto& part : index.at("parts"))
    {
        if (part.value("group", -1) != key[Group]) continue;
        const auto& kind = part.at("kind");
        if (kind == "objects") { Check(!objects); objects = &part; }
        if (kind == "graphics") { Check(!graphics); graphics = &part; }
        if (kind == "bulk") { Check(!bulk); bulk = &part; }
    }
    Check(objects && graphics && bulk);
    auto partData = [&](const Json& part, const char* file, size_t maximum) {
        Check(part.at("file") == name + "/" + file && part.value("format", "bin") == "bin");
        const auto path = base / file;
        Check(InstalledPath(path) == path);
        auto data = Read(path, maximum);
        Check(data.size() == part.at("size").get<size_t>());
        return data;
    };

    Source src;
    const auto& ref = objects->at("objects").at(size_t(key[Row]));
    Check(ref.at("oid") == key[SourceOid] && ref.at("cid") == sly3::CID_ALO);
    const auto records = partData(*objects, "Objects.bin", 32 * MiB);
    std::vector<WORLDOBJREC> parsed;
    std::string error;
    Check(FParseObjects(records.data(), records.size(), key[Group], parsed, error));
    const auto& r = parsed.at(size_t(key[Row]));
    Check(r.oid == key[SourceOid] && r.cid == sly3::CID_ALO &&
          r.ib == ref.at("offset").get<size_t>() && r.cb == ref.at("size").get<size_t>());
    // Drop conditional objects. The source module is never attached, even
    // for a shared mode 2/3 visual which gets one fresh local ID.
    Check((r.k == 0 || r.k == 2 || r.k == 3) && r.cb > 13 && r.cb <= MiB / 2, "model");
    src.record.assign(records.begin() + std::ptrdiff_t(r.ib), records.begin() + std::ptrdiff_t(r.ib + r.cb));
    src.graphics = partData(*graphics, "Graphics.bin", 4 * MiB);
    const auto& aligns = graphics->at("aligns");
    Check(aligns.size() == 1 && aligns.at(0).size() == 2);
    const size_t tail = aligns.at(0).at(0).get<size_t>();
    const size_t padding = aligns.at(0).at(1).get<size_t>();
    Check(tail <= src.graphics.size() && padding <= 15 && padding <= tail);
    // LoadBulkFromBrx aligns in world space. Reconstruct the original
    // alignment, even when the group's script had a non-aligned size.
    src.graphicsPrefix = (16 - (src.graphics.size() - tail + padding) % 16) % 16;
    const auto raw = bulk->at("hex").get<std::string>();
    Check(raw.size() == 16 && bulk->at("size") == 8);
    auto digit = [](char c) -> uint8_t {
        if (c >= '0' && c <= '9') return uint8_t(c - '0');
        if (c >= 'a' && c <= 'f') return uint8_t(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return uint8_t(c - 'A' + 10);
        throw std::runtime_error("source");
    };
    uint8_t header[8];
    for (size_t i = 0; i < 8; ++i) header[i] = uint8_t((digit(raw[2*i]) << 4) | digit(raw[2*i+1]));
    std::memcpy(&src.bulkSize, header, 4);
    std::memcpy(&src.bulkKey, header + 4, 4);
    Check(src.bulkSize >= 0 && size_t(src.bulkSize) == tail - padding);
    // Initialising animated shader banks can advance the game's random
    // state (shuffle animations). Reject them before invoking the loader.
    // Four byte-counted tables precede the animation count in Sly 3.
    size_t cursor = 0;
    for (int i = 0; i < 4; ++i)
    {
        uint32_t length;
        Check(src.graphics.size() - cursor >= sizeof(length), "material");
        std::memcpy(&length, src.graphics.data() + cursor, sizeof(length));
        cursor += sizeof(length);
        Check(length >= 2 && length <= src.graphics.size() - cursor, "material");
        cursor += length;
    }
    Check(cursor < src.graphics.size() - tail && src.graphics[cursor] == 0, "material");
    src.Note(header, sizeof(header));
    src.Note(src.graphics.data(), src.graphics.size());
    src.Note(src.record.data(), src.record.size());
    return src;
}

struct Node
{
    int16_t parent = -1, kind = 0;
    int32_t tag = -1;
    glm::mat4 matrix{1.f};
};

struct Prototype
{
    SHDS materials;
    GLOBSET mesh;
    std::vector<Node> nodes;
    std::array<int16_t, 3> slots{};
    size_t materialBytes = 0, meshBytes = 0;
};

// LoadShadersFromBrx and LoadGlobsetFromBrx operate on the loader thread.
// Keep the original world's tables (including the current group's order),
// counters, recording offsets and world filter intact, also on an exception.
// No world load, texture-cache reset, GPU upload or script initialisation.
class IsolatedTables
{
    SHDS& bank;
    const SHDSTATS shaderStats = g_shdstats;
    const GLOBSTATS meshStats = g_globstats;
    const int filter = g_nFilterCur3;
    decltype(g_paalignRecord) align = g_paalignRecord;
    decltype(g_peditrec) recorder = g_peditrec;
public:
    IsolatedTables(SHDS& storage, int world) : bank(storage)
    {
        std::swap(bank, g_shds);
        g_shdstats = {};
        g_globstats = {};
        g_nFilterCur3 = world;
        g_paalignRecord = nullptr;
        g_peditrec = nullptr;
    }
    IsolatedTables(const IsolatedTables&) = delete;
    ~IsolatedTables()
    {
        g_peditrec = recorder;
        g_paalignRecord = align;
        g_nFilterCur3 = filter;
        g_globstats = meshStats;
        g_shdstats = shaderStats;
        std::swap(bank, g_shds);
    }
};

void CheckPasses(const SHD& shader)
{
    Check(!shader.psaa && shader.cframe <= 1 && !(shader.grfshd & 8) &&
          !shader.apass.empty(), "material");
    for (const SHDPASS& pass : shader.apass)
    {
        if (!pass.fTextured) continue;
        const TEXSEL sample = TexselFromShd(&shader, 0, pass.itexPass);
        const auto* bmp = sample.pbmp;
        const auto* pal = sample.pclut;
        Check(bmp && bmp->pab && bmp->dx && bmp->dy && bmp->dx <= 2048 && bmp->dy <= 2048 &&
              !bmp->ccond && (!pal || !pal->ccond), "material");
        std::vector<uint8_t> pixels;
        std::string error;
        Check(FDecodeTexture(bmp, pal, pixels, error), "material");
    }
}

void Decode(Source& src, int world, Prototype& result)
{
    CBinaryInputStream object;
    object.OpenMemory(int(src.record.size() - 13), src.record.data() + 13);
    const int count = object.S16Read();
    Check(count > 0 && count <= 32, "model");
    result.nodes.resize(size_t(count));
    int i = 0;
    for (Node& node : result.nodes)
    {
        node.parent = object.S16Read();
        node.kind = object.S16Read();
        node.tag = object.S32Read();
        // One rigid, self-contained hierarchy. No parent model, base stack,
        // animated transform jobs, IK, ropes, or references to a foreign actor.
        Check((i == 0 ? node.parent == -1 : (node.parent >= 0 && node.parent < i)) &&
              (node.kind == 0 || node.kind == 1 || node.kind == 6 || node.kind == 13) &&
              object.U8Read() == 0, "model");
        node.matrix = object.ReadMatrix4();
        for (int c = 0; c < 4; ++c)
            for (int j = 0; j < 3; ++j) Check(std::isfinite(node.matrix[c][j]), "model");
        ++i;
    }
    Check(object.U8Read() == 0 && object.U8Read() == 0 && object.U8Read() == 0, "model");
    for (auto& index : result.slots)
    {
        index = object.S16Read();
        Check(index >= -1 && index < count, "model");
    }
    (void)object.U32Read(); // the destination has its own visibility mask
    const auto offset = object.m_ib;
    Check(offset <= object.m_cb && object.m_cb - offset >= 21, "model");
    const auto* header = object.m_pb + offset;
    const unsigned groups = header[19] + 256u * header[20];
    Check(!header[0] && !header[17] && !header[18] && groups && groups <= 128, "model");

    IsolatedTables scope(result.materials, world);
    src.graphics.insert(src.graphics.begin(), src.graphicsPrefix, uint8_t(0));
    CBinaryInputStream graphics;
    graphics.OpenMemory(int(src.graphics.size()), src.graphics.data());
    graphics.Skip(src.graphicsPrefix);
    g_shds.cbBulk = src.bulkSize;
    g_shds.keyBulk = src.bulkKey;
    g_shds.fLoadBulk = true;
    LoadShadersFromBrx(nullptr, &graphics);
    Check(graphics.m_ib == graphics.m_cb, "material");
    // All owner references are resolved when the instance is attached.
    // We deliberately stop after the mesh. No source collisions, options,
    // scripts or child objects are evaluated in the destination.
    auto& mesh = result.mesh;
    LoadGlobsetFromBrx(&mesh, nullptr, &object);
    Check(mesh.aglob.size() == groups && !g_globstats.cfiltered && !g_globstats.cnomesh &&
          !g_globstats.cnoshd && !mesh.fNoDraw && std::isfinite(mesh.sRadius) &&
          mesh.sRadius > 0 && mesh.sRadius < 100000.f, "model");
    bool visible = false;
    size_t triangles = 0;
    std::set<const SHD*> checked;
    result.meshBytes = src.record.size() + mesh.aglob.size() * sizeof(GLOB);
    for (const GLOB& g : mesh.aglob)
    {
        Check(g.oidOwner >= -1 && g.oidOwner < count && g.cbone == 0 && !g.fNoMesh && !g.psaa &&
              !g.pwrbg && !(g.grfMesh3 & 0x60) && g.fDraw &&
              (g.meshk == MESHK_Strips || g.meshk == MESHK_CelBorder), "model");
        result.meshBytes += g.avtx.size() * sizeof(VTXGLOB) + g.aindex.size() * sizeof(uint32_t);
        for (const auto& cell : g.asubcel)
            result.meshBytes += cell.apos.size() * sizeof(glm::vec3) + cell.aedge.size() + cell.aw.size();
        if (g.meshk == MESHK_CelBorder) continue;
        Check(g.rtck == -1, "model");
        for (const SUBGLOB& sub : g.asubglob)
        {
            if (!sub.indexCount) continue;
            Check(sub.pshd && !sub.psaa && sub.pshd == PshdFromIndex(int(sub.ishdFile)), "material");
            if (checked.insert(sub.pshd).second) CheckPasses(*sub.pshd);
            Check(sub.indexCount % 3 == 0 && sub.firstIndex <= g.aindex.size() &&
                  sub.indexCount <= g.aindex.size() - sub.firstIndex, "model");
            triangles += sub.indexCount / 3;
            if (!g.fHidden) visible = true;
        }
    }
    Check(visible && triangles <= 32768, "model");
    result.materialBytes = src.graphics.size() * 3 + g_shds.ashd.size() * sizeof(SHD) +
                           g_shds.abmp.size() * sizeof(BMP) + g_shds.aclut.size() * sizeof(CLUT);
}

// A completed model owns its isolated material table. The holder keeps that
// table alive even if the editor briefly retains an old scene on reload.
struct LinkedMesh final : GLOBSET
{
    std::shared_ptr<const Prototype> owner;
    explicit LinkedMesh(std::shared_ptr<const Prototype> item)
        : GLOBSET(item->mesh), owner(std::move(item)) {}
};

std::shared_ptr<const Prototype> Resolve(Key& key, bool creating)
{
    auto data = ReadSource(key);
    const auto lo = int32_t(uint32_t(data.revision));
    const auto hi = int32_t(uint32_t(data.revision >> 32));
    if (creating) { key[CheckLo] = lo; key[CheckHi] = hi; }
    else Check(key[CheckLo] == lo && key[CheckHi] == hi, "changed");
    auto model = std::make_shared<Prototype>();
    Decode(data, key[World], *model);
    return model;
}

} // namespace detail

struct Cache
{
    std::map<detail::Key, std::shared_ptr<const detail::Prototype>> items;
    size_t bytes = 0, instances = 0, attempts = 0;
};

namespace detail {

bool Fits(const Cache& cache, const Prototype& candidate, bool fresh)
{
    const size_t extra = candidate.meshBytes + (fresh ? candidate.materialBytes + candidate.meshBytes : 0);
    return cache.instances < MaxInstances && (!fresh || cache.items.size() < MaxModels) &&
           extra <= MaxBytes - cache.bytes;
}

void Place(ALO& object, const Key& key, const std::shared_ptr<const Prototype>& model)
{
    // Allocate before touching the destination. The recorded root remains
    // the editor's one ordinary placement matrix. Internal pivots stay local.
    auto mesh = std::make_shared<LinkedMesh>(model);
    mesh->palo = &object;
    mesh->aids = key; // also excludes this reference from destructive GLB round trips
    std::vector<std::unique_ptr<XF>> nodes;
    for (const Node& n : model->nodes)
    {
        auto xf = std::make_unique<XF>();
        xf->palo = &object;
        xf->nLoad = object.axf.front()->nLoad;
        xf->kind = n.kind;
        xf->tag = n.tag;
        xf->mat = xf->matLoad = nodes.empty() ? object.axf.front()->mat : n.matrix;
        if (n.parent >= 0) xf->pxfRef = nodes.at(size_t(n.parent)).get();
        nodes.push_back(std::move(xf));
    }
    object.axf = std::move(nodes);
    for (size_t i = 0; i < model->slots.size(); ++i)
        object.apxfRef[i] = model->slots[i] < 0 ? nullptr : object.axf[size_t(model->slots[i])].get();
    object.pglobset = std::move(mesh);
}

} // namespace detail

void Attach(ALO& object)
{
    using namespace detail;
    const auto& empty = *object.pglobset;
    if (empty.aids.size() != Count || empty.aids[0] != MagicA || empty.aids[1] != MagicB ||
        !empty.aglob.empty() || !empty.apsaa.empty() || !empty.asphereset.empty() ||
        object.Cid() != sly3::CID_ALO || object.paloParent || object.axf.size() != 1 ||
        object.axf[0]->kind != 13 || object.uMeta != 0xff ||
        object.axf[0]->pxfRef || !object.axf[0]->ajob.empty() || !object.apair.empty() ||
        !object.alink.empty() || !object.achain.empty()) return;
    try
    {
        Key key = empty.aids;
        Check(Valid(key));
        if (!g_shds.inventory) g_shds.inventory = std::make_shared<Cache>();
        auto& cache = *g_shds.inventory;
        Check(++cache.attempts <= MaxInstances && cache.instances < MaxInstances, "limit");
        const auto found = cache.items.find(key);
        const bool fresh = found == cache.items.end();
        Check(!fresh || cache.items.size() < MaxModels, "limit");
        const auto model = fresh ? Resolve(key, false) : found->second;
        Check(Fits(cache, *model, fresh), "limit");
        if (fresh)
        {
            cache.items.emplace(key, model);
            cache.bytes += model->materialBytes + model->meshBytes;
        }
        Place(object, key, model);
        cache.bytes += model->meshBytes;
        ++cache.instances;
        if (std::getenv("SLY3_INVENTORY_TRACE"))
            std::fprintf(stderr, "inventory: placed oid=%d region=%d source=%d/%d/%d/%d globs=%zu shaders=%zu\n",
                int(object.oid), key[Region], key[World], key[Group], key[Row], key[SourceOid],
                object.pglobset->aglob.size(), model->materials.ashd.size());
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "inventory: skipped unavailable static prop oid=%d (%s)\n", int(object.oid), e.what());
    }
}

bool BuildRecord(int world, int group, int row, int oid, int newOid, const float point[3],
                 std::vector<uint8_t>& record, std::string& reason)
{
    using namespace detail;
    reason.clear();
    record.clear();
    try
    {
        Key key{MagicA, MagicB, Version, RegionCode(), world, group, row, oid, 0, 0};
        Check(point && newOid > 0 && std::isfinite(point[0]) &&
              std::isfinite(point[1]) && std::isfinite(point[2]));
        // Check the whole model before beginning an edit. A rejected drop
        // must not lose redo history or change the current selection.
        const auto model = Resolve(key, true);
        if (const auto& cache = g_shds.inventory)
            Check(cache->attempts < MaxInstances &&
                  Fits(*cache, *model, !cache->items.count(key)), "limit");
        else Check(Fits(Cache{}, *model, true), "limit");

        Bytes out;
        auto put = [&](const auto& item) {
            const auto* p = reinterpret_cast<const uint8_t*>(&item);
            out.insert(out.end(), p, p + sizeof(item));
        };
        put(uint8_t(0)); put(int16_t(sly3::CID_ALO)); put(int32_t(newOid)); put(int16_t(-1));
        const size_t sizeAt = out.size();
        put(int32_t(0));
        put(int16_t(1)); put(int16_t(-1)); put(int16_t(13)); put(int32_t(newOid)); put(uint8_t(0));
        for (int c = 0; c < 3; ++c)
            for (int j = 0; j < 3; ++j) put(model->nodes[0].matrix[c][j]);
        for (int j = 0; j < 3; ++j) put(point[j]);
        put(uint8_t(0)); put(uint8_t(0)); put(uint8_t(0));
        put(int16_t(-1)); put(int16_t(-1)); put(int16_t(0)); put(uint32_t(0xff));
        put(uint8_t(1)); // no draw before the source has been validated
        for (int i = 0; i < 4; ++i) put(0.0f);
        put(uint8_t(0)); put(uint8_t(key.size()));
        for (const int32_t id : key) put(id);
        put(int16_t(0)); put(int16_t(0)); // globs, sphere sets
        put(int16_t(0)); put(int16_t(-1)); put(int16_t(0)); // collision, options, children
        const int32_t bodySize = int32_t(out.size() - sizeAt - sizeof(int32_t));
        std::memcpy(out.data() + sizeAt, &bodySize, sizeof(bodySize));
        record = std::move(out);
        return true;
    }
    catch (const std::exception& e) { reason = e.what(); return false; }
}

bool Resolved(const ALO& object, int world, int group, int row, int oid)
{
    using namespace detail;
    if (!object.pglobset || object.pglobset->fNoDraw || object.pglobset->aglob.empty()) return false;
    const auto& key = object.pglobset->aids;
    return Valid(key) && key[World] == world && key[Group] == group && key[Row] == row &&
           key[SourceOid] == oid && g_shds.inventory && g_shds.inventory->items.count(key) != 0;
}

void RetireEditorModels(SW& oldWorld)
{
    // The editor retains old SWs for their original object pointers. Only
    // release the linked visual data, never native models or live objects.
    // Scene copies retain their own shared ownership if still referenced.
    if (&oldWorld == g_psw) return;
    for (const auto& entry : oldWorld.aploAll)
    {
        if (!entry || entry->Cid() != sly3::CID_ALO) continue;
        auto& mesh = static_cast<ALO*>(entry.get())->pglobset;
        if (mesh && detail::Valid(mesh->aids) && !mesh->fNoDraw) mesh.reset();
    }
}

} // namespace sly3::inventory
