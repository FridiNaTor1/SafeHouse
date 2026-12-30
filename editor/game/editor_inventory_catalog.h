#pragma once
// Original Sly 3 inventory. Plain metadata only. The worker must not touch the loaded
// world, the editor, g_disc or the renderer, even while the project is reloading.
#include "../core/world.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <future>
#include <limits>
#include <iterator>
#include <stdexcept>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace edimpl::inventory
{
namespace ce = cane::editor;
using Json = nlohmann::json;
constexpr unsigned Version = 1;
constexpr int All = -1;
constexpr int ThumbBytes = 128*128*4;
constexpr int MaxImages = 32;
constexpr int MaxRows = 65536;
constexpr int MaxCatalog = 32*1024*1024;

struct Address
{
    int group=-1, row=-1, oid=0, cid=0;
    bool operator==(const Address&) const = default;
};

inline bool Matches(const ce::GroupInfo& group, const Address& address)
{
    if (group.index!=address.group || address.row<0 || address.row>=int(group.objects.size())) return false;
    const auto& object=group.objects[address.row];
    return object.oid==address.oid && object.cid==address.cid;
}

struct Item
{
    Address at;
    int area=0, image=-1, width=0, height=0;
    std::string name, search, collection;
    bool loaded=false;   // false for index rows absent from the current live scene
};

struct Level
{
    int record=-1;
    std::string code,name,fnv64;
    std::vector<Item> items;
    bool exact=false, failed=false;
    int groupCount=0;
};

inline std::string Words(std::string value)
{
    for (char& c : value)
    {
        if (c>='A' && c<='Z') c=char(c-'A'+'a');
        else if (c=='_' || c=='-' || c=='/' || c=='#') c=' ';
    }
    return value;
}

inline std::vector<std::string> Terms(const std::string& search)
{
    std::vector<std::string> terms;
    for (size_t n=0;(n=search.find_first_not_of(" #",n))!=std::string::npos;)
    {
        const auto end=search.find(' ',n);
        terms.emplace_back(Words(search.substr(n,end-n)));
        if (end==std::string::npos) break;
        n=end;
    }
    return terms;
}

inline std::string Episode(const std::string& code,bool nl)
{
    if (code.size()>2 && code[1]=='_')
        switch (code.front())
        {
            case 'v': return nl?"Venetië":"Venice";
            case 'o': return "Outback";
            case 'h': return nl?"Nederland":"Holland";
            case 'c': return "China";
            case 'p': return nl?"Piraten":"Pirates";
            case 'm': return nl?"Kaine-eiland":"Kaine Island";
        }
    return {};
}

inline std::string WorldSearch(const std::string& code,const std::string& name)
{
    return Words(code+" "+name+" "+Episode(code,false)+" "+Episode(code,true));
}

inline bool Contains(const std::vector<std::string>& terms, const std::string& value,
                     const std::string& level, const std::string& category)
{
    for (const auto& t:terms)
        if (value.find(t)==std::string::npos && level.find(t)==std::string::npos &&
            category.find(t)==std::string::npos) return false;
    return true;
}

inline bool ValidHash(const std::string& value)
{
    return value.size()==16 && value.find_first_not_of("0123456789abcdef")==std::string::npos;
}

inline bool SameOrigin(const Json& j, const Level& level, const std::string& region)
{
    return j.is_object() && !region.empty() && ValidHash(level.fnv64) &&
        j.contains("version") && j["version"].is_number_integer() && j["version"]==Version &&
        j.contains("region") && j["region"]==region &&
        j.contains("record") && j["record"].is_number_integer() && j["record"]==level.record &&
        j.contains("code") && j["code"]==level.code &&
        j.contains("fnv64") && j["fnv64"]==level.fnv64;
}

inline bool ReadJson(const ce::fs::path& path, Json& value, size_t limit)
{
    std::error_code ec;
    if (ce::fs::file_size(path,ec)>limit || ec) return false;
    std::ifstream in(path,std::ios::binary);
    if (!in) return false;
    value=Json::parse(in,nullptr,false);
    return !value.is_discarded();
}

inline bool Images(const Json& list,std::vector<int>& images)
{
    if (!list.is_array() || list.size()>MaxImages) return false;
    for (const auto& i:list)
    {
        if (!i.is_number_integer() || i<0 || i>=MaxRows) return false;
        int n=i.get<int>();
        if (std::find(images.begin(),images.end(),n)==images.end()) images.push_back(n);
    }
    return true;
}

// A delayed result (including a previous error) must not complete a new
// request for the same level. Replies are published after all output files.
enum class Reply { Pending, Ready, Failed };
inline Reply CheckReply(const Json& j,const Level& level,const std::string& region,
                        std::uint64_t ticket,bool preview)
{
    if (!ticket || !j.is_object() || !j.contains("ticket") || !j["ticket"].is_number_integer() ||
        j["ticket"]!=ticket) return Reply::Pending;
    if (!SameOrigin(j,level,region) || !j.contains("action") || j["action"]!=(preview?"preview":"scan") ||
        !j.contains("ok") || !j["ok"].is_boolean() || !j["ok"].get<bool>()) return Reply::Failed;
    return Reply::Ready;
}

using SurfaceKey=std::tuple<int,int,int>;
inline SurfaceKey SurfaceOf(const Item& entry) {return {entry.area,entry.at.group,entry.at.oid};}

// The background header scan can finish before or after a live catalog.
// Retain rows not rendered by the chosen mission, without reordering tiles.
inline void MergeGraphics(Level& level,std::vector<Item> rows)
{
    std::set<SurfaceKey> seen;
    for (const auto& entry:level.items)
        if (entry.at.row<0) seen.insert(SurfaceOf(entry));
    for (auto& entry:rows)
    {
        if (level.items.size()>=MaxRows) break;
        if (seen.insert(SurfaceOf(entry)).second) level.items.push_back(std::move(entry));
    }
}

// A catalog enriches the installed index. Validate the entire update before
// publishing, and retain known addresses missing from this loaded world.
inline bool ReadCatalog(const Json& j, Level& level, const std::string& region,
                        int textureArea, int materialArea, int areaCount)
{
    if (!SameOrigin(j,level,region) || !j.contains("items") || !j["items"].is_array() ||
        j["items"].empty() || j["items"].size()>MaxRows || level.items.size()>MaxRows) return false;
    std::map<std::pair<int,int>,size_t> originals;
    std::map<SurfaceKey,size_t> surfaces;
    std::vector<Item> output=level.items;
    for (size_t i=0;i<output.size();++i)
    {
        auto& item=output[i];
        item.image=-1;
        item.loaded=false;
        if (item.at.row>=0)
        {
            if (!originals.emplace(std::make_pair(item.at.group,item.at.row),i).second) return false;
        }
        else if (!surfaces.emplace(SurfaceOf(item),i).second) return false;
    }
    try
    {
        for (const auto& row:j["items"])
        {
            Item entry;
            auto id=[&](const char* key) {
                const auto& v=row.at(key);
                if (!v.is_number_integer() || v< -1 || v>std::numeric_limits<int>::max())
                    throw std::invalid_argument("inventory id");
                return v.get<int>();
            };
            entry.at={id("group"),id("row"),id("oid"),id("cid")};
            entry.area=id("area");
            entry.image=id("image");
            entry.width=id("width");
            entry.height=id("height");
            entry.name=row.at("name").get<std::string>();
            entry.collection=row.at("collection").get<std::string>();
            entry.search=row.at("search").get<std::string>();
            if (entry.area<0 || entry.area>=areaCount || entry.image>=MaxRows ||
                entry.name.empty() || entry.name.size()>1024 || entry.collection.size()>512 ||
                entry.search.size()>4096 || entry.at.group<0 || entry.at.oid<=0) return false;
            size_t index=0;
            if (entry.area==textureArea || entry.area==materialArea)
            {
                if (entry.at.row!=-1 || entry.at.cid!=0 || entry.at.group>=level.groupCount ||
                    entry.width<1 || entry.height<1 || entry.width>4096 || entry.height>4096) return false;
                const auto [it,added]=surfaces.emplace(SurfaceOf(entry),output.size());
                if (added)
                {
                    if (output.size()>=MaxRows) return false;
                    output.emplace_back();
                }
                index=it->second;
            }
            else
            {
                const auto it=originals.find({entry.at.group,entry.at.row});
                if (it==originals.end() || !(output[it->second].at==entry.at) ||
                    entry.width!=0 || entry.height!=0) return false;
                index=it->second;
                entry.collection=output[index].collection;
                if (!level.items[index].loaded) entry.search+=" "+output[index].search;
            }
            if (output[index].loaded) return false;
            entry.loaded=true;
            entry.search=Words(entry.search+" "+entry.name+" "+entry.collection+" "+std::to_string(entry.at.oid));
            output[index]=std::move(entry);
        }
    }
    catch (const std::exception&) { return false; }
    level.items=std::move(output);
    level.exact=true;
    level.failed=false;
    return true;
}
} // namespace edimpl::inventory
