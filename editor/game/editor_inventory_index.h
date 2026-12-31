#pragma once
#include "editor_inventory_catalog.h"

namespace edimpl::inventory
{
// Read the headers in the same order as Sly3-Release/shd.cpp LoadShadersFromBrx.
// The selected bitmap pass is followed by the shared material table. Skip
// palette, stream and bulk bytes. Never instantiate another renderer or world.
struct SurfaceIndex
{
    int id, width, height;
    bool material;
};

inline bool GraphicsHeaders(std::istream& in, size_t size, std::vector<SurfaceIndex>& result)
{
    size_t pos=0;
    const auto read=[&](size_t n)->uint32_t {
        if (n>size-pos) throw std::length_error("inventory header");
        uint8_t bytes[4]{};
        if (!in.read(reinterpret_cast<char*>(bytes),std::streamsize(n))) throw std::length_error("inventory read");
        pos+=n;
        return uint32_t(bytes[0])|(uint32_t(bytes[1])<<8)|(uint32_t(bytes[2])<<16)|(uint32_t(bytes[3])<<24);
    };
    const auto skip=[&](size_t n){
        if (n>size-pos) throw std::length_error("inventory skip");
        // Preserve the stream's read-ahead buffer on small struct fields.
        if (n && n<4096)
        {
            in.ignore(std::streamsize(n));
            if (size_t(in.gcount())!=n) throw std::length_error("inventory skip");
        }
        else if (n && !in.seekg(std::streamoff(n),std::ios::cur)) throw std::length_error("inventory skip");
        pos+=n;
    };
    std::vector<SurfaceIndex> surfaces;
    try
    {
        skip(read(4));
        const auto bytes=read(4);
        if (bytes>size-pos) return false;
        const auto end=pos+bytes;
        const auto count=read(2);
        if (count>bytes/24) return false;
        for (unsigned i=0;i<count;++i)
        {
            const int id=int(read(4));
            const auto storage=read(1);
            skip(1);
            const auto filters=read(1), conditions=read(1);
            const int w=int(read(2)), h=int(read(2));
            skip(4);
            const auto inlineBytes=read(4);
            skip(4);
            skip((filters<128?2*filters:0)+(conditions<128?4*conditions:0));
            if (storage!=1) skip(inlineBytes);
            if (id>0 && w>0 && h>0 && w<=4096 && h<=4096)
                surfaces.push_back({id,w,h,false});
        }
        if (pos!=end) return false;
        skip(read(4));
        skip(read(4));
        for (unsigned i=read(1);i;--i)
            if (read(2)!=0xffff) skip(36);
        const auto materials=read(2);
        if (materials>(size-pos)/25) return false;
        for (unsigned i=0;i<materials;++i)
        {
            const int id=int(read(4));
            skip(19);
            const auto passes=read(1);
            skip(1);
            for (unsigned k=0;k<passes;++k)
            {
                skip(6);
                const auto bitmaps=read(1), palettes=read(1);
                skip(2*(bitmaps+palettes));
            }
            if (passes && id>0) surfaces.push_back({id,0,0,true});
        }
    }
    catch (const std::exception&) { return false; }
    result=std::move(surfaces);
    return true;
}

struct Part
{
    ce::fs::path path;
    int group=-1;
    std::string name;
    size_t size=0;
};
using Parts=std::vector<Part>;
struct Index
{
    std::vector<Level> levels;
    std::map<int,Parts> graphics;
};

// Every installed world has a searchable index. The DVD menu is data only:
// it must never be opened by the preview worker or used as a placement.
inline bool IndexSource(const ce::WorldEntry& source,int current)
{
    return source.record>=0 && source.record!=current && source.record!=1 &&
        source.code!="sampler_menu" && !source.index.empty() && source.indexBase.empty();
}

inline bool BrowseOnly(int record,const std::string& code)
{
    return record<2 || code=="dvd_menu" || code=="sampler_menu";
}

inline Index IndexInstallation(const ce::Installation& inst,int current,const std::vector<int>& areas,
                               int generic,int building,const std::atomic<bool>& stop)
{
    Index result;
    for (const auto& source : inst.worlds)
    {
        if (stop) break;
        if (!IndexSource(source,current)) continue;
        Level level;
        level.record=source.record; level.code=source.code; level.name=source.name;
        std::string reason;
        ce::WorldIndex index;
        if (!index.load(inst,source,reason))
        {
            level.failed=true;
            result.levels.push_back(std::move(level));
            continue;
        }
        level.fnv64=index.fnv64;
        level.groupCount=int(index.groups.size());
        for (const auto& group:index.groups)
        {
            const auto label=Words(group.name);
            for (int i=0;i<int(group.objects.size());++i)
            {
                const auto& obj=group.objects[i];
                if (obj.oid<=0 || obj.cid<0 || obj.cid>=int(areas.size()) || areas[obj.cid]<0) continue;
                Item item;
                item.at={group.index,i,obj.oid,obj.cid};
                item.area=areas[obj.cid];
                if (item.area==generic && (label.find("building")!=std::string::npos ||
                    label.find("bridge")!=std::string::npos)) item.area=building;
                item.collection=group.name;
                const auto cls=group.classNames[i];
                item.name=!group.level && !group.name.empty() ? group.name : cls+" #"+std::to_string(obj.oid);
                item.search=label+" "+Words(cls)+" "+std::to_string(obj.oid);
                level.items.push_back(std::move(item));
            }
        }
        // Keep only paths. Graphics are read one level at a time while the dock is visible.
        auto& pending=result.graphics[source.record];
        for (const auto& part:index.json.at("parts"))
        {
            if (part.value("kind","")!="graphics" || !part.contains("file")) continue;
            const auto group=part.value("group",-1);
            if (group<0 || group>=int(index.groups.size())) continue;
            const auto rel=ce::pathOf(index.relDir)/ce::pathOf(part.value("file",""));
            if (rel.has_root_path() || std::find(rel.begin(),rel.end(),"..")!=rel.end()) continue;
            pending.push_back({inst.dir/rel,group,index.groups[group].name,part.value("size",size_t(0))});
        }
        result.levels.push_back(std::move(level));
    }
    return result;
}

inline std::vector<Item> IndexGraphics(const Parts& parts,int textures,int materials,const std::atomic<bool>& stop)
{
    std::vector<Item> items;
    std::set<SurfaceKey> ids;
    for (const auto& part:parts)
    {
        if (stop || items.size()>=MaxRows) break;
        if (!part.size || part.size>256*1024*1024) continue;
        std::ifstream input(part.path,std::ios::binary);
        std::vector<SurfaceIndex> info;
        if (!input || !GraphicsHeaders(input,part.size,info)) continue;
        for (const auto& surface:info)
        {
            Item entry;
            entry.area=surface.material?materials:textures;
            if (items.size()>=MaxRows) break;
            if (!ids.emplace(entry.area,part.group,surface.id).second) continue;
            entry.at={part.group,-1,surface.id,0};
            entry.collection=part.name;
            entry.name=part.name;
            entry.search=Words(part.name)+" "+std::to_string(surface.id);
            entry.width=surface.width; entry.height=surface.height;
            items.push_back(std::move(entry));
        }
    }
    return items;
}
} // namespace edimpl::inventory
